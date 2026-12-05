/* fuzz_parser.c — CP-06 fuzz gate (harnais déterministe en processus ;
 * intégration libFuzzer en CP-13, E-012).
 *
 * Soumet au parser des soupes d'octets pseudo-aléatoires tirées d'un
 * alphabet pertinent (mots-clés, opérateurs, ponctuation, newlines)
 * plus quelques octets bruts. Assertions :
 *   - aucun crash, aucun hang (itérations bornées, source borné) ;
 *   - après une erreur, diag renseigné et parsing arrêté ;
 *   - la profondeur et le nombre de noeuds restent bornés (jamais de
 *     stack overflow : SP_ERR_LIMIT) ;
 *   - un source propre non trivial (examples/account.rb) passe.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "arena.h"
#include "ast.h"
#include "parser.h"
#include "resolve.h"
#include "test.h"

#define FUZZ_ROUNDS 20000
#define FUZZ_MAX_LEN 4096

int sp_test_failures = 0;

#ifndef SP_LIBFUZZER /* mode déterministe uniquement (CP-13) */

static FILE *g_dump_sink; /* /dev/null : exerce le dump sur du bruit */

static unsigned long lcg_state = 0x20261204u;

static unsigned long lcg(void)
{
    lcg_state = lcg_state * 6364136223846793005UL + 1442695040888963407UL;
    return lcg_state >> 33;
}

static const char *k_fragments[] = {
    "class", "def", "end", "if", "elsif", "else", "while", "return",
    "break", "next", "nil", "true", "false", "self", "require",
    "ensure", "invariant", "old", "result", "and", "or", "not",
    "x", "y", "foo", "Bar", "@a", "@balance", "1", "0", "2", "999",
    "9223372036854775808", "\"s\"", "+", "-", "*", "/", "%", "==",
    "!=", "<", "<=", ">", ">=", "=", "+=", "-=", "&&", "||", "!",
    ".", ",", ":", "(", ")", "[", "]", "\n", " ", "#c\n",
};
#define FRAG_COUNT (sizeof(k_fragments) / sizeof(k_fragments[0]))

static void fuzz_round(void)
{
    SpArena a;
    SpDiag diag;
    SpAst ast;
    SpParser p;
    SpNodeId prog = SP_NODE_INVALID;
    char buf[FUZZ_MAX_LEN];
    size_t len = (size_t)(lcg() % FUZZ_MAX_LEN);
    size_t i = 0;

    while (i < len) {
        const char *frag = k_fragments[lcg() % FRAG_COUNT];
        size_t flen = strlen(frag);
        size_t r = lcg();

        if (r % 97 == 0) {
            buf[i++] = '\0';            /* NUL brut */
        } else if (r % 97 == 1) {
            buf[i++] = (char)(0x80 + (r % 0x40));
        } else if (i + flen <= len) {
            memcpy(buf + i, frag, flen);
            i += flen;
        } else {
            buf[i++] = (char)('a' + (r % 26));
        }
    }

    memset(&diag, 0, sizeof(diag));
    if (!sp_arena_init(&a, 256 << 10)) {
        ASSERT_TRUE(0);
        return;
    }
    if (sp_ast_init(&ast, &a) &&
        sp_parser_init(&p, buf, len, &a, &diag, &ast)) {
        (void)sp_parser_run(&p, &prog);
        /* soit OK, soit diag renseigné — jamais les deux ni aucun */
        if (prog == SP_NODE_INVALID) {
            ASSERT_TRUE(diag.has_error);
        } else {
            /* bornes de la table et du dump (chemin de récursion) */
            ASSERT_TRUE(sp_ast_node_count(&ast) <= SP_MAX_NODES);
            if (g_dump_sink != NULL) {
                (void)sp_ast_dump(&ast, g_dump_sink, 64);
            }
            /* le resolver doit tenir sur tout AST accepté : succès ou
             * diagnostic, jamais de crash ni de hang (récursion
             * plafonnée à SP_MAX_SYNTAX_DEPTH) */
            {
                SpDiag rdiag = {0};
                SpProgram rp;

                if (!sp_resolve(&a, &rdiag, &ast, prog, &rp)) {
                    ASSERT_TRUE(rdiag.has_error);
                }
            }
        }
    } else {
        ASSERT_TRUE(diag.has_error);
    }
    sp_arena_destroy(&a);
}

static void test_account_parses(void)
{
    FILE *f;
    SpArena a;
    SpDiag diag;
    SpAst ast;
    SpParser p;
    SpNodeId prog = SP_NODE_INVALID;
    char *src;
    long sz;
    size_t got;

    f = fopen("examples/account.rb", "rb");
    ASSERT_TRUE(f != NULL);
    if (!f) {
        return;
    }
    fseek(f, 0, SEEK_END);
    sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    src = malloc((size_t)sz);
    got = src ? fread(src, 1, (size_t)sz, f) : 0;
    fclose(f);
    ASSERT_TRUE(src != NULL && got == (size_t)sz);
    if (!src || got != (size_t)sz) {
        free(src);
        return;
    }
    memset(&diag, 0, sizeof(diag));
    ASSERT_TRUE(sp_arena_init(&a, 1 << 20));
    ASSERT_TRUE(sp_ast_init(&ast, &a));
    ASSERT_TRUE(sp_parser_init(&p, src, got, &a, &diag, &ast));
    ASSERT_TRUE(sp_parser_run(&p, &prog));
    ASSERT_TRUE(prog != SP_NODE_INVALID);
    sp_arena_destroy(&a);
    free(src);
}

/* Programme volumineux : sous la limite de noeuds -> OK ; au-delà
 * (2 MiB de source) -> SP_ERR_LIMIT, jamais un crash ni un hang. */
static void test_large_source(void)
{
    size_t sz = 2u * 1024 * 1024;
    char *src = malloc(sz);

    ASSERT_TRUE(src != NULL);
    if (!src) {
        return;
    }
    /* x = x + 1 sur des dizaines de milliers de lignes */
    {
        size_t off = 0;

        while (off + 32 < sz) {
            int w = snprintf(src + off, 32, "x = x + 1\n");

            if (w <= 0) {
                break;
            }
            off += (size_t)w;
        }
    }
    {
        SpArena a;
        SpDiag diag;
        SpAst ast;
        SpParser p;
        SpNodeId prog = SP_NODE_INVALID;

        memset(&diag, 0, sizeof(diag));
        ASSERT_TRUE(sp_arena_init(&a, 64 << 20));
        if (sp_ast_init(&ast, &a) &&
            sp_parser_init(&p, src, sz, &a, &diag, &ast)) {
            (void)sp_parser_run(&p, &prog);
            /* ~200 000 instructions > SP_MAX_NODES : limite propre */
            ASSERT_TRUE(prog == SP_NODE_INVALID);
            ASSERT_TRUE(diag.has_error);
            if (diag.has_error) {
                ASSERT_STATUS(diag.code, sp_exit_code(SP_ERR_LIMIT));
            }
        } else {
            ASSERT_TRUE(diag.has_error);
        }
        sp_arena_destroy(&a);
    }
    /* version tronquée sous la limite de noeuds : doit passer */
    {
        SpArena a;
        SpDiag diag;
        SpAst ast;
        SpParser p;
        SpNodeId prog = SP_NODE_INVALID;

        memset(&diag, 0, sizeof(diag));
        ASSERT_TRUE(sp_arena_init(&a, 16 << 20));
        if (sp_ast_init(&ast, &a) &&
            sp_parser_init(&p, src, 80 * 1024, &a, &diag, &ast)) {
            ASSERT_TRUE(sp_parser_run(&p, &prog));
            ASSERT_TRUE(prog != SP_NODE_INVALID);
        } else {
            ASSERT_TRUE(diag.has_error);
            ASSERT_TRUE(0);
        }
        sp_arena_destroy(&a);
    }
    free(src);
}

#endif /* !SP_LIBFUZZER */

#ifdef SP_LIBFUZZER

/* Entrée libFuzzer (CP-13, E-012) : octets arbitraires au pipeline
 * parse -> resolve (évaluation exclue : fuzz_eval s'en charge), arène
 * fraîche à chaque appel. */
int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    SpArena a;
    SpDiag diag = {0};
    SpAst ast;
    SpParser p;
    SpNodeId prog = SP_NODE_INVALID;
    SpProgram rp;

    if (!sp_arena_init(&a, 256 << 10)) {
        return 0;
    }
    if (sp_ast_init(&ast, &a) &&
        sp_parser_init(&p, (const char *)data, size, &a, &diag, &ast)) {
        if (!sp_parser_run(&p, &prog)) {
            if (!diag.has_error) {
                abort(); /* échec silencieux : défaut à signaler */
            }
        } else if (prog == SP_NODE_INVALID) {
            abort(); /* succès sans programme : impossible */
        } else if (!sp_resolve(&a, &diag, &ast, prog, &rp) &&
                   !diag.has_error) {
            abort(); /* résolution en échec sans diagnostic */
        }
    } else if (!diag.has_error) {
        abort();
    }
    sp_arena_destroy(&a);
    return 0;
}

#else /* mode déterministe */

/* Rejoue un fichier du corpus : parse + resolve complets, 0 = OK. */
static int run_file(const char *path)
{
    SpArena a;
    SpDiag diag = {0};
    SpAst ast;
    SpParser p;
    SpNodeId prog = SP_NODE_INVALID;
    SpProgram rp;
    FILE *f = fopen(path, "rb");
    char *src;
    long sz;
    size_t got;
    int bad = 0;

    if (!f) {
        printf("fuzz_parser : impossible d'ouvrir %s\n", path);
        return 1;
    }
    fseek(f, 0, SEEK_END);
    sz = ftell(f);
    if (sz < 0) {
        fclose(f);
        printf("fuzz_parser : ftell impossible %s\n", path);
        return 1;
    }
    fseek(f, 0, SEEK_SET);
    src = malloc(sz > 0 ? (size_t)sz : 1);
    got = src ? fread(src, 1, (size_t)sz, f) : 0;
    fclose(f);
    if (!src || got != (size_t)sz) {
        free(src);
        printf("fuzz_parser : lecture impossible %s\n", path);
        return 1;
    }
    if (!sp_arena_init(&a, 1 << 20) || !sp_ast_init(&ast, &a)) {
        printf("fuzz_parser : initialisation impossible %s\n", path);
        bad = 1;
    } else if (!sp_parser_init(&p, src, got, &a, &diag, &ast)) {
        /* premier token invalide : rejet normal s'il est diagnostiqué */
        if (!diag.has_error) {
            printf("fuzz_parser : init en echec sans diagnostic %s\n", path);
            bad = 1;
        }
    } else if (!sp_parser_run(&p, &prog)) {
        if (!diag.has_error) {
            printf("fuzz_parser : echec sans diagnostic %s\n", path);
            bad = 1;
        }
    } else if (!sp_resolve(&a, &diag, &ast, prog, &rp) && !diag.has_error) {
        printf("fuzz_parser : resolution en echec sans diagnostic %s\n", path);
        bad = 1;
    }
    sp_arena_destroy(&a);
    free(src);
    return bad;
}

int main(int argc, char **argv)
{
    int i;

    if (argc > 1) {
        int bad = 0;

        for (i = 1; i < argc; i++) {
            bad += run_file(argv[i]);
        }
        return bad;
    }

    SP_TEST_BEGIN_RUN("fuzz_parser");
    g_dump_sink = fopen("/dev/null", "w");
    for (i = 0; i < FUZZ_ROUNDS; i++) {
        fuzz_round();
    }
    test_account_parses();
    test_large_source();
    if (g_dump_sink != NULL) {
        fclose(g_dump_sink);
    }
    SP_TEST_END_RUN();
}

#endif /* !SP_LIBFUZZER */
