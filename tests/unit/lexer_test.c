/* lexer_test.c — CP-05 unit tests.
 *
 * Covers token kinds, spans, CRLF, EOF handling, escapes, contract
 * keywords, integer magnitude passthrough, and the documented error
 * cases. Also walks the lex_* fixtures in tests/errors and checks the
 * expected diagnostic category from each .expect file.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "lexer.h"
#include "test.h"

int sp_test_failures = 0;

/* Lex a buffer fully; returns number of tokens collected (excluding the
 * final EOF), or -1 on lexer error (diag holds the reason). */
static int lex_all(SpLexer *l, SpToken *tokens, int max)
{
    int n = 0;

    while (n < max) {
        if (!sp_lexer_next(l, &tokens[n])) {
            return -1;
        }
        if (tokens[n].kind == SP_TOK_EOF) {
            return n;
        }
        n++;
    }
    return -1;
}

static void test_basic_stream(void)
{
    SpArena a;
    SpDiag diag = {0};
    SpLexer lx;
    SpToken toks[64];
    int n;

    ASSERT_TRUE(sp_arena_init(&a, 1 << 20));
    ASSERT_TRUE(sp_lexer_init(&lx, "x = 1 + 2\n", 10, &a, &diag));

    n = lex_all(&lx, toks, 64);
    ASSERT_EQ(n, 6); /* x = 1 + 2 NL (EOF excluded) */
    ASSERT_EQ(toks[0].kind, SP_TOK_IDENT);
    ASSERT_EQ(toks[1].kind, SP_TOK_ASSIGN);
    ASSERT_EQ(toks[2].kind, SP_TOK_INTEGER);
    ASSERT_EQ(toks[2].text_len, 1);
    ASSERT_EQ(toks[2].text[0], '1');
    ASSERT_EQ(toks[3].kind, SP_TOK_PLUS);
    ASSERT_EQ(toks[4].kind, SP_TOK_INTEGER);
    ASSERT_EQ(toks[5].kind, SP_TOK_NEWLINE);
    /* toks[6] holds the terminal EOF */

    /* spans: 'x' at offset 0, '2' at offset 8, EOF at 10 */
    ASSERT_EQ(toks[0].offset, 0);
    ASSERT_EQ(toks[0].len, 1);
    ASSERT_EQ(toks[4].offset, 8);
    ASSERT_EQ(toks[4].len, 1);
    ASSERT_EQ(toks[6].offset, 10);
    ASSERT_EQ(toks[6].len, 0);
    ASSERT_EQ(toks[6].text, NULL);

    sp_arena_destroy(&a);
}

static void test_keywords_and_operators(void)
{
    SpArena a;
    SpDiag diag = {0};
    SpLexer lx;
    SpToken toks[64];
    int n;
    const char *src =
        "class Dog < Animal\ndef speak(n)\nrequire ok: n > 0\n"
        "ensure result >= 0\nif x and not y || !z\n@count += 1\nend\nend\n"
        "while x <= 10 && y >= 2\nself.age = 5\nend\n";

    ASSERT_TRUE(sp_arena_init(&a, 1 << 20));
    ASSERT_TRUE(sp_lexer_init(&lx, src, strlen(src), &a, &diag));

    n = lex_all(&lx, toks, 64);
    ASSERT_TRUE(n > 0);

    ASSERT_EQ(toks[0].kind, SP_TOK_KW_CLASS);
    ASSERT_EQ(toks[1].kind, SP_TOK_CLASS_NAME);
    ASSERT_EQ(toks[2].kind, SP_TOK_LT);
    ASSERT_EQ(toks[3].kind, SP_TOK_CLASS_NAME);
    ASSERT_EQ(toks[4].kind, SP_TOK_NEWLINE);
    ASSERT_EQ(toks[5].kind, SP_TOK_KW_DEF);
    ASSERT_EQ(toks[7].kind, SP_TOK_LPAREN);
    ASSERT_EQ(toks[9].kind, SP_TOK_RPAREN);
    /* require ok: n > 0 */
    ASSERT_EQ(toks[11].kind, SP_TOK_KW_REQUIRE);
    ASSERT_EQ(toks[13].kind, SP_TOK_COLON);
    ASSERT_EQ(toks[15].kind, SP_TOK_GT);
    /* ensure result >= 0 */
    ASSERT_EQ(toks[18].kind, SP_TOK_KW_ENSURE);
    ASSERT_EQ(toks[19].kind, SP_TOK_KW_RESULT);
    ASSERT_EQ(toks[20].kind, SP_TOK_GE);
    /* if x and not y || !z */
    ASSERT_EQ(toks[23].kind, SP_TOK_KW_IF);
    ASSERT_EQ(toks[25].kind, SP_TOK_KW_AND);
    ASSERT_EQ(toks[26].kind, SP_TOK_KW_NOT);
    ASSERT_EQ(toks[28].kind, SP_TOK_OR_OR);
    ASSERT_EQ(toks[29].kind, SP_TOK_BANG);
    /* @count += 1 */
    ASSERT_EQ(toks[32].kind, SP_TOK_IVAR);
    ASSERT_EQ(toks[33].kind, SP_TOK_PLUS_ASSIGN);
    /* while x <= 10 && y >= 2 */
    ASSERT_EQ(toks[40].kind, SP_TOK_KW_WHILE);
    ASSERT_EQ(toks[42].kind, SP_TOK_LE);
    ASSERT_EQ(toks[44].kind, SP_TOK_AND_AND);
    ASSERT_EQ(toks[46].kind, SP_TOK_GE);
    /* self.age = 5 */
    ASSERT_EQ(toks[49].kind, SP_TOK_KW_SELF);
    ASSERT_EQ(toks[50].kind, SP_TOK_DOT);
    ASSERT_EQ(toks[52].kind, SP_TOK_ASSIGN);

    sp_arena_destroy(&a);

    /* operator matrix: every multi-char and easily-confused operator */
    {
        SpDiag d2 = {0};
        const char *ops =
            "== != <= >= += -= && || ! < > = + - * / % . , : ( ) [ ] { } |";
        SpLexer l2;
        SpToken t2[32];
        SpArena a3;

        static const SpTokenKind expected[] = {
            SP_TOK_EQ, SP_TOK_NEQ, SP_TOK_LE, SP_TOK_GE,
            SP_TOK_PLUS_ASSIGN, SP_TOK_MINUS_ASSIGN, SP_TOK_AND_AND,
            SP_TOK_OR_OR, SP_TOK_BANG, SP_TOK_LT, SP_TOK_GT, SP_TOK_ASSIGN,
            SP_TOK_PLUS, SP_TOK_MINUS, SP_TOK_STAR, SP_TOK_SLASH,
            SP_TOK_PERCENT, SP_TOK_DOT, SP_TOK_COMMA, SP_TOK_COLON,
            SP_TOK_LPAREN, SP_TOK_RPAREN, SP_TOK_LBRACKET, SP_TOK_RBRACKET,
            /* CP-23 : délimiteurs de bloc */
            SP_TOK_LBRACE, SP_TOK_RBRACE, SP_TOK_PIPE
        };

        ASSERT_TRUE(sp_arena_init(&a3, 1 << 20));
        ASSERT_TRUE(sp_lexer_init(&l2, ops, strlen(ops), &a3, &d2));
        n = lex_all(&l2, t2, 32);
        ASSERT_EQ(n, 27);
        for (int i = 0; i < 27 && i < n; i++) {
            ASSERT_EQ(t2[i].kind, expected[i]);
        }
        sp_arena_destroy(&a3);
    }
}

static void test_string_escapes(void)
{
    SpArena a;
    SpDiag diag = {0};
    SpLexer lx;
    SpToken toks[16];
    int n;
    const char *src = "s = \"a\\tb\\nc\\\"d\\\\e\\0f\"\n";

    ASSERT_TRUE(sp_arena_init(&a, 1 << 20));
    ASSERT_TRUE(sp_lexer_init(&lx, src, strlen(src), &a, &diag));

    n = lex_all(&lx, toks, 16);
    ASSERT_TRUE(n > 0);
    ASSERT_EQ(toks[2].kind, SP_TOK_STRING);
    ASSERT_EQ(toks[2].text_len, 11);
    ASSERT_TRUE(toks[2].text != NULL);
    if (toks[2].text != NULL) {
        ASSERT_EQ(toks[2].text[0], 'a');
        ASSERT_EQ(toks[2].text[1], '\t');
        ASSERT_EQ(toks[2].text[2], 'b');
        ASSERT_EQ(toks[2].text[3], '\n');
        ASSERT_EQ(toks[2].text[4], 'c');
        ASSERT_EQ(toks[2].text[5], '"');
        ASSERT_EQ(toks[2].text[6], 'd');
        ASSERT_EQ(toks[2].text[7], '\\');
        ASSERT_EQ(toks[2].text[8], 'e');
        ASSERT_EQ(toks[2].text[9], '\0');
        ASSERT_EQ(toks[2].text[10], 'f');
    }
    /* source span includes quotes and escapes: 16 inner chars + 2 quotes */
    ASSERT_EQ(toks[2].len, 18);

    sp_arena_destroy(&a);
}

static void test_integer_magnitude(void)
{
    SpArena a;
    SpDiag diag = {0};
    SpLexer lx;
    SpToken toks[16];
    int n;
    /* 9223372036854775808 = 2^63 : the lexer must pass this through,
     * the parser decides the INT64_MIN special case. */
    const char *src = "9223372036854775808\n1_000_000\n";

    ASSERT_TRUE(sp_arena_init(&a, 1 << 20));
    ASSERT_TRUE(sp_lexer_init(&lx, src, strlen(src), &a, &diag));

    n = lex_all(&lx, toks, 16);
    ASSERT_EQ(n, 4); /* two ints, two newlines */
    ASSERT_EQ(toks[0].kind, SP_TOK_INTEGER);
    ASSERT_EQ(toks[0].text_len, 19);
    ASSERT_TRUE(toks[0].text != NULL);
    if (toks[0].text != NULL) {
        ASSERT_EQ(toks[0].text[0], '9');
        ASSERT_EQ(toks[0].text[18], '8');
    }
    ASSERT_EQ(toks[2].kind, SP_TOK_INTEGER);
    ASSERT_EQ(toks[2].text_len, 7); /* 1000000 */
    ASSERT_TRUE(toks[2].text != NULL);
    if (toks[2].text != NULL) {
        ASSERT_EQ(toks[2].text[0], '1');
        ASSERT_EQ(toks[2].text[6], '0');
    }

    sp_arena_destroy(&a);
}

static void test_crlf_and_eof(void)
{
    SpArena a;
    SpDiag diag = {0};
    SpLexer lx;
    SpToken toks[16];
    int n;

    ASSERT_TRUE(sp_arena_init(&a, 1 << 20));

    /* CRLF counts as one newline; EOF ends the last statement. */
    ASSERT_TRUE(sp_lexer_init(&lx, "x = 1\r\ny = 2", 12, &a, &diag));
    n = lex_all(&lx, toks, 16);
    ASSERT_EQ(n, 7); /* x = 1 NL y = 2 (EOF excluded) */
    ASSERT_EQ(toks[3].kind, SP_TOK_NEWLINE);
    ASSERT_EQ(toks[3].len, 2);
    ASSERT_EQ(toks[4].kind, SP_TOK_IDENT);
    ASSERT_EQ(toks[4].line, 2);
    ASSERT_EQ(toks[4].col, 1);
    ASSERT_EQ(toks[4].offset, 7);

    /* EOF ends the last statement */
    {
        SpDiag d2 = {0};

        ASSERT_TRUE(sp_lexer_init(&lx, "x = 1 # trailing note", 22, &a, &d2));
        n = lex_all(&lx, toks, 16);
        ASSERT_EQ(n, 3); /* x = 1, EOF */
        ASSERT_FALSE(d2.has_error);
    }

    sp_arena_destroy(&a);
}

static void test_errors(void)
{
    SpArena a;
    SpArena a2;
    SpDiag diag;
    SpLexer lx;
    SpToken tok;

    /* Lengths via sizeof - 1 : no accidental reliance on the literal's
     * own NUL terminator as "source". */
#define LIT(s) s, sizeof(s) - 1
    struct {
        const char *src;
        size_t len;
        SpErrorCode code;
        const char *label;
    } cases[] = {
        { LIT("x = \"abc"),    SP_ERR_SYNTAX,      "unterminated" },
        { LIT("x = \"a\\q\""), SP_ERR_SYNTAX,      "bad escape" },
        { LIT("x = 1\ry = 2"), SP_ERR_SYNTAX,      "lone CR" },
        { LIT("x = 09"),       SP_ERR_SYNTAX,      "leading zero" },
        { LIT("x = 0x1F"),     SP_ERR_SYNTAX,      "hex after zero" },
        { LIT("@1 = 2"),       SP_ERR_SYNTAX,      "bad ivar" },
        { LIT("$x = 1"),       SP_ERR_SYNTAX,      "unknown char $" },
        { LIT("x = 1 ; y"),    SP_ERR_SYNTAX,      "semicolon" },
        /* CP-23 : '|', '{' et '}' sont des tokens valides (blocs) ;
         * remplacés ici par des caractères toujours inconnus. */
        { LIT("x = 1 ~ 2"),    SP_ERR_SYNTAX,      "unknown char ~" },
        { LIT("x = 1 ^ 2"),    SP_ERR_SYNTAX,      "unknown char ^" },
        { LIT("x = 1 & 2"),    SP_ERR_SYNTAX,      "single ampersand" },
    };
#undef LIT

    ASSERT_TRUE(sp_arena_init(&a, 1 << 20));
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        memset(&diag, 0, sizeof(diag));
        ASSERT_TRUE(sp_lexer_init(&lx, cases[i].src, cases[i].len, &a, &diag));
        while (sp_lexer_next(&lx, &tok)) {
            if (tok.kind == SP_TOK_EOF) {
                break;
            }
        }
        ASSERT_TRUE(diag.has_error);
        if (diag.has_error) {
            ASSERT_STATUS(diag.code, sp_exit_code(cases[i].code));
        }
    }

    /* explicit raw NUL inside a string (can't write that as a literal) */
    {
        static const char nul_src[] = { 's', ' ', '=', ' ', '"', 'a',
                                        '\0', 'b', '"', '\n' };

        memset(&diag, 0, sizeof(diag));
        ASSERT_TRUE(sp_lexer_init(&lx, nul_src, sizeof(nul_src), &a, &diag));
        while (sp_lexer_next(&lx, &tok)) {
            if (tok.kind == SP_TOK_EOF) {
                break;
            }
        }
        ASSERT_TRUE(diag.has_error);
        if (diag.has_error) {
            ASSERT_STATUS(diag.code, sp_exit_code(SP_ERR_SYNTAX));
        }
    }

    /* OOM during string decode: arm the first allocation, but first
     * consume the tokens that don't allocate (IDENT, ASSIGN). */
    {
        memset(&diag, 0, sizeof(diag));
        ASSERT_TRUE(sp_lexer_init(&lx, "s = \"hello\"", 11, &a, &diag));
        ASSERT_TRUE(sp_lexer_next(&lx, &tok)); /* s */
        ASSERT_TRUE(sp_lexer_next(&lx, &tok)); /* = */
        sp_arena_test_arm(1);                  /* decoded alloc fails */
        ASSERT_FALSE(sp_lexer_next(&lx, &tok));
        ASSERT_TRUE(diag.has_error);
        if (diag.has_error) {
            ASSERT_STATUS(diag.code, sp_exit_code(SP_ERR_OUT_OF_MEMORY));
        }
        sp_arena_test_arm(0);
    }

    /* OOM during integer magnitude copy */
    {
        memset(&diag, 0, sizeof(diag));
        ASSERT_TRUE(sp_lexer_init(&lx, "x = 12345", 9, &a, &diag));
        ASSERT_TRUE(sp_lexer_next(&lx, &tok)); /* x */
        ASSERT_TRUE(sp_lexer_next(&lx, &tok)); /* = */
        sp_arena_test_arm(1);                  /* magnitude alloc fails */
        ASSERT_FALSE(sp_lexer_next(&lx, &tok));
        ASSERT_TRUE(diag.has_error);
        if (diag.has_error) {
            ASSERT_STATUS(diag.code, sp_exit_code(SP_ERR_OUT_OF_MEMORY));
        }
        sp_arena_test_arm(0);
    }

    /* token too long: 1 MiB + 1 identifier */
    {
        char *big = malloc(SP_MAX_TOKEN_BYTES + 2);

        ASSERT_TRUE(big != NULL);
        if (big) {
            memset(big, 'a', SP_MAX_TOKEN_BYTES + 1);
            memset(&diag, 0, sizeof(diag));
            ASSERT_TRUE(sp_lexer_init(&lx, big, SP_MAX_TOKEN_BYTES + 1, &a,
                                      &diag));
            ASSERT_FALSE(sp_lexer_next(&lx, &tok));
            ASSERT_TRUE(diag.has_error);
            if (diag.has_error) {
                ASSERT_STATUS(diag.code, sp_exit_code(SP_ERR_LIMIT));
            }
            free(big);
        }
    }

    /* too many tokens: SP_MAX_TOKENS + 1 single-digit integers */
    {
        size_t n_ints = SP_MAX_TOKENS + 1;
        char *big = malloc(n_ints * 2);
        size_t w = 0;
        int emitted = 0;

        ASSERT_TRUE(big != NULL);
        if (big) {
            for (size_t i = 0; i < n_ints; i++) {
                big[w++] = '1';
                big[w++] = ' ';
            }
            memset(&diag, 0, sizeof(diag));
            ASSERT_TRUE(sp_arena_init(&a2, 64 << 20));
            ASSERT_TRUE(sp_lexer_init(&lx, big, w, &a2, &diag));
            while (sp_lexer_next(&lx, &tok)) {
                if (tok.kind == SP_TOK_EOF) {
                    break;
                }
                emitted++;
            }
            ASSERT_TRUE(diag.has_error);
            if (diag.has_error) {
                ASSERT_STATUS(diag.code, sp_exit_code(SP_ERR_LIMIT));
            }
            /* exactly SP_MAX_TOKENS succeed, the next one fails */
            ASSERT_EQ(emitted, (long long)SP_MAX_TOKENS);
            free(big);
        }
        sp_arena_destroy(&a2);
    }

    /* empty source: single EOF, no error */
    memset(&diag, 0, sizeof(diag));
    ASSERT_TRUE(sp_lexer_init(&lx, "", 0, &a, &diag));
    ASSERT_TRUE(sp_lexer_next(&lx, &tok));
    ASSERT_EQ(tok.kind, SP_TOK_EOF);
    ASSERT_FALSE(diag.has_error);

    sp_arena_destroy(&a);
}

static void test_account_fixture_lexes_clean(void)
{
    SpArena a;
    SpDiag diag = {0};
    SpLexer lx;
    SpToken tok;
    FILE *f;
    char *src;
    long sz;
    size_t got;
    int seen_class = 0, seen_require = 0;

    f = fopen("examples/account.rb", "r");
    ASSERT_TRUE(f != NULL);
    if (!f) {
        return;
    }
    fseek(f, 0, SEEK_END);
    sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    ASSERT_TRUE(sp_arena_init(&a, 4 << 20));
    src = sp_arena_alloc_array(&a, (size_t)sz + 1, sizeof(char));
    got = src ? fread(src, 1, (size_t)sz, f) : 0;
    fclose(f);
    ASSERT_TRUE(src != NULL && got == (size_t)sz);
    if (!src || got != (size_t)sz) {
        sp_arena_destroy(&a);
        return;
    }
    ASSERT_TRUE(sp_lexer_init(&lx, src, got, &a, &diag));
    while (sp_lexer_next(&lx, &tok)) {
        if (tok.kind == SP_TOK_EOF) {
            break;
        }
        if (tok.kind == SP_TOK_KW_CLASS) {
            seen_class++;
        }
        if (tok.kind == SP_TOK_KW_REQUIRE) {
            seen_require++;
        }
    }
    ASSERT_FALSE(diag.has_error);
    ASSERT_TRUE(seen_class > 0);
    ASSERT_TRUE(seen_require > 0);

    sp_arena_destroy(&a);
}

static void lex_fixture(const char *name, SpErrorCode expected)
{
    SpArena a;
    SpDiag diag = {0};
    SpLexer lx;
    SpToken tok;
    char path[256];
    FILE *f;
    long sz;
    char *src;
    size_t got;

    snprintf(path, sizeof(path), "tests/errors/%s.rb", name);
    f = fopen(path, "rb");
    ASSERT_TRUE(f != NULL);
    if (!f) {
        return;
    }
    fseek(f, 0, SEEK_END);
    sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    ASSERT_TRUE(sp_arena_init(&a, 4 << 20));
    src = sp_arena_alloc_array(&a, (size_t)sz + 1, sizeof(char));
    got = src ? fread(src, 1, (size_t)sz, f) : 0;
    fclose(f);
    ASSERT_TRUE(src != NULL && got == (size_t)sz);
    if (!src || got != (size_t)sz) {
        sp_arena_destroy(&a);
        return;
    }
    ASSERT_TRUE(sp_lexer_init(&lx, src, got, &a, &diag));
    while (sp_lexer_next(&lx, &tok)) {
        if (tok.kind == SP_TOK_EOF) {
            break;
        }
    }
    ASSERT_TRUE(diag.has_error);
    if (diag.has_error) {
        ASSERT_STATUS(diag.code, sp_exit_code(expected));
    }
    sp_arena_destroy(&a);
}

static void test_lex_fixtures(void)
{
    static const struct {
        const char *name;
        SpErrorCode code;
    } fixtures[] = {
        { "lex_unterminated_string", SP_ERR_SYNTAX },
        { "lex_bad_escape",          SP_ERR_SYNTAX },
        { "lex_raw_nul_string",      SP_ERR_SYNTAX },
        { "lex_lone_cr",             SP_ERR_SYNTAX },
        { "lex_leading_zero",        SP_ERR_SYNTAX },
        { "lex_bad_ivar",            SP_ERR_SYNTAX },
        { "lex_unknown_char",        SP_ERR_SYNTAX },
        { "lex_semicolon",           SP_ERR_SYNTAX },
        /* CP-23 : lex_pipe / lex_brace ne sont plus des erreurs de
         * lexer ('|', '{', '}' sont des tokens de bloc) — couverts
         * côté parser (SP_ERR_SYNTAX). */
        { "lex_token_too_long",      SP_ERR_LIMIT },
    };

    for (size_t i = 0; i < sizeof(fixtures) / sizeof(fixtures[0]); i++) {
        lex_fixture(fixtures[i].name, fixtures[i].code);
    }
}

int main(void)
{
    SP_TEST_BEGIN_RUN("lexer_test");
    test_basic_stream();
    test_keywords_and_operators();
    test_string_escapes();
    test_integer_magnitude();
    test_crlf_and_eof();
    test_errors();
    test_account_fixture_lexes_clean();
    test_lex_fixtures();
    SP_TEST_END_RUN();
}
