/* main.c — point d'entrée : options CLI, sous-commande `compile`
 * (CP-32), cycle de vie VM via le pipeline partagé sp_run_source().
 *
 * exit() n'apparaît que dans ce fichier. Les diagnostics vont sur
 * stderr, la sortie programme sur stdout (aucune sortie programme ici).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "actor.h"
#include "bcfile.h"
#include "builtins.h" /* CP-75 : sp_builtins_set_args */
#include "scheduler.h"
#include "bcvm.h"
#include "config.h"
#include "embed.h"
#include "vm.h"

static const char *g_progname = "NINA-78";

static void usage(FILE *out)
{
    fprintf(out,
        "NINA-78 %s — interpreteur d'un sous-ensemble de Ruby avec contrats\n"
        "usage : %s [options] <script.rb>\n"
        "       %s compile <script.rb> -o <executable>   (CP-32)\n"
        "options :\n"
        "  --contracts=all|off    verification des contrats (defaut : all)\n"
        "  --heap-bytes=N         budget d'arene en octets, plafond fige a N\n"
        "                         (defaut : %zu, croissance auto jusqu'a\n"
        "                          --heap-max-bytes, defaut 256 MiB, CP-64)\n"
        "  --heap-max-bytes=N     plafond de croissance auto de l'arene\n"
        "  --actor-heap-bytes=N   budget d'arene PAR ACTEUR, 0 = herite (CP-50)\n"
        "  --actor-gc-bytes=N     seuil de l'arene jeune par acteur, cycle GC\n"
        "                         au tour scheduler (defaut 1 MiB, CP-57)\n"
        "  --max-call-depth=N     profondeur d'appel maximale (defaut : %zu)\n"
        "  --max-steps=N          pas d'evaluation max, 0 = illimite (defaut : %zu)\n"
        "  --dump-ast             afficher l'AST apres le parsing (CP-06)\n"
        "  --io=blocking|reactor  IO sockets (defaut : blocking ; reactor =\n"
        "                         sockets non bloquantes + poll(), CP-53 PoC)\n"
        "  --threads=N            pool de N workers OS pour le scheduler\n"
        "                         d'acteurs (defaut : 1, mono-thread, CP-54)\n"
        "  --help                 afficher cette aide\n"
        "  --version              afficher la version\n",
        SP_VERSION, g_progname, g_progname, SP_DEFAULT_HEAP_BYTES,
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
                      const char **path, bool *bytecode, bool *native_arm64)
{
    int i;

    opts->contracts = SP_CONTRACTS_ALL;
    opts->heap_bytes = SP_DEFAULT_HEAP_BYTES;
    opts->heap_max_bytes = SP_DEFAULT_HEAP_MAX_BYTES;
    opts->actor_heap_bytes = 0;
    opts->actor_gc_bytes = 0; /* CP-57 phase 2 */
    opts->max_call_depth = SP_DEFAULT_MAX_CALL_DEPTH;
    opts->max_steps = SP_DEFAULT_MAX_STEPS;
    opts->dump_ast = false;
    opts->io_reactor = false;
    opts->threads = 1;
    opts->prog_argc = 0; /* CP-75 */
    opts->prog_argv = NULL;
    *path = NULL;
    *bytecode = false;
    *native_arm64 = false;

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
        } else if (strcmp(arg, "--bytecode") == 0) {
            *bytecode = true; /* CP-38 : exécution via la VM bytecode */
        } else if (strcmp(arg, "--native-arm64") == 0) {
            *bytecode = true; /* CP-68 : natif aarch64, fallback VM */
            *native_arm64 = true;
        } else if (strcmp(arg, "--io=reactor") == 0) {
            opts->io_reactor = true; /* CP-53 : reacteur IO (PoC) */
        } else if (strcmp(arg, "--io=blocking") == 0) {
            opts->io_reactor = false;
        } else if (strncmp(arg, "--io=", 5) == 0) {
            usage_error("valeur --io invalide (blocking|reactor)", arg + 5);
            return 2;
        } else if (strncmp(arg, "--threads=", 10) == 0) {
            size_t v;
            if (!sp_parse_size(arg + 10, &v) || v == 0) {
                usage_error("--threads doit etre un entier >= 1",
                            arg + 10);
                return 2;
            }
            opts->threads = v;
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
            opts->heap_max_bytes = v; /* --heap-bytes fige le plafond */
        } else if (strncmp(arg, "--heap-max-bytes=", 17) == 0) {
            size_t v;
            if (!sp_parse_size(arg + 17, &v) || v == 0) {
                usage_error("--heap-max-bytes doit etre un entier >= 1",
                            arg + 17);
                return 2;
            }
            opts->heap_max_bytes = v;
        } else if (strncmp(arg, "--actor-heap-bytes=", 19) == 0) {
            size_t v;
            if (!sp_parse_size(arg + 19, &v)) {
                usage_error("--actor-heap-bytes doit etre un entier >= 0",
                            arg + 19);
                return 2;
            }
            opts->actor_heap_bytes = v; /* 0 = herite de --heap-bytes */
        } else if (strncmp(arg, "--actor-gc-bytes=", 17) == 0) {
            size_t v;
            if (!sp_parse_size(arg + 17, &v)) {
                usage_error("--actor-gc-bytes doit etre un entier >= 0",
                            arg + 17);
                return 2;
            }
            opts->actor_gc_bytes = v; /* CP-57 phase 2 : 0 = defaut 1 MiB */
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
        } else if (*path != NULL && arg[0] == '-') {
            usage_error("un seul fichier source est accepte", arg);
            return 2;
        } else if (*path != NULL) {
            /* CP-75 : arguments après le script = args du programme */
            break;
        } else {
            *path = arg;
            opts->prog_argc = argc - i - 1; /* CP-75 : args après le script */
            opts->prog_argv = argv + i + 1;
        }
    }

    if (*path == NULL) {
        usage_error("fichier source attendu", NULL);
        usage(stderr);
        return 2;
    }
    return 0;
}

/* Lit un fichier entier en mémoire (malloc, termine par '\0'). */
static char *read_whole_file(const char *path, size_t *len_out)
{
    FILE *f = fopen(path, "rb");
    char *buf;
    size_t cap = 4096, len = 0;

    if (f == NULL) {
        return NULL;
    }
    buf = malloc(cap);
    if (buf == NULL) {
        (void)fclose(f);
        return NULL;
    }
    for (;;) {
        size_t n;
        if (len + 1 >= cap) {
            char *nb;
            cap *= 2;
            nb = realloc(buf, cap);
            if (nb == NULL) {
                free(buf);
                (void)fclose(f);
                return NULL;
            }
            buf = nb;
        }
        n = fread(buf + len, 1, cap - len - 1, f);
        len += n;
        if (n == 0) {
            break;
        }
    }
    (void)fclose(f);
    buf[len] = '\0';
    *len_out = len;
    return buf;
}

/* CP-32 — `NINA-78 compile <script.rb> -o <exec>` : embarque la source
 * dans un .c généré, puis appelle le compilateur C (cc) contre la
 * bibliothèque statique. Le binaire résultant exécute la source via
 * sp_run_source(), exactement comme `NINA-78 <script.rb>`. */

/* Écrit `src` comme littéral C échappé, un morceau par ligne. */
static int write_c_string(FILE *f, const char *src)
{
    const unsigned char *p = (const unsigned char *)src;

    for (; *p != '\0'; p++) {
        switch (*p) {
        case '\\': if (fputs("\\\\", f) == EOF) return -1; break;
        case '"':  if (fputs("\\\"", f) == EOF) return -1; break;
        case '\n': if (fputs("\\n\"\n\"", f) == EOF) return -1; break;
        case '\r': if (fputs("\\r", f) == EOF) return -1; break;
        case '\t': if (fputs("\\t", f) == EOF) return -1; break;
        default:
            if (*p >= 0x20 && *p < 0x7f) {
                if (fputc((int)*p, f) == EOF) return -1;
            } else {
                if (fprintf(f, "\\%03o", (unsigned)*p) < 0) return -1;
            }
            break;
        }
    }
    return 0;
}

static int cmd_compile(const char *src_path, const char *out_path)
{
    char *source;
    size_t len = 0;
    char *gen_path;
    FILE *gen;
    const char *lib;
    char cmd[4096];
    int rc;

    source = read_whole_file(src_path, &len);
    if (source == NULL) {
        usage_error("fichier introuvable ou illisible", src_path);
        return 2;
    }
    gen_path = malloc(strlen(out_path) + 8);
    if (gen_path == NULL) {
        free(source);
        return 2;
    }
    if (snprintf(gen_path, strlen(out_path) + 8, "%s.gen.c", out_path) < 0) {
        free(gen_path);
        free(source);
        return 2;
    }
    gen = fopen(gen_path, "wb");
    if (gen == NULL) {
        usage_error("ecriture impossible", gen_path);
        free(gen_path);
        free(source);
        return 2;
    }
    (void)fprintf(gen,
        "/* Genere par `NINA-78 compile %s` — ne pas editer. */\n"
        "#include <string.h>\n"
        "#include \"embed.h\"\n"
        "static const char k_nina78_source[] =\n\"", src_path);
    if (write_c_string(gen, source) != 0 ||
        fprintf(gen,
                "\";\n"
                "int main(int argc, char **argv)\n"
                "{\n"
                "    SpVmOptions opts;\n"
                "    int i;\n"
                "    /* CP-35 : contrats OFF par defaut en compile ;\n"
                "       --contracts=all les reactive. */\n"
                "    opts.contracts = SP_CONTRACTS_OFF;\n"
                "    opts.heap_bytes = SP_DEFAULT_HEAP_BYTES;\n"
                "    opts.heap_max_bytes = SP_DEFAULT_HEAP_MAX_BYTES;\n"
                "    opts.actor_heap_bytes = 0;\n"
                "    opts.actor_gc_bytes = 0;\n"
                "    opts.max_call_depth = SP_DEFAULT_MAX_CALL_DEPTH;\n"
                "    opts.max_steps = SP_DEFAULT_MAX_STEPS;\n"
                "    opts.dump_ast = false;\n"
                "    opts.io_reactor = false;\n"
                "    opts.threads = 1;\n"
                "    for (i = 1; i < argc; i++) {\n"
                "        if (strcmp(argv[i], \"--contracts=all\") == 0) {\n"
                "            opts.contracts = SP_CONTRACTS_ALL;\n"
                "        } else if (strcmp(argv[i], \"--contracts=off\") == 0) {\n"
                "            opts.contracts = SP_CONTRACTS_OFF;\n"
                "        }\n"
                "    }\n"
                "    return sp_run_source(k_nina78_source, \"%s\", &opts, false);\n"
                "}\n", src_path) < 0) {
        usage_error("ecriture impossible", gen_path);
        (void)fclose(gen);
        (void)remove(gen_path);
        free(gen_path);
        free(source);
        return 2;
    }
    if (fclose(gen) != 0) {
        usage_error("ecriture impossible", gen_path);
        (void)remove(gen_path);
        free(gen_path);
        free(source);
        return 2;
    }
    free(source);

    lib = getenv("NINA78_LIB");
    if (lib == NULL || lib[0] == '\0') {
        lib = "build/libNINA-78.a";
    }
    rc = snprintf(cmd, sizeof(cmd),
                  "cc -std=c17 -O2 -Isrc %s %s -o %s",
                  gen_path, lib, out_path);
    if (rc < 0 || (size_t)rc >= sizeof(cmd)) {
        usage_error("commande de compilation trop longue", out_path);
        (void)remove(gen_path);
        free(gen_path);
        return 2;
    }
    if (system(cmd) != 0) {
        fprintf(stderr, "%s: SP_ERR_IO: echec de la compilation C (%s)\n",
                g_progname, cmd);
        (void)remove(gen_path);
        free(gen_path);
        return sp_exit_code(SP_ERR_IO);
    }
    (void)remove(gen_path);
    free(gen_path);
    return 0;
}

/* `compile [--bytecode] <script.rb> -o <sortie>` : analyse dédiée. */
static int parse_compile_args(int argc, char **argv, const char **src,
                              const char **out, bool *bytecode)
{
    int i;

    *src = NULL;
    *out = NULL;
    *bytecode = false;
    for (i = 0; i < argc; i++) {
        if (strcmp(argv[i], "-o") == 0) {
            if (i + 1 >= argc) {
                usage_error("-o attend un chemin de sortie", NULL);
                return 2;
            }
            *out = argv[++i];
        } else if (strcmp(argv[i], "--bytecode") == 0) {
            *bytecode = true;
        } else if (*src == NULL) {
            *src = argv[i];
        } else {
            usage_error("un seul fichier source est accepte", argv[i]);
            return 2;
        }
    }
    if (*src == NULL || *out == NULL) {
        usage_error("usage : compile [--bytecode] <script.rb> -o <sortie>",
                    NULL);
        return 2;
    }
    return 0;
}

/* CP-40 : `NINA-78 run <app.nbc>` — charge le bytecode et l'exécute
 * via la VM bytecode (sans parser). */
static int cmd_run_bc(const char *path)
{
    SpVm vm;
    SpVmOptions opts;
    SpBytecode bc;
    SpProgram prog;
    SpEvalLimits lim;
    bool ok;

    opts.contracts = SP_CONTRACTS_OFF;
    opts.heap_bytes = SP_DEFAULT_HEAP_BYTES;
    opts.heap_max_bytes = SP_DEFAULT_HEAP_MAX_BYTES;
    opts.actor_heap_bytes = 0;
    opts.actor_gc_bytes = 0; /* CP-57 phase 2 */
    opts.max_call_depth = SP_DEFAULT_MAX_CALL_DEPTH;
    opts.max_steps = SP_DEFAULT_MAX_STEPS;
    opts.dump_ast = false;
    opts.io_reactor = false;
    opts.threads = 1;
    if (!sp_vm_init(&vm, &opts, path)) {
        fprintf(stderr, "%s: SP_ERR_INTERNAL: initialisation VM impossible\n",
                g_progname);
        return sp_exit_code(SP_ERR_INTERNAL);
    }
    if (!sp_bc_load(&vm.arena, path, &bc, &prog, &vm.diag)) {
        SpErrorCode code = vm.diag.code;

        sp_diag_print(stderr, path, &vm.diag);
        sp_vm_destroy(&vm);
        return sp_exit_code(code);
    }
    lim.max_steps = opts.max_steps;
    lim.max_call_depth = opts.max_call_depth;
    lim.contracts_disabled = true;
    {
        SpActorSystem actor_sys;

        if (!sp_actor_system_init(&actor_sys, &vm)) {
            sp_vm_destroy(&vm);
            return sp_exit_code(SP_ERR_INTERNAL);
        }
        vm.actor_sys = &actor_sys;
        ok = sp_bc_run_ex(&vm.arena, &vm.diag, &bc, &prog, &lim,
                          &actor_sys); /* CP-43 : acteurs en bytecode */
        if (!ok) {
            SpErrorCode code = vm.diag.code;

            (void)fflush(stdout);
            sp_diag_print(stderr, path, &vm.diag);
            sp_actor_system_destroy(&actor_sys);
            sp_vm_destroy(&vm);
            return sp_exit_code(code);
        }
        if (sp_registry_count(&actor_sys.reg) > 0) {
            SpSchedStatus sched = sp_scheduler_run(&actor_sys, sp_actor_step);

            (void)fflush(stdout);
            if (sched == SP_SCHED_CRASH) {
                sp_diag_print(stderr, path, &actor_sys.first_crash_diag);
                sp_actor_system_destroy(&actor_sys);
                sp_vm_destroy(&vm);
                return sp_exit_code(actor_sys.first_crash);
            }
            if (sched == SP_SCHED_LIMIT) {
                sp_actor_system_destroy(&actor_sys);
                sp_vm_destroy(&vm);
                return sp_exit_code(SP_ERR_LIMIT);
            }
        }
        sp_actor_system_destroy(&actor_sys);
    }
    if (fflush(stdout) != 0) {
        sp_vm_destroy(&vm);
        return sp_exit_code(SP_ERR_IO);
    }
    sp_vm_destroy(&vm);
    return sp_exit_code(SP_ERR_NONE);
}

/* CP-40 : compile --bytecode -> .nbc (codegen + sérialisation). */
static int cmd_compile_bc(const char *src_path, const char *out_path)
{
    SpVm vm;
    SpVmOptions opts;
    SpAst ast;
    SpProgram prog;
    SpNodeId program = SP_NODE_INVALID;
    SpBytecode bc;
    char *source;
    size_t len = 0;
    int rc;

    opts.contracts = SP_CONTRACTS_ALL;
    opts.heap_bytes = SP_DEFAULT_HEAP_BYTES;
    opts.heap_max_bytes = SP_DEFAULT_HEAP_MAX_BYTES;
    opts.actor_heap_bytes = 0;
    opts.actor_gc_bytes = 0; /* CP-57 phase 2 */
    opts.max_call_depth = SP_DEFAULT_MAX_CALL_DEPTH;
    opts.max_steps = SP_DEFAULT_MAX_STEPS;
    opts.dump_ast = false;
    opts.io_reactor = false;
    opts.threads = 1;
    source = read_whole_file(src_path, &len);
    if (source == NULL) {
        usage_error("fichier introuvable ou illisible", src_path);
        return 2;
    }
    if (!sp_vm_init(&vm, &opts, src_path)) {
        free(source);
        return sp_exit_code(SP_ERR_INTERNAL);
    }
    if (!sp_vm_read_source(&vm, source) ||
        !sp_ast_init(&ast, &vm.arena) ||
        !sp_vm_parse(&vm, &ast, &program) ||
        !sp_vm_resolve(&vm, &ast, program, &prog)) {
        SpErrorCode code = vm.diag.code;

        sp_diag_print(stderr, src_path, &vm.diag);
        sp_vm_destroy(&vm);
        free(source);
        return sp_exit_code(code);
    }
    free(source);
    if (!sp_codegen_emit(&vm.arena, &vm.diag, &ast, program, &prog, &bc)) {
        SpErrorCode code = vm.diag.code;

        sp_diag_print(stderr, src_path, &vm.diag);
        sp_vm_destroy(&vm);
        return sp_exit_code(code);
    }
    if (!sp_bc_save(out_path, &bc, &prog, &vm.diag)) {
        SpErrorCode code = vm.diag.code;

        sp_diag_print(stderr, out_path, &vm.diag);
        sp_vm_destroy(&vm);
        return sp_exit_code(code);
    }
    sp_vm_destroy(&vm);
    rc = sp_exit_code(SP_ERR_NONE);
    return rc;
}

int main(int argc, char **argv)
{
    SpVmOptions opts;
    const char *path = NULL;
    char *source;
    size_t len = 0;
    bool bytecode = false;
    bool native_arm64 = false;
    int parsed;
    int rc;

    if (argc > 0 && argv[0] != NULL && argv[0][0] != '\0') {
        g_progname = argv[0];
    }

    /* CP-32/40 : sous-commandes compile / run. */
    if (argc > 1 && strcmp(argv[1], "compile") == 0) {
        const char *src = NULL;
        const char *out = NULL;
        bool bc_mode = false;

        parsed = parse_compile_args(argc - 2, argv + 2, &src, &out,
                                    &bc_mode);
        if (parsed != 0) {
            return parsed;
        }
        if (bc_mode) {
            return cmd_compile_bc(src, out);
        }
        return cmd_compile(src, out);
    }
    if (argc > 1 && strcmp(argv[1], "run") == 0) {
        if (argc != 3) {
            usage_error("usage : run <app.nbc>", NULL);
            return 2;
        }
        return cmd_run_bc(argv[2]);
    }

    parsed = parse_args(argc, argv, &opts, &path, &bytecode,
                        &native_arm64);
    if (parsed != 0) {
        return parsed == 1 ? 0 : 2;
    }

    /* CP-32 : le CLI lit le fichier puis passe par le pipeline partagé
     * sp_run_source() (identique à l'exécutable compilé). */
    source = read_whole_file(path, &len);
    if (source == NULL) {
        fprintf(stderr, "%s: SP_ERR_USAGE: fichier introuvable ou illisible: '%s'\n",
                g_progname, path);
        return 2;
    }
    sp_builtins_set_args(opts.prog_argc, opts.prog_argv); /* CP-75 */
    rc = sp_run_source_native(source, path, &opts, opts.dump_ast, bytecode,
                              native_arm64);

    free(source);
    return rc;
}
