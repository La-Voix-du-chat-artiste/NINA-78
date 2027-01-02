/* Build dir used by `compile`: Makefile injects SP_BUILD_LIB/LINK_LIBS so a
 * TLS/GFX build compiles standalone binaries against its own library. */
#ifndef SP_BUILD_LIB
#define SP_BUILD_LIB "build/libNINA-78.a"
#endif

#ifndef SP_BUILD_LINK_LIBS
#define SP_BUILD_LINK_LIBS ""
#endif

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
#ifdef SP_HAVE_LLVM
#include "llvmaot.h"
#endif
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
    opts->infer = false;
    opts->threads = 1;
    opts->prog_argc = 0; /* CP-75 */
    opts->prog_argv = NULL;
    *path = NULL;
    *bytecode = false;
    *native_arm64 = false;

    for (i = 1; i < argc; i++) {
        const char *arg = argv[i];
        if (*path != NULL) {
            /* CP-75 : tout argument après le script appartient au programme,
             * y compris ceux qui commencent par --. */
            break;
        }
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
        } else if (strcmp(arg, "--infer") == 0) {
            opts->infer = true; /* CP-80 : inférence + opcodes spécialisés */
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

/* CP-79 : parse+resolve la source et émet le C AOT des méthodes chaudes.
 * aot_mode : 1 = hot (boucles while), 2 = all. Retourne false si OOM. */
static bool emit_aot_code(const char *source, int aot_mode, char **out,
                         size_t *out_len)
{
    SpVm vm;
    SpVmOptions opts = {0};
    SpAst ast;
    SpNodeId program = SP_NODE_INVALID;
    SpProgram prog;
    bool ok = false;

    memset(&opts, 0, sizeof(opts));
    opts.contracts = SP_CONTRACTS_OFF;
    opts.heap_bytes = SP_DEFAULT_HEAP_BYTES;
    opts.heap_max_bytes = SP_DEFAULT_HEAP_MAX_BYTES;
    opts.actor_heap_bytes = 0;
    opts.actor_gc_bytes = 0;
    opts.max_call_depth = SP_DEFAULT_MAX_CALL_DEPTH;
    opts.max_steps = SP_DEFAULT_MAX_STEPS;
    opts.dump_ast = false;
    opts.io_reactor = false;
    opts.threads = 1;
    if (!sp_vm_init(&vm, &opts, "aot")) {
        return false;
    }
    if (!sp_vm_read_source(&vm, source)) {
        goto out;
    }
    if (!sp_ast_init(&ast, &vm.arena)) {
        goto out;
    }
    if (!sp_vm_parse(&vm, &ast, &program) ||
        !sp_vm_resolve(&vm, &ast, program, &prog)) {
        goto out;
    }
    ok = sp_aot_emit(&vm.arena, &ast, program, &prog, aot_mode == 1, out,
                     out_len);
out:
    sp_vm_destroy(&vm);
    return ok;
}

static int write_c_string(FILE *f, const char *src);

static const char *compile_lib_path(void)
{
    const char *lib = getenv("NINA78_LIB");

    return (lib != NULL && lib[0] != '\0') ? lib : SP_BUILD_LIB;
}

static const char *compile_link_libs(void)
{
    const char *libs = getenv("NINA78_LINK_LIBS");

    return (libs != NULL && libs[0] != '\0') ? libs : SP_BUILD_LINK_LIBS;
}

/* CP-81 : compile --llvm — bytecode -> IR LLVM -> clang -O3.
 * Retourne 0 si ok, 2 si LLVM absent du build. */
static int cmd_compile_llvm(const char *src_path, const char *out_path)
{
#ifdef SP_HAVE_LLVM
    SpVm vm;
    SpVmOptions opts = {0};
    SpAst ast;
    SpNodeId program = SP_NODE_INVALID;
    SpProgram prog;
    SpBytecode bc;
    char *ll = NULL;
    size_t ll_len = 0;
    SpAotMethod *entries = NULL;
    size_t nent = 0;
    char ll_path[4096], gen_path[4096], cmd[8192];
    FILE *f;
    size_t k;
    const char *lib;

    memset(&opts, 0, sizeof(opts));
    opts.contracts = SP_CONTRACTS_OFF;
    opts.heap_bytes = SP_DEFAULT_HEAP_BYTES;
    opts.heap_max_bytes = SP_DEFAULT_HEAP_MAX_BYTES;
    opts.actor_heap_bytes = 0;
    opts.actor_gc_bytes = 0;
    opts.max_call_depth = SP_DEFAULT_MAX_CALL_DEPTH;
    opts.max_steps = SP_DEFAULT_MAX_STEPS;
    opts.dump_ast = false;
    opts.io_reactor = false;
    opts.threads = 1;
    opts.infer = true; /* CP-80 : opcodes I64/F64 pour LLVM */
    if (!sp_vm_init(&vm, &opts, src_path)) {
        return 2;
    }
    {
        size_t slen = 0;
        char *source = read_whole_file(src_path, &slen);

        if (source == NULL || !sp_vm_read_source(&vm, source)) {
            sp_vm_destroy(&vm);
            return 2;
        }
    }
    if (!sp_ast_init(&ast, &vm.arena) ||
        !sp_vm_parse(&vm, &ast, &program) ||
        !sp_vm_resolve(&vm, &ast, program, &prog)) {
        sp_vm_destroy(&vm);
        return 2;
    }
    if (!sp_codegen_emit(&vm.arena, &vm.diag, &ast, program, &prog, &bc,
                         true)) {
        sp_vm_destroy(&vm);
        return 2;
    }
    if (!sp_llvmaot_emit(&vm.arena, &bc, &prog, true, &ll, &ll_len,
                         &entries, &nent)) {
        sp_vm_destroy(&vm);
        return 2;
    }
    snprintf(ll_path, sizeof(ll_path), "%s.ll", out_path);
    snprintf(gen_path, sizeof(gen_path), "%s.gen.c", out_path);
    f = fopen(ll_path, "wb");
    if (f == NULL) {
        sp_vm_destroy(&vm);
        return 2;
    }
    if (fwrite(ll, 1, ll_len, f) != ll_len || fclose(f) != 0) {
        sp_vm_destroy(&vm);
        return 2;
    }
    f = fopen(gen_path, "wb");
    if (f == NULL) {
        sp_vm_destroy(&vm);
        return 2;
    }
    fprintf(f,
            "/* Genere par `NINA-78 compile --llvm` (CP-81) — ne pas editer. */\n"
            "#include <string.h>\n"
            "#include \"embed.h\"\n");
    for (k = 0; k < nent; k++) {
        char cls[64], mth[64];
        size_t i, o;
        const char *cn = entries[k].cls, *mn = entries[k].method;

        for (i = 0, o = 0; cn[i] != '\0' && o < 63; i++) {
            char c = cn[i];

            cls[o++] = (c == '_' || (c >= 'a' && c <= 'z') ||
                        (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'))
                           ? c
                           : '_';
        }
        cls[o] = 0;
        for (i = 0, o = 0; mn[i] != '\0' && o < 63; i++) {
            char c = mn[i];

            mth[o++] = (c == '_' || (c >= 'a' && c <= 'z') ||
                        (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'))
                           ? c
                           : '_';
        }
        mth[o] = 0;
        fprintf(f,
                "extern SpValue sp_llvm_%s_%s(SpArena *, SpValue, const SpValue *, size_t);\n",
                cls, mth);
    }
    /* table k_aot complète (noms de fonctions régénérés) */
    fprintf(f, "static const SpAotMethod k_aot[] = {\n");
    for (k = 0; k < nent; k++) {
        char cls[64], mth[64];
        size_t i, o;
        const char *cn = entries[k].cls, *mn = entries[k].method;

        for (i = 0, o = 0; cn[i] != '\0' && o < 63; i++) {
            char c = cn[i];

            cls[o++] = (c == '_' || (c >= 'a' && c <= 'z') ||
                        (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'))
                           ? c
                           : '_';
        }
        cls[o] = 0;
        for (i = 0, o = 0; mn[i] != '\0' && o < 63; i++) {
            char c = mn[i];

            mth[o++] = (c == '_' || (c >= 'a' && c <= 'z') ||
                        (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'))
                           ? c
                           : '_';
        }
        mth[o] = 0;
        fprintf(f, "    { \"%s\", \"%s\", sp_llvm_%s_%s },\n", cn, mn, cls,
                mth);
    }
    fprintf(f,
            "};\n"
            "const SpAotMethod *sp_aot_k_table(void) { return k_aot; }\n"
            "size_t sp_aot_k_count(void) { return %zu; }\n"
            "static const char k_nina78_source[] =\n\"", nent);
    {
        size_t slen = 0;
        char *source = read_whole_file(src_path, &slen);

        if (source == NULL || write_c_string(f, source) != 0) {
            fclose(f);
            sp_vm_destroy(&vm);
            return 2;
        }
    }
    fprintf(f,
            "\";\n"
            "int main(int argc, char **argv)\n"
            "{\n"
            "    SpVmOptions opts = {0};\n"
            "    int i;\n"
            "    memset(&opts, 0, sizeof(opts));\n"
            "    opts.contracts = SP_CONTRACTS_OFF;\n"
            "    opts.heap_bytes = SP_DEFAULT_HEAP_BYTES;\n"
            "    opts.heap_max_bytes = SP_DEFAULT_HEAP_MAX_BYTES;\n"
            "    opts.max_call_depth = SP_DEFAULT_MAX_CALL_DEPTH;\n"
            "    opts.max_steps = SP_DEFAULT_MAX_STEPS;\n"
            "    opts.threads = 1;\n"
            "    for (i = 1; i < argc; i++) {\n"
            "        if (strcmp(argv[i], \"--contracts=all\") == 0) {\n"
            "            opts.contracts = SP_CONTRACTS_ALL;\n"
            "        }\n"
            "    }\n"
            "    return sp_run_source_aot(k_nina78_source, \"%s\", &opts, false, sp_aot_k_table(), sp_aot_k_count());\n"
            "}\n",
            src_path);
    if (fclose(f) != 0) {
        sp_vm_destroy(&vm);
        return 2;
    }
    sp_vm_destroy(&vm);
    lib = compile_lib_path();
    snprintf(cmd, sizeof(cmd),
             "clang -O3 -mcpu=native %s %s -Isrc %s -o %s %s",
             ll_path, gen_path, lib, out_path, compile_link_libs());
    if (system(cmd) != 0) {
        fprintf(stderr, "%s: SP_ERR_IO: echec clang (%s)\n", g_progname,
                cmd);
        if (getenv("NINA78_KEEP_GEN") == NULL) {
            (void)remove(ll_path);
            (void)remove(gen_path);
        }
        return sp_exit_code(SP_ERR_IO);
    }
    if (getenv("NINA78_KEEP_GEN") == NULL) {
        (void)remove(ll_path);
        (void)remove(gen_path);
    }
    return 0;
#else
    (void)src_path;
    (void)out_path;
    usage_error("build sans LLVM (refaire: make NINA78_LLVM=1)", NULL);
    return 2;
#endif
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

static int cmd_compile(const char *src_path, const char *out_path,
                       int aot_mode)
{
    char *source;
    size_t len = 0;
    char *gen_path;
    FILE *gen;
    const char *lib;
    char cmd[4096];
    int rc;
    char *aot_code = NULL;
    size_t aot_len = 0;

    source = read_whole_file(src_path, &len);
    if (source == NULL) {
        usage_error("fichier introuvable ou illisible", src_path);
        return 2;
    }
    if (aot_mode != 0 &&
        !emit_aot_code(source, aot_mode, &aot_code, &aot_len)) {
        usage_error("emission AOT impossible (arene)", src_path);
        free(source);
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
    if (write_c_string(gen, source) != 0 || fprintf(gen, "\";\n") < 0) {
        usage_error("ecriture impossible", gen_path);
        (void)fclose(gen);
        (void)remove(gen_path);
        free(gen_path);
        free(source);
        return 2;
    }
    if (aot_mode != 0 && aot_code != NULL &&
        fwrite(aot_code, 1, aot_len, gen) != aot_len) {
        usage_error("ecriture impossible", gen_path);
        (void)fclose(gen);
        (void)remove(gen_path);
        free(gen_path);
        free(source);
        return 2;
    }
    if (fprintf(gen,
                "int main(int argc, char **argv)\n"
                "{\n"
                "    SpVmOptions opts = {0};\n"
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
                "    return %s(k_nina78_source, \"%s\", &opts, false%s);\n"
                "}\n",
                aot_mode != 0 ? "sp_run_source_aot" : "sp_run_source",
                src_path,
                aot_mode != 0 ? ", sp_aot_k_table(), sp_aot_k_count()" : "")
            < 0) {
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

    lib = compile_lib_path();
    rc = snprintf(cmd, sizeof(cmd),
                  "cc -std=c17 -O2 -Isrc %s %s -o %s %s",
                  gen_path, lib, out_path, compile_link_libs());
    if (rc < 0 || (size_t)rc >= sizeof(cmd)) {
        usage_error("commande de compilation trop longue", out_path);
        (void)remove(gen_path);
        free(gen_path);
        return 2;
    }
    if (system(cmd) != 0) {
        fprintf(stderr, "%s: SP_ERR_IO: echec de la compilation C (%s)\n",
                g_progname, cmd);
        if (getenv("NINA78_KEEP_GEN") == NULL) {
            (void)remove(gen_path);
        }
        free(gen_path);
        return sp_exit_code(SP_ERR_IO);
    }
    if (getenv("NINA78_KEEP_GEN") == NULL) {
        (void)remove(gen_path);
    }
    free(gen_path);
    return 0;
}

/* `compile [--bytecode] <script.rb> -o <sortie>` : analyse dédiée. */
static int parse_compile_args(int argc, char **argv, const char **src,
                              const char **out, bool *bytecode, int *aot)
{
    int i;

    *src = NULL;
    *out = NULL;
    *bytecode = false;
    *aot = 0;
    for (i = 0; i < argc; i++) {
        if (strcmp(argv[i], "-o") == 0) {
            if (i + 1 >= argc) {
                usage_error("-o attend un chemin de sortie", NULL);
                return 2;
            }
            *out = argv[++i];
        } else if (strcmp(argv[i], "--bytecode") == 0) {
            *bytecode = true;
        } else if (strcmp(argv[i], "--aot") == 0 ||
                   strcmp(argv[i], "--aot=hot") == 0) {
            *aot = 1;
        } else if (strcmp(argv[i], "--aot=all") == 0) {
            *aot = 2;
        } else if (strcmp(argv[i], "--llvm") == 0) {
            *aot = 3; /* CP-81 : backend LLVM AOT */
        } else if (*src == NULL) {
            *src = argv[i];
        } else {
            usage_error("un seul fichier source est accepte", argv[i]);
            return 2;
        }
    }
    if (*src == NULL || *out == NULL) {
        usage_error("usage : compile [--bytecode] [--aot[=hot|all]] "
                    "<script.rb> -o <sortie>",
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
    SpVmOptions opts = {0};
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
    SpVmOptions opts = {0};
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
    if (!sp_codegen_emit(&vm.arena, &vm.diag, &ast, program, &prog, &bc,
                         vm.opts.infer)) {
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
    SpVmOptions opts = {0};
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
        int aot_mode = 0;

        parsed = parse_compile_args(argc - 2, argv + 2, &src, &out,
                                    &bc_mode, &aot_mode);
        if (parsed != 0) {
            return parsed;
        }
        if (bc_mode) {
            return cmd_compile_bc(src, out);
        }
        if (aot_mode == 3) {
            return cmd_compile_llvm(src, out);
        }
        return cmd_compile(src, out, aot_mode);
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
