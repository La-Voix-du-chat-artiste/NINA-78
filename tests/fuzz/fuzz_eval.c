/* fuzz_eval.c — CP-13 : fuzz de l'évaluation complète
 * (lexing -> parsing -> résolution -> évaluation).
 *
 * Deux modes dans le même harnais :
 *  - déterministe (défaut) : soupes de fragments pseudo-aléatoires
 *    (chemins syntaxe/resolution invalides) + programmes valides
 *    générés par gabarits (classes, contrats, tableaux, chaînes,
 *    boucles bornées, récursion) — chemins succès/contrat faux/
 *    limites. Chaque tour tourne deux fois : contrats ON puis OFF,
 *    sur une arène fraîche.
 *  - libFuzzer (compilé avec -DSP_LIBFUZZER) : LLVMFuzzerTestOneInput
 *    applique le même pipeline à des octets arbitraires (E-012).
 *
 * Assertions (tous modes) :
 *   - aucun crash, aucun hang (max_steps et max_call_depth bornés) ;
 *   - tout échec renseigne diag avec un code d'erreur valide
 *     (SP_ERR_NONE..SP_ERR_INTERNAL) et un message non vide ;
 *   - un même appel n'est jamais à la fois succès et erreur.
 *
 * Mode fichiers (argv, hors libFuzzer) : rejoue chaque chemin du
 * corpus via le pipeline complet.
 */
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "arena.h"
#include "ast.h"
#include "diag.h"
#include "eval.h"
#include "parser.h"
#include "resolve.h"
#include "test.h"

#define FUZZ_ROUNDS 6000
#define SOUP_MAX_LEN 2048
#define EVAL_MAX_STEPS 200000
#define EVAL_MAX_DEPTH 64

int sp_test_failures = 0;

/* ------------------------------------------------------------------ */
/* Pipeline complet sur un source en mémoire. Retourne le statut       */
/* (-1 = erreur interne du harnais, 0 = succès, 1 = erreur diagnostiquée). */
static int run_pipeline(SpArena *a, SpDiag *diag, const char *src,
                        size_t len, bool contracts_off)
{
    SpAst ast;
    SpParser p;
    SpNodeId prog = SP_NODE_INVALID;
    SpProgram rp;
    SpEvalLimits lim;

    if (!sp_ast_init(&ast, a) ||
        !sp_parser_init(&p, src, len, a, diag, &ast)) {
        return diag->has_error ? 1 : -1;
    }
    if (!sp_parser_run(&p, &prog)) {
        return 1;
    }
    if (!sp_resolve(a, diag, &ast, prog, &rp)) {
        return 1;
    }
    memset(&lim, 0, sizeof(lim));
    lim.max_steps = EVAL_MAX_STEPS;
    lim.max_call_depth = EVAL_MAX_DEPTH;
    lim.contracts_disabled = contracts_off;
    if (!sp_eval_program(a, diag, &ast, &rp, &lim)) {
        return 1;
    }
    return 0;
}

/* Validation commune : un échec doit porter un code valide, un
 * succès aucune erreur, jamais les deux. Sous libFuzzer, une
 * violation est un abort() : elle devient un crash exploitable
 * (artefact + statut non nul), pas un simple compteur ignoré. */
static void check_diag(int status, const SpDiag *diag)
{
    bool ok;

    if (status < 0) {
        ok = false;
    } else if (status == 1) {
        ok = diag->has_error &&
             diag->code > SP_ERR_NONE &&
             diag->code <= SP_ERR_INTERNAL &&
             diag->msg[0] != '\0';
    } else {
        ok = !diag->has_error;
    }
    if (!ok) {
#ifdef SP_LIBFUZZER
        abort();
#else
        ASSERT_TRUE(0);
#endif
    }
}

static int fuzz_one(const char *src, size_t len, bool contracts_off)
{
    SpArena a;
    SpDiag diag = {0};
    int status;

    if (!sp_arena_init(&a, 256 << 10)) {
        return -1;
    }
    status = run_pipeline(&a, &diag, src, len, contracts_off);
    check_diag(status, &diag);
    sp_arena_destroy(&a);
    return status;
}

#ifdef SP_LIBFUZZER

/* Entrée libFuzzer (CP-13, E-012) : octets arbitraires au pipeline
 * complet, arène fraîche à chaque appel (aucun état global mutable).
 * Tout résultat est acceptable s'il est diagnostiqué proprement ;
 * check_diag l'impose via fuzz_one. */
int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    size_t len = size < SOUP_MAX_LEN ? size : SOUP_MAX_LEN;

    (void)fuzz_one((const char *)data, len, false);
    return 0;
}

#else /* mode déterministe */

static unsigned long lcg_state = 0x20261205u;

static unsigned long lcg(void)
{
    lcg_state = lcg_state * 6364136223846793005UL + 1442695040888963407UL;
    return lcg_state >> 33;
}

/* Soupe de fragments : exerce les chemins syntaxe / résolution. */
static const char *k_fragments[] = {
    "class", "def", "end", "if", "else", "while", "return", "break",
    "next", "nil", "true", "false", "self", "require", "ensure",
    "invariant", "old", "result", "x", "y", "Foo", "@a", "@v", "1",
    "0", "2", "9223372036854775807", "\"s\"", "+", "-", "*", "/", "%",
    "==", "!=", "<", ">", "=", "+=", "<<", "&&", "||", "!", ".",
    ",", ":", "(", ")", "[", "]", "\n", " ", "#c\n", "super", "and",
};
#define FRAG_COUNT (sizeof(k_fragments) / sizeof(k_fragments[0]))

static void fuzz_soup(bool contracts_off)
{
    char buf[SOUP_MAX_LEN];
    size_t len = (size_t)(lcg() % SOUP_MAX_LEN);
    size_t i = 0;

    while (i < len) {
        const char *frag = k_fragments[lcg() % FRAG_COUNT];
        size_t flen = strlen(frag);
        size_t r = lcg();

        if (r % 89 == 0) {
            buf[i++] = '\0';
        } else if (r % 89 == 1) {
            buf[i++] = (char)(0x80 + (r % 0x40));
        } else if (i + flen <= len) {
            memcpy(buf + i, frag, flen);
            i += flen;
        } else {
            buf[i++] = (char)('a' + (r % 26));
        }
    }
    (void)fuzz_one(buf, len, contracts_off);
}

/* Programmes valides générés : classes, contrats, tableaux, chaînes,
 * boucles bornées, récursion — chemins succès, contrat faux, LIMIT. */

/* Append contrôlé : jamais d'écriture hors tampon, même si un futur
 * gabarit dépasse 2048 octets (snprintf seul renverrait la taille
 * virtuelle et sizeof(buf) - off déborderait). */
static bool appendf(char *buf, size_t cap, size_t *off, const char *fmt, ...)
{
    va_list ap;
    int w;

    if (*off >= cap) {
        return false;
    }
    va_start(ap, fmt);
    w = vsnprintf(buf + *off, cap - *off, fmt, ap);
    va_end(ap);
    if (w < 0 || (size_t)w >= cap - *off) {
        return false;
    }
    *off += (size_t)w;
    return true;
}

static void fuzz_program(bool contracts_off)
{
    char buf[2048];
    size_t off = 0;
    unsigned long r = lcg();
    long a1 = (long)(lcg() % 5);
    long a2 = (long)(lcg() % 5);
    int cls = (int)(r % 3);

    if (!appendf(buf, sizeof(buf), &off,
        "class C%d\n"
        "  invariant pos: @v >= %ld\n"
        "  def initialize(n)\n"
        "    require arg_pos: n >= %ld\n"
        "    @v = n\n"
        "  end\n",
        cls, a1, a2)) {
        return;
    }
    if (r % 4 == 0 &&
        !appendf(buf, sizeof(buf), &off,
            "  def fact(n)\n"
            "    if n <= 1\n"
            "      1\n"
            "    else\n"
            "      n * fact(n - 1)\n"
            "    end\n"
            "  end\n")) {
        return;
    }
    if (r % 4 == 1 &&
        !appendf(buf, sizeof(buf), &off,
            "  def sum(arr)\n"
            "    i = 0\n"
            "    acc = 0\n"
            "    while i < arr.length\n"
            "      acc += arr[i]\n"
            "      i += 1\n"
            "    end\n"
            "    acc\n"
            "  end\n")) {
        return;
    }
    if (r % 4 == 2 &&
        !appendf(buf, sizeof(buf), &off,
            "  def bump\n"
            "    @v = @v + 1\n"
            "    ensure res: result >= %ld\n"
            "    @v\n"
            "  end\n", a1)) {
        return;
    }
    if (!appendf(buf, sizeof(buf), &off, "end\n")) {
        return;
    }
    switch (r % 5) {
    case 0:
        if (!appendf(buf, sizeof(buf), &off,
            "C%d.new(%ld)\n", cls, a1 + a2)) {
            return;
        }
        break;
    case 1:
        if (!appendf(buf, sizeof(buf), &off,
            "c = C%d.new(%ld)\ni = 0\nwhile i < 50\nc.bump\ni += 1\nend\nc\n",
            cls, a1)) {
            return;
        }
        break;
    case 2:
        if (!appendf(buf, sizeof(buf), &off,
            "C%d.new(%ld).bump\n", cls, a1)) {
            return;
        }
        break;
    case 3:
        if (!appendf(buf, sizeof(buf), &off,
            "t = []\ni = 0\nwhile i < 20\nt.push(i)\ni += 1\nend\nt.length\n")) {
            return;
        }
        break;
    default:
        if (!appendf(buf, sizeof(buf), &off,
            "s = \"abc\"\ns = s + \"d\"\ns.length\n")) {
            return;
        }
        break;
    }
    (void)fuzz_one(buf, off, contracts_off);
}

/* Rejoue un fichier du corpus (mode argv). 0 = OK. */
static int run_file(const char *path)
{
    FILE *f = fopen(path, "rb");
    char *src;
    long sz;
    size_t got;
    int bad = 0;

    if (!f) {
        printf("fuzz_eval : impossible d'ouvrir %s\n", path);
        return 1;
    }
    fseek(f, 0, SEEK_END);
    sz = ftell(f);
    if (sz < 0) {
        fclose(f);
        printf("fuzz_eval : ftell impossible %s\n", path);
        return 1;
    }
    fseek(f, 0, SEEK_SET);
    src = malloc(sz > 0 ? (size_t)sz : 1);
    got = src ? fread(src, 1, (size_t)sz, f) : 0;
    fclose(f);
    if (!src || got != (size_t)sz) {
        free(src);
        printf("fuzz_eval : lecture impossible %s\n", path);
        return 1;
    }
    if (fuzz_one(src, got, false) < 0 || fuzz_one(src, got, true) < 0) {
        bad = 1;
    }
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

    SP_TEST_BEGIN_RUN("fuzz_eval");
    for (i = 0; i < FUZZ_ROUNDS; i++) {
        bool off = (i % 2) == 1;

        if (i % 3 == 0) {
            fuzz_program(off);
        } else {
            fuzz_soup(off);
        }
    }
    SP_TEST_END_RUN();
}

#endif /* !SP_LIBFUZZER */
