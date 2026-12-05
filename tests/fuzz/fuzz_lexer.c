/* fuzz_lexer.c — CP-05 fuzz gate (E-012 libFuzzer integration comes in
 * CP-13; this is the deterministic in-process harness).
 *
 * Feeds the lexer pseudo-random byte soup drawn from a lexer-relevant
 * alphabet (quotes, backslashes, digits, letters, CR, #, braces) plus
 * occasional raw NUL and high bytes. Assertions:
 *   - no crash, no hang (bounded iterations, bounded input size);
 *   - every successful sp_lexer_next strictly advances l->pos, or
 *     emits terminal EOF (no infinite loops);
 *   - after an error the diag is populated and lexing stops.
 *
 * Also accepts file paths as argv: lexes each fully (8 MiB gate file
 * check lives here too).
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "arena.h"
#include "lexer.h"
#include "test.h"

#define FUZZ_ROUNDS 20000
#define FUZZ_MAX_LEN 4096

int sp_test_failures = 0;

#ifndef SP_LIBFUZZER /* mode déterministe uniquement (CP-13) */

static unsigned long lcg_state = 0x20261204u;

static unsigned long lcg(void)
{
    lcg_state = lcg_state * 6364136223846793005UL + 1442695040888963407UL;
    return lcg_state >> 33;
}

static const char k_alphabet[] = {
    'a', 'z', 'A', 'Z', '0', '1', '9', '_', ' ', '\t', '\n', '\r', '#',
    '"', '\\', '+', '-', '=', '<', '>', '!', '.', ',', ':', '(', ')',
    '[', ']', '{', '}', '|', '&', ';', '$', '@', '/', '%', '*', '?'
};
#define ALPHA_LEN (sizeof(k_alphabet) / sizeof(k_alphabet[0]))

static void fuzz_round(void)
{
    SpArena a;
    SpDiag diag = {0};
    SpLexer lx;
    SpToken tok;
    char buf[FUZZ_MAX_LEN];
    size_t len = (size_t)(lcg() % FUZZ_MAX_LEN);
    size_t last_pos;
    size_t guard = 0;
    bool eof_seen = false;

    for (size_t i = 0; i < len; i++) {
        unsigned long r = lcg();

        if (r % 50 == 0) {
            buf[i] = '\0';              /* raw NUL pressure */
        } else if (r % 50 == 1) {
            buf[i] = (char)(0x80 + (r % 0x40)); /* high bytes */
        } else {
            buf[i] = k_alphabet[lcg() % ALPHA_LEN];
        }
    }

    if (!sp_arena_init(&a, 256 << 10)) {
        ASSERT_TRUE(0);
        return;
    }
    ASSERT_TRUE(sp_lexer_init(&lx, buf, len, &a, &diag));

    last_pos = lx.pos;
    while (guard++ < SP_MAX_TOKENS + 8) {
        if (!sp_lexer_next(&lx, &tok)) {
            ASSERT_TRUE(diag.has_error);
            break;
        }
        /* progress: EOF may not move pos; every other token must. */
        if (tok.kind == SP_TOK_EOF) {
            eof_seen = true;
            break;
        }
        ASSERT_TRUE(lx.pos > last_pos);
        last_pos = lx.pos;
    }
    /* no infinite loops: must reach either error, EOF, or the guard */
    ASSERT_TRUE(eof_seen || diag.has_error ||
                guard >= (size_t)SP_MAX_TOKENS + 8);
    sp_arena_destroy(&a);
}

/* 8 MiB gate file: clean source that must lex without error, fast. */
static void test_large_source(void)
{
    SpArena a;
    SpDiag diag = {0};
    SpLexer lx;
    SpToken tok;
    size_t sz = 8u * 1024 * 1024;
    char *src = malloc(sz);
    size_t line_bytes = 0;
    int toks = 0;

    ASSERT_TRUE(src != NULL);
    if (!src) {
        return;
    }
    /* "x = 1 # pad...\n" style lines filling exactly 8 MiB */
    while (line_bytes < sz) {
        size_t room = sz - line_bytes;
        size_t take = room < 80 ? room : 80;

        memset(src + line_bytes, 'x', take - 1);
        src[line_bytes + take - 1] = '\n';
        line_bytes += take;
    }
    /* make it a comment-heavy file so lexing is exercised, not tokens */
    for (size_t i = 0; i < sz; i += 80) {
        src[i] = '#';
    }

    ASSERT_TRUE(sp_arena_init(&a, 4 << 20));
    ASSERT_TRUE(sp_lexer_init(&lx, src, sz, &a, &diag));
    while (sp_lexer_next(&lx, &tok)) {
        if (tok.kind == SP_TOK_EOF) {
            break;
        }
        toks++;
        ASSERT_TRUE(lx.pos <= sz);
    }
    ASSERT_FALSE(diag.has_error);
    ASSERT_TRUE(toks > 0); /* one NEWLINE token per comment line, then EOF */
    sp_arena_destroy(&a);
    free(src);
}

/* File mode: lex each argv path, report result, never crash. */
static int lex_file(const char *path)
{
    SpArena a;
    SpDiag diag = {0};
    SpLexer lx;
    SpToken tok;
    FILE *f = fopen(path, "rb");
    long sz;
    char *src;
    size_t got;

    if (!f) {
        printf("fuzz: cannot open %s\n", path);
        return 1;
    }
    fseek(f, 0, SEEK_END);
    sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (!sp_arena_init(&a, 4 << 20)) {
        fclose(f);
        return 1;
    }
    src = sp_arena_alloc_array(&a, (size_t)sz + 1, 1);
    got = src ? fread(src, 1, (size_t)sz, f) : 0;
    fclose(f);
    if (!src || got != (size_t)sz) {
        sp_arena_destroy(&a);
        return 1;
    }
    ASSERT_TRUE(sp_lexer_init(&lx, src, got, &a, &diag));
    while (sp_lexer_next(&lx, &tok)) {
        if (tok.kind == SP_TOK_EOF) {
            break;
        }
        ASSERT_TRUE(lx.pos <= got);
    }
    sp_arena_destroy(&a);
    return 0;
}

#endif /* !SP_LIBFUZZER */

#ifdef SP_LIBFUZZER

/* Entrée libFuzzer (CP-13, E-012) : octets arbitraires au lexer,
 * arène fraîche à chaque appel, assertions identiques au mode
 * déterministe. */
int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    SpArena a;
    SpDiag diag = {0};
    SpLexer lx;
    SpToken tok;
    size_t guard = 0;
    size_t last_pos;

    if (!sp_arena_init(&a, 256 << 10)) {
        return 0;
    }
    if (sp_lexer_init(&lx, (const char *)data, size, &a, &diag)) {
        last_pos = lx.pos;
        while (guard++ < SP_MAX_TOKENS + 8) {
            if (!sp_lexer_next(&lx, &tok)) {
                if (!diag.has_error) {
                    abort(); /* échec silencieux : défaut à signaler */
                }
                break;
            }
            if (tok.kind == SP_TOK_EOF) {
                break;
            }
            if (lx.pos <= last_pos) {
                abort(); /* pas de progrès : boucle infinie */
            }
            last_pos = lx.pos;
        }
    }
    sp_arena_destroy(&a);
    return 0;
}

#else /* mode déterministe */

int main(int argc, char **argv)
{
    if (argc > 1) {
        int bad = 0;

        for (int i = 1; i < argc; i++) {
            bad += lex_file(argv[i]);
        }
        return bad;
    }

    SP_TEST_BEGIN_RUN("fuzz_lexer");
    for (int i = 0; i < FUZZ_ROUNDS; i++) {
        fuzz_round();
    }
    test_large_source();
    SP_TEST_END_RUN();
}

#endif /* !SP_LIBFUZZER */
