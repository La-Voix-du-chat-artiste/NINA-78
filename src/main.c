/* main.c — point d'entrée : options CLI, validation, cycle de vie VM.
 *
 * exit() n'apparaît que dans ce fichier. Les diagnostics vont sur
 * stderr, la sortie programme sur stdout (aucune sortie programme ici).
 */
#include <stdio.h>
#include <string.h>

#include "actor.h"
#include "scheduler.h"
#include "vm.h"

static const char *g_progname = "NINA-78";

static void usage(FILE *out)
{
    fprintf(out,
        "NINA-78 %s — interpreteur d'un sous-ensemble de Ruby avec contrats\n"
        "usage : %s [options] <script.rb>\n"
        "options :\n"
        "  --contracts=all|off    verification des contrats (defaut : all)\n"
        "  --heap-bytes=N         budget d'arene en octets (defaut : %zu)\n"
        "  --max-call-depth=N     profondeur d'appel maximale (defaut : %zu)\n"
        "  --max-steps=N          pas d'evaluation max, 0 = illimite (defaut : %zu)\n"
        "  --dump-ast             afficher l'AST apres le parsing (CP-06)\n"
        "  --help                 afficher cette aide\n"
        "  --version              afficher la version\n",
        SP_VERSION, g_progname, SP_DEFAULT_HEAP_BYTES,
        SP_DEFAULT_MAX_CALL_DEPTH, SP_DEFAULT_MAX_STEPS);
}

static void usage_error(const char *what, const char *arg)
{
    if (arg == NULL) {
        fprintf(stderr, "%s: SP_ERR_USAGE: %s\n", g_progname, what);
    } else {
        fprintf(stderr, "%s: SP_ERR_USAGE: %s: '%s'\n", g_progname, what, arg);
    }
}

/* Analyse les options. Retourne :
 *   0  -> continuer (opts remplie, path positionne)
 *   1  -> sortie propre (help/version affichee) : sortie processus 0
 *   2  -> erreur d'usage, message deja emis : sortie processus 2
 */
static int parse_args(int argc, char **argv, SpVmOptions *opts,
                      const char **path)
{
    int i;

    opts->contracts = SP_CONTRACTS_ALL;
    opts->heap_bytes = SP_DEFAULT_HEAP_BYTES;
    opts->max_call_depth = SP_DEFAULT_MAX_CALL_DEPTH;
    opts->max_steps = SP_DEFAULT_MAX_STEPS;
    opts->dump_ast = false;
    *path = NULL;

    for (i = 1; i < argc; i++) {
        const char *arg = argv[i];
        if (strcmp(arg, "--help") == 0) {
            usage(stdout);
            return 1;
        } else if (strcmp(arg, "--version") == 0) {
            printf("NINA-78 %s\n", SP_VERSION);
            return 1;
        } else if (strcmp(arg, "--dump-ast") == 0) {
            opts->dump_ast = true;
        } else if (strcmp(arg, "--contracts=all") == 0) {
            opts->contracts = SP_CONTRACTS_ALL;
        } else if (strcmp(arg, "--contracts=off") == 0) {
            opts->contracts = SP_CONTRACTS_OFF;
        } else if (strncmp(arg, "--contracts=", 12) == 0) {
            usage_error("valeur --contracts invalide", arg + 12);
            return 2;
        } else if (strncmp(arg, "--heap-bytes=", 13) == 0) {
            size_t v;
            if (!sp_parse_size(arg + 13, &v) || v == 0) {
                usage_error("--heap-bytes doit etre un entier >= 1",
                            arg + 13);
                return 2;
            }
            opts->heap_bytes = v;
        } else if (strncmp(arg, "--max-call-depth=", 17) == 0) {
            size_t v;
            if (!sp_parse_size(arg + 17, &v) || v == 0) {
                usage_error("--max-call-depth doit etre un entier >= 1",
                            arg + 17);
                return 2;
            }
            opts->max_call_depth = v;
        } else if (strncmp(arg, "--max-steps=", 12) == 0) {
            size_t v;
            if (!sp_parse_size(arg + 12, &v)) {
                usage_error("--max-steps doit etre un entier >= 0", arg + 12);
                return 2;
            }
            opts->max_steps = v; /* 0 = illimite */
        } else if (strncmp(arg, "--", 2) == 0) {
            usage_error("option inconnue", arg);
            return 2;
        } else if (*path != NULL) {
            usage_error("un seul fichier source est accepte", arg);
            return 2;
        } else {
            *path = arg;
        }
    }

    if (*path == NULL) {
        usage_error("fichier source attendu", NULL);
        usage(stderr);
        return 2;
    }
    return 0;
}

int main(int argc, char **argv)
{
    SpVm vm;
    SpVmOptions opts;
    SpProgram prog_table;
    SpActorSystem actor_sys; /* CP-20 : superviseur (feature Actor) */
    const char *path = NULL;
    int parsed;

    if (argc > 0 && argv[0] != NULL && argv[0][0] != '\0') {
        g_progname = argv[0];
    }

    parsed = parse_args(argc, argv, &opts, &path);
    if (parsed != 0) {
        return parsed == 1 ? 0 : 2;
    }

    if (!sp_vm_init(&vm, &opts, path)) {
        fprintf(stderr, "%s: SP_ERR_INTERNAL: initialisation VM impossible\n",
                g_progname);
        return sp_exit_code(SP_ERR_INTERNAL);
    }
    /* CP-20 : superviseur des acteurs, attaché à la VM principale. */
    if (!sp_actor_system_init(&actor_sys, &vm)) {
        fprintf(stderr, "%s: SP_ERR_INTERNAL: initialisation acteurs impossible\n",
                g_progname);
        sp_vm_destroy(&vm);
        return sp_exit_code(SP_ERR_INTERNAL);
    }
    vm.actor_sys = &actor_sys;

    /* Lecture du source dans l'arène (CP-03). Les diagnostics d'échec
     * sont imprimés AVANT sp_vm_destroy, qui les efface. */
    if (!sp_vm_read_file(&vm, path)) {
        SpErrorCode code = vm.diag.code; /* destroy efface le diagnostic */

        sp_diag_print(stderr, path, &vm.diag);
        sp_vm_destroy(&vm);
        return sp_exit_code(code);
    }

    /* CP-06/CP-07 : parsing puis résolution. */
    {
        SpAst ast;
        SpNodeId program = SP_NODE_INVALID;

        if (!sp_ast_init(&ast, &vm.arena)) {
            sp_vm_set_error(&vm, SP_ERR_INTERNAL, 0, 0,
                            "initialisation de l'AST impossible");
            sp_diag_print(stderr, path, &vm.diag);
            sp_vm_destroy(&vm);
            return sp_exit_code(SP_ERR_INTERNAL);
        }
        if (!sp_vm_parse(&vm, &ast, &program) ||
            !sp_vm_resolve(&vm, &ast, program, &prog_table)) {
            SpErrorCode code = vm.diag.code;

            sp_diag_print(stderr, path, &vm.diag);
            sp_vm_destroy(&vm);
            return sp_exit_code(code);
        }
        if (opts.dump_ast) {
            /* CP-06 : dump puis sortie 0, sans exécution. */
            sp_ast_dump(&ast, stdout, SP_MAX_NODES);
            sp_vm_destroy(&vm);
            sp_vm_destroy(&vm); /* idempotence */
            return sp_exit_code(SP_ERR_NONE);
        }

        /* CP-08 : exécution. Toute erreur arrête tout ; le diagnostic
         * est imprimé avant destroy (qui l'efface). Sur échec, le code
         * de sortie reste celui du diagnostic (première erreur gagne,
         * sp_vm_set_error serait ignoré) ; on vide seulement stdout. */
        if (!sp_vm_run(&vm, &ast, program, &prog_table)) {
            SpErrorCode code = vm.diag.code;

            (void)fflush(stdout); /* erreur d'écriture secondaire ici */
            sp_diag_print(stderr, path, &vm.diag);
            sp_vm_destroy(&vm);
            return sp_exit_code(code);
        }
        if (fflush(stdout) != 0) {
            sp_vm_set_error(&vm, SP_ERR_IO, 0, 0,
                            "erreur d'ecriture sur la sortie du programme");
            sp_diag_print(stderr, path, &vm.diag);
            sp_actor_system_destroy(&actor_sys);
            sp_vm_destroy(&vm);
            return sp_exit_code(SP_ERR_IO);
        }
    }

    /* CP-20 : ordonnancement coopératif des acteurs après le script
     * principal (un seul thread OS, déterministe). */
    if (sp_registry_count(&actor_sys.reg) > 0) {
        SpSchedStatus sched = sp_scheduler_run(&actor_sys, sp_actor_step);

        (void)fflush(stdout);
        if (sched == SP_SCHED_CRASH) {
            /* premier crash notifié au superviseur : code + diagnostic */
            sp_diag_print(stderr, path, &actor_sys.first_crash_diag);
            sp_actor_system_destroy(&actor_sys);
            sp_vm_destroy(&vm);
            return sp_exit_code(actor_sys.first_crash);
        }
        if (sched == SP_SCHED_LIMIT) {
            sp_vm_set_error(&vm, SP_ERR_LIMIT, 0, 0,
                            "acteur bloque ou tours max du scheduler atteints");
            sp_diag_print(stderr, path, &vm.diag);
            sp_actor_system_destroy(&actor_sys);
            sp_vm_destroy(&vm);
            return sp_exit_code(SP_ERR_LIMIT);
        }
    }

    sp_actor_system_destroy(&actor_sys);
    sp_vm_destroy(&vm);
    sp_vm_destroy(&vm); /* idempotence */
    return sp_exit_code(SP_ERR_NONE);
}
