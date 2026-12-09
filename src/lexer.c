/* lexer.c — analyse lexicale du sous-ensemble Ruby (CP-05).
 *
 * Aucune allocation hors arène ; aucune lecture hors [src, src+len) :
 * la fin de source est détectée par longueur, jamais par NUL sentinelle
 * (le '\0' terminal du buffer vm est une commodité, pas une garantie).
 */
#include "lexer.h"

#include <string.h>

#include "checked.h"

/* ---------------------------------------------------------------- */
/* Outils internes                                                   */
/* ---------------------------------------------------------------- */

static bool fail(SpLexer *l, SpErrorCode code, uint32_t line, uint32_t col,
                 const char *fmt, ...)
{
    va_list ap;

    va_start(ap, fmt);
    sp_diag_set_v(l->diag, code, line, col, fmt, ap);
    va_end(ap);
    return false;
}

/* Caractère à pos+ahead ; false si hors source (fin réelle).
 * Aucune addition non contrôlée : pos <= len est un invariant du lexer,
 * donc pos + ahead < len s'écrit ahead < len - pos. */
static bool peek(const SpLexer *l, size_t ahead, char *out)
{
    if (l->pos >= l->len || ahead >= l->len - l->pos) {
        return false;
    }
    *out = l->src[l->pos + ahead];
    return true;
}

/* Position (ligne, colonne 1-based) d'un offset absolu du source.
 * O(offset) : uniquement utilisé sur le chemin d'erreur, où la
 * première erreur gagne de toute façon. */
static uint32_t line_of(const SpLexer *l, size_t offset)
{
    uint32_t line = 1;
    size_t i;

    for (i = 0; i < offset && i < l->len; i++) {
        if (l->src[i] == '\n') {
            line++;
        }
    }
    return line;
}

static uint32_t col_of(const SpLexer *l, size_t offset)
{
    uint32_t col = 1;
    size_t i;

    for (i = 0; i < offset && i < l->len; i++) {
        if (l->src[i] == '\n') {
            col = 1;
        } else {
            col++;
        }
    }
    return col;
}

/* Avance de n octets en tenant la ligne/colonne à jour. */
static void advance(SpLexer *l, size_t n)
{
    size_t i;

    for (i = 0; i < n; i++) {
        if (l->src[l->pos + i] == '\n') {
            l->line++;
            l->col = 1;
        } else {
            l->col++;
        }
    }
    l->pos += n;
}

static bool is_digit(char c)
{
    return c >= '0' && c <= '9';
}

static bool is_lower(char c)
{
    return (c >= 'a' && c <= 'z') || c == '_';
}

static bool is_ident_tail(char c)
{
    return is_lower(c) || is_digit(c);
}

static bool is_class_tail(char c)
{
    return is_ident_tail(c) || (c >= 'A' && c <= 'Z');
}

/* Mots réservés : recherche exacte (longueur, octets), aucun strlen. */
static const struct {
    const char *name;
    size_t len;
    SpTokenKind kind;
} k_keywords[] = {
#define KW(lit, k) { lit, sizeof(lit) - 1, k }
    KW("class", SP_TOK_KW_CLASS),
    KW("def", SP_TOK_KW_DEF),
    KW("end", SP_TOK_KW_END),
    KW("if", SP_TOK_KW_IF),
    KW("elsif", SP_TOK_KW_ELSIF),
    KW("else", SP_TOK_KW_ELSE),
    KW("while", SP_TOK_KW_WHILE),
    KW("return", SP_TOK_KW_RETURN),
    KW("break", SP_TOK_KW_BREAK),
    KW("next", SP_TOK_KW_NEXT),
    KW("nil", SP_TOK_KW_NIL),
    KW("true", SP_TOK_KW_TRUE),
    KW("false", SP_TOK_KW_FALSE),
    KW("self", SP_TOK_KW_SELF),
    KW("require", SP_TOK_KW_REQUIRE),
    KW("ensure", SP_TOK_KW_ENSURE),
    KW("invariant", SP_TOK_KW_INVARIANT),
    KW("old", SP_TOK_KW_OLD),
    KW("result", SP_TOK_KW_RESULT),
    KW("and", SP_TOK_KW_AND),
    KW("or", SP_TOK_KW_OR),
    KW("not", SP_TOK_KW_NOT),
#undef KW
};

static SpTokenKind keyword_lookup(const char *bytes, size_t len)
{
    size_t i;

    for (i = 0; i < sizeof(k_keywords) / sizeof(k_keywords[0]); i++) {
        if (k_keywords[i].len == len &&
            memcmp(k_keywords[i].name, bytes, len) == 0) {
            return k_keywords[i].kind;
        }
    }
    return SP_TOK_IDENT;
}

/* Émet un token du kind donné : span [start, l->pos), position de
 * départ, contenu décodé optionnel. Contrôle les limites du ticket
 * (taille d'un token, nombre de tokens). */
static bool emit(SpLexer *l, SpToken *out, SpTokenKind kind, size_t start,
                 uint32_t sline, uint32_t scol, const char *text,
                 size_t text_len)
{
    size_t len = l->pos - start;

    if (len > SP_MAX_TOKEN_BYTES) {
        return fail(l, SP_ERR_LIMIT, sline, scol,
                    "token de %lu octets : au-dela de la limite (%lu)",
                    (unsigned long)len, (unsigned long)SP_MAX_TOKEN_BYTES);
    }
    if (l->token_count >= SP_MAX_TOKENS) {
        return fail(l, SP_ERR_LIMIT, sline, scol,
                    "plus de %lu tokens dans le source",
                    (unsigned long)SP_MAX_TOKENS);
    }
    l->token_count++;
    out->kind = kind;
    out->line = sline;
    out->col = scol;
    out->offset = start;
    out->len = len;
    out->text = text;
    out->text_len = text_len;
    return true;
}

/* ---------------------------------------------------------------- */
/* Espaces, commentaires, fin de source                              */
/* ---------------------------------------------------------------- */

/* Consomme espaces, tabulations et commentaires ; retourne false si
 * une erreur a été posée. */
static bool skip_trivia(SpLexer *l, bool *at_eof)
{
    for (;;) {
        char c;

        if (!peek(l, 0, &c)) {
            *at_eof = true;
            return true;
        }
        if (c == ' ' || c == '\t') {
            advance(l, 1);
            continue;
        }
        if (c == '#') {
            /* Commentaire jusqu'à la fin de ligne ; EOF le termine. */
            char d;

            while (peek(l, 0, &d) && d != '\n') {
                advance(l, 1);
            }
            continue;
        }
        *at_eof = false;
        return true;
    }
}

/* ---------------------------------------------------------------- */
/* Chaînes                                                           */
/* ---------------------------------------------------------------- */

static bool decode_escape(char e, char *out)
{
    switch (e) {
    case 'n':
        *out = '\n';
        return true;
    case 'r': /* CP-30 : CRLF des réponses HTTP */
        *out = '\r';
        return true;
    case 't':
        *out = '\t';
        return true;
    case '\\':
        *out = '\\';
        return true;
    case '"':
        *out = '"';
        return true;
    case '0':
        *out = '\0';
        return true;
    default:
        return false;
    }
}

/* Echappe une chaîne : préfixe " debut : position de l'ouverture. */
static bool lex_string(SpLexer *l, SpToken *out, size_t start,
                       uint32_t sline, uint32_t scol)
{
    size_t p;
    size_t decoded_len = 0;
    char *decoded;

    advance(l, 1); /* quote ouvrant */

    /* Passe 1 : validation et compte des octets décodés. */
    p = l->pos;
    for (;;) {
        char c;

        if (p >= l->len) {
            return fail(l, SP_ERR_SYNTAX, sline, scol,
                        "chaine non terminee (\" manquant)");
        }
        c = l->src[p];
        if (c == '"') {
            break;
        }
        if (c == '\n' || c == '\r') {
            return fail(l, SP_ERR_SYNTAX, sline, scol,
                        "chaine non terminee (fin de ligne atteinte)");
        }
        if (c == '\0') {
            return fail(l, SP_ERR_SYNTAX, line_of(l, p), col_of(l, p),
                        "NUL brut dans une chaine");
        }
        if (c == '\\') {
            char e;
            char dec;
            size_t span;

            /* Nombre de caractères restants après la barre : sans
             * addition, p < len est garanti ici (c vient de src[p]). */
            if (l->len - p <= 1) {
                return fail(l, SP_ERR_SYNTAX, sline, scol,
                            "chaine non terminee (\\ final)");
            }
            e = l->src[p + 1];
            if (!decode_escape(e, &dec)) {
                return fail(l, SP_ERR_SYNTAX, line_of(l, p), col_of(l, p),
                            "echappement inconnu '\\%c' (seuls \\n \\r \\t \\\\ \\\" \\0 sont definis)",
                            (unsigned char)(e >= 0x20 && e < 0x7f ? e : '?'));
            }
            decoded_len++;
            if (sp_checked_add_size(p, 2, &span) != SP_ARITH_OK ||
                span > l->len) {
                return fail(l, SP_ERR_SYNTAX, sline, scol,
                            "chaine non terminee (\\ final)");
            }
            p = span;
            continue;
        }
        decoded_len++;
        p++;
    }

    /* Limite avant allocation : le span source du token est p+1-start. */
    {
        size_t span;

        if (sp_checked_add_size(p, 1, &span) != SP_ARITH_OK) {
            return fail(l, SP_ERR_LIMIT, sline, scol,
                        "chaine trop longue pour etre lexee");
        }
        span -= start;
        if (span > SP_MAX_TOKEN_BYTES) {
            return fail(l, SP_ERR_LIMIT, sline, scol,
                        "chaine de %lu octets : au-dela de la limite (%lu)",
                        (unsigned long)span,
                        (unsigned long)SP_MAX_TOKEN_BYTES);
        }
    }

    decoded = sp_arena_alloc_array(l->arena, decoded_len, sizeof(char));
    if (decoded == NULL) {
        return fail(l, SP_ERR_OUT_OF_MEMORY, sline, scol,
                    "arene saturee pendant le lexing d'une chaine");
    }

    /* Passe 2 : copie décodée. */
    {
        size_t w = 0;

        p = l->pos;
        while (w < decoded_len) {
            char c = l->src[p];

            if (c == '\\') {
                char dec;

                /* Garantie par la passe 1 : échappement valide, sinon
                 * on aurait déjà échoué. Vérifié quand même : une
                 * table AST/source incohérente ne doit jamais produire
                 * d'octet non décodé (pas de valeur par défaut). */
                if (!decode_escape(l->src[p + 1], &dec)) {
                    return fail(l, SP_ERR_INTERNAL, line_of(l, p),
                                col_of(l, p),
                                "echappement invalide a la seconde passe");
                }
                decoded[w++] = dec;
                p += 2;
            } else {
                decoded[w++] = c;
                p++;
            }
        }
    }

    advance(l, p - l->pos);
    advance(l, 1); /* quote fermant */
    return emit(l, out, SP_TOK_STRING, start, sline, scol, decoded,
                decoded_len);
}

/* ---------------------------------------------------------------- */
/* Entiers                                                           */
/* ---------------------------------------------------------------- */

/* Magnitude décimale sans perte jusqu'à 2^63 : le lexer ne valide PAS
 * contre int64_t (parser : docs/grammar.md §5). Il garantit la forme
 * [1-9][0-9_]* ou 0, et remet les chiffres sans `_` dans l'arène. */
static bool lex_float_tail(SpLexer *l, SpToken *out, size_t start,
                           uint32_t sline, uint32_t scol,
                           const char *text, size_t len);

static bool lex_integer(SpLexer *l, SpToken *out, size_t start,
                        uint32_t sline, uint32_t scol)
{
    char first = l->src[l->pos];
    size_t p;
    size_t digits = 0;
    char *magnitude;

    if (first == '0') {
        char n;
        char *zero;

        /* `0` seul est légal ; `09`, `0_1`, `0x`... sont refusés. */
        if (peek(l, 1, &n) &&
            (is_digit(n) || is_lower(n) || (n >= 'A' && n <= 'Z'))) {
            return fail(l, SP_ERR_SYNTAX, sline, scol,
                        "litteral entier invalide apres '0' (zero de tete interdit)");
        }
        /* CP-48 : `0.5` est un décimal valide. */
        if (peek(l, 1, &n) && n == '.' && peek(l, 2, &n) && is_digit(n)) {
            advance(l, 2); /* '0' '.' */
            {
                size_t frac_start = l->pos;
                size_t frac_digits = 0;
                char *text;

                while (peek(l, 0, &n) && (is_digit(n) || n == '_')) {
                    advance(l, 1);
                }
                for (p = frac_start; p < l->pos; p++) {
                    if (is_digit(l->src[p])) {
                        frac_digits++;
                    }
                }
                if (frac_digits == 0 ||
                    2 + frac_digits > SP_MAX_TOKEN_BYTES) {
                    return fail(l, SP_ERR_LIMIT, sline, scol,
                                "litteral decimal trop long");
                }
                text = sp_arena_alloc_array(l->arena, 2 + frac_digits,
                                            sizeof(char));
                if (text == NULL) {
                    return fail(l, SP_ERR_OUT_OF_MEMORY, sline, scol,
                                "arene saturee pendant le lexing d'un decimal");
                }
                text[0] = '0';
                text[1] = '.';
                {
                    size_t w = 2;

                    for (p = frac_start; p < l->pos; p++) {
                        if (is_digit(l->src[p])) {
                            text[w++] = l->src[p];
                        }
                    }
                }
                if (lex_float_tail(l, out, start, sline, scol, text,
                                   2 + frac_digits)) {
                    return true;
                }
                return emit(l, out, SP_TOK_DECIMAL, start, sline, scol,
                            text, 2 + frac_digits);
            }
        }
        advance(l, 1);
        zero = sp_arena_alloc_array(l->arena, 1, sizeof(char));
        if (zero == NULL) {
            return fail(l, SP_ERR_OUT_OF_MEMORY, sline, scol,
                        "arene saturee pendant le lexing d'un entier");
        }
        zero[0] = '0';
        return emit(l, out, SP_TOK_INTEGER, start, sline, scol, zero, 1);
    }

    /* Consomme [0-9_]* puis compte les chiffres réels. */
    {
        char c;

        while (peek(l, 0, &c) && (is_digit(c) || c == '_')) {
            advance(l, 1);
        }
    }
    for (p = start; p < l->pos; p++) {
        if (is_digit(l->src[p])) {
            digits++;
        }
    }
    if (digits == 0 || digits > SP_MAX_TOKEN_BYTES) {
        return fail(l, SP_ERR_LIMIT, sline, scol,
                    "litteral entier trop long");
    }
    magnitude = sp_arena_alloc_array(l->arena, digits, sizeof(char));
    if (magnitude == NULL) {
        return fail(l, SP_ERR_OUT_OF_MEMORY, sline, scol,
                    "arene saturee pendant le lexing d'un entier");
    }
    {
        size_t w = 0;

        for (p = start; p < l->pos; p++) {
            if (is_digit(l->src[p])) {
                magnitude[w++] = l->src[p];
            }
        }
    }
    /* CP-48 : `123.45` -> SP_TOK_DECIMAL (décimal fixe COBOL). Le point
     * n'est suivi d'un chiffre que pour un littéral décimal ; `1.foo`
     * reste entier + appel de méthode. */
    {
        char dot, after;

        if (peek(l, 0, &dot) && dot == '.' && peek(l, 1, &after) &&
            is_digit(after)) {
            size_t frac_start;
            size_t frac_digits = 0;
            char *text;
            size_t w = 0;

            advance(l, 1); /* '.' */
            frac_start = l->pos;
            while (peek(l, 0, &after) && (is_digit(after) || after == '_')) {
                advance(l, 1);
            }
            for (p = frac_start; p < l->pos; p++) {
                if (is_digit(l->src[p])) {
                    frac_digits++;
                }
            }
            if (frac_digits == 0 ||
                digits + 1 + frac_digits > SP_MAX_TOKEN_BYTES) {
                return fail(l, SP_ERR_LIMIT, sline, scol,
                            "litteral decimal trop long");
            }
            text = sp_arena_alloc_array(l->arena, digits + 1 + frac_digits,
                                        sizeof(char));
            if (text == NULL) {
                return fail(l, SP_ERR_OUT_OF_MEMORY, sline, scol,
                            "arene saturee pendant le lexing d'un decimal");
            }
            for (p = start; p < l->pos; p++) {
                char ch = l->src[p];

                if (is_digit(ch) || ch == '.') {
                    text[w++] = ch;
                }
            }
            if (lex_float_tail(l, out, start, sline, scol, text, w)) {
                return true;
            }
            return emit(l, out, SP_TOK_DECIMAL, start, sline, scol, text,
                        w);
        }
    }
    if (lex_float_tail(l, out, start, sline, scol, magnitude, digits)) {
        return true;
    }
    return emit(l, out, SP_TOK_INTEGER, start, sline, scol, magnitude,
                digits);
}

/* CP-60 : suffixe float. Après un littéral numérique (texte déjà
 * construit), un `f`/`F` (non suivi d'un caractère d'identifiant) ou un
 * exposant `e[+-]?chiffres` produit un SP_TOK_FLOAT (binary64). Retourne
 * true si un suffixe float a été consommé (token émis). */
static bool lex_float_tail(SpLexer *l, SpToken *out, size_t start,
                           uint32_t sline, uint32_t scol,
                           const char *text, size_t len)
{
    char c, c1, c2;

    if (peek(l, 0, &c) && (c == 'e' || c == 'E')) {
        size_t p = 1;
        size_t exp_start;
        size_t exp_len = 0;
        size_t total;
        char *ftext;
        size_t w;

        if (peek(l, p, &c1) && (c1 == '+' || c1 == '-')) {
            p++;
        }
        if (peek(l, p, &c2) && is_digit(c2)) {
            exp_start = l->pos;
            while (peek(l, p, &c2) && (is_digit(c2) || c2 == '_')) {
                p++;
            }
            /* longueur utile : 'e' + signe + chiffres (sans '_') */
            {
                size_t q;

                for (q = exp_start; q < exp_start + p; q++) {
                    if (l->src[q] != '_') {
                        exp_len++;
                    }
                }
            }
            total = len + exp_len;
            if (total > SP_MAX_TOKEN_BYTES) {
                return fail(l, SP_ERR_LIMIT, sline, scol,
                            "litteral float trop long");
            }
            ftext = sp_arena_alloc_array(l->arena, total, sizeof(char));
            if (ftext == NULL) {
                return fail(l, SP_ERR_OUT_OF_MEMORY, sline, scol,
                            "arene saturee pendant le lexing d'un float");
            }
            memcpy(ftext, text, len);
            w = len;
            {
                size_t q;

                for (q = exp_start; q < exp_start + p; q++) {
                    if (l->src[q] != '_') {
                        ftext[w++] = l->src[q];
                    }
                }
            }
            advance(l, p);
            return emit(l, out, SP_TOK_FLOAT, start, sline, scol, ftext,
                        total);
        }
        /* 'e' non suivi de chiffres : pas un exposant, retombe */
    }
    if (peek(l, 0, &c) && (c == 'f' || c == 'F')) {
        bool ident_next = peek(l, 1, &c1) &&
                          (is_digit(c1) || is_lower(c1) ||
                           (c1 >= 'A' && c1 <= 'Z') || c1 == '_');

        if (!ident_next) {
            advance(l, 1);
            return emit(l, out, SP_TOK_FLOAT, start, sline, scol, text, len);
        }
    }
    return false;
}

/* ---------------------------------------------------------------- */
/* Noms                                                              */
/* ---------------------------------------------------------------- */

static bool lex_ident_or_keyword(SpLexer *l, SpToken *out, size_t start,
                                 uint32_t sline, uint32_t scol)
{
    char c;
    SpTokenKind kind;

    while (peek(l, 0, &c) && is_ident_tail(c)) {
        advance(l, 1);
    }
    kind = keyword_lookup(l->src + start, l->pos - start);
    return emit(l, out, kind, start, sline, scol, NULL, 0);
}

static bool lex_class_name(SpLexer *l, SpToken *out, size_t start,
                           uint32_t sline, uint32_t scol)
{
    char c;

    while (peek(l, 0, &c) && is_class_tail(c)) {
        advance(l, 1);
    }
    return emit(l, out, SP_TOK_CLASS_NAME, start, sline, scol, NULL, 0);
}

static bool lex_ivar(SpLexer *l, SpToken *out, size_t start,
                     uint32_t sline, uint32_t scol)
{
    char c;

    advance(l, 1); /* '@' */
    if (!peek(l, 0, &c) || !is_lower(c)) {
        return fail(l, SP_ERR_SYNTAX, sline, scol,
                    "ivar mal forme : @ suivi de [a-z_][a-z0-9_]* attendu");
    }
    while (peek(l, 0, &c) && is_ident_tail(c)) {
        advance(l, 1);
    }
    return emit(l, out, SP_TOK_IVAR, start, sline, scol, NULL, 0);
}

/* ---------------------------------------------------------------- */
/* Boucle principale                                                 */
/* ---------------------------------------------------------------- */

bool sp_lexer_init(SpLexer *l, const char *src, size_t len, SpArena *arena,
                   SpDiag *diag)
{
    if (l == NULL || src == NULL || arena == NULL || diag == NULL) {
        return false;
    }
    l->src = src;
    l->len = len;
    l->pos = 0;
    l->line = 1;
    l->col = 1;
    l->token_count = 0;
    l->arena = arena;
    l->diag = diag;
    return true;
}

bool sp_lexer_next(SpLexer *l, SpToken *out)
{
    size_t start;
    uint32_t sline;
    uint32_t scol;
    char c;
    bool at_eof = false;

    if (l == NULL || out == NULL || l->src == NULL || l->diag == NULL ||
        l->arena == NULL || l->diag->has_error) {
        return false;
    }
    if (!skip_trivia(l, &at_eof)) {
        return false;
    }
    if (at_eof) {
        out->kind = SP_TOK_EOF;
        out->line = l->line;
        out->col = l->col;
        out->offset = l->pos;
        out->len = 0;
        out->text = NULL;
        out->text_len = 0;
        return true;
    }

    start = l->pos;
    sline = l->line;
    scol = l->col;

    if (l->token_count >= SP_MAX_TOKENS) {
        return fail(l, SP_ERR_LIMIT, sline, scol,
                    "plus de %lu tokens dans le source",
                    (unsigned long)SP_MAX_TOKENS);
    }

    c = l->src[l->pos];

    if (c == '\n') {
        advance(l, 1);
        return emit(l, out, SP_TOK_NEWLINE, start, sline, scol, NULL, 0);
    }
    if (c == '\r') {
        char n;

        if (!peek(l, 1, &n) || n != '\n') {
            return fail(l, SP_ERR_SYNTAX, sline, scol,
                        "CR isole : fin de ligne LF ou CRLF attendue");
        }
        advance(l, 2); /* CRLF = un seul NEWLINE */
        return emit(l, out, SP_TOK_NEWLINE, start, sline, scol, NULL, 0);
    }
    if (is_digit(c)) {
        return lex_integer(l, out, start, sline, scol);
    }
    if (c == '"') {
        return lex_string(l, out, start, sline, scol);
    }
    if (c == '@') {
        return lex_ivar(l, out, start, sline, scol);
    }
    if (c >= 'A' && c <= 'Z') {
        return lex_class_name(l, out, start, sline, scol);
    }
    if (is_lower(c)) {
        return lex_ident_or_keyword(l, out, start, sline, scol);
    }

    switch (c) {
    case '+':
        advance(l, peek(l, 1, &c) && c == '=' ? 2 : 1);
        return emit(l, out, (l->pos - start == 2) ? SP_TOK_PLUS_ASSIGN
                                                  : SP_TOK_PLUS,
                    start, sline, scol, NULL, 0);
    case '-':
        advance(l, peek(l, 1, &c) && c == '=' ? 2 : 1);
        return emit(l, out, (l->pos - start == 2) ? SP_TOK_MINUS_ASSIGN
                                                  : SP_TOK_MINUS,
                    start, sline, scol, NULL, 0);
    case '*':
        advance(l, 1);
        return emit(l, out, SP_TOK_STAR, start, sline, scol, NULL, 0);
    case '/':
        advance(l, 1);
        return emit(l, out, SP_TOK_SLASH, start, sline, scol, NULL, 0);
    case '%':
        advance(l, 1);
        return emit(l, out, SP_TOK_PERCENT, start, sline, scol, NULL, 0);
    case '=':
        /* CP-49 : `=>` (paire de hash) ; `==` inchangé. */
        if (peek(l, 1, &c) && c == '>') {
            advance(l, 2);
            return emit(l, out, SP_TOK_FATARROW, start, sline, scol,
                        NULL, 0);
        }
        advance(l, peek(l, 1, &c) && c == '=' ? 2 : 1);
        return emit(l, out, (l->pos - start == 2) ? SP_TOK_EQ
                                                  : SP_TOK_ASSIGN,
                    start, sline, scol, NULL, 0);
    case '!':
        advance(l, peek(l, 1, &c) && c == '=' ? 2 : 1);
        return emit(l, out, (l->pos - start == 2) ? SP_TOK_NEQ
                                                  : SP_TOK_BANG,
                    start, sline, scol, NULL, 0);
    case '<':
        advance(l, peek(l, 1, &c) && c == '=' ? 2 : 1);
        return emit(l, out, (l->pos - start == 2) ? SP_TOK_LE : SP_TOK_LT,
                    start, sline, scol, NULL, 0);
    case '>':
        advance(l, peek(l, 1, &c) && c == '=' ? 2 : 1);
        return emit(l, out, (l->pos - start == 2) ? SP_TOK_GE : SP_TOK_GT,
                    start, sline, scol, NULL, 0);
    case '&':
        if (peek(l, 1, &c) && c == '&') {
            advance(l, 2);
            return emit(l, out, SP_TOK_AND_AND, start, sline, scol, NULL, 0);
        }
        return fail(l, SP_ERR_SYNTAX, sline, scol,
                    "caractere '&' inconnu (&& attendu)");
    case '|':
        if (peek(l, 1, &c) && c == '|') {
            advance(l, 2);
            return emit(l, out, SP_TOK_OR_OR, start, sline, scol, NULL, 0);
        }
        /* CP-23 : '|' seul = délimiteur de paramètres de bloc. */
        advance(l, 1);
        return emit(l, out, SP_TOK_PIPE, start, sline, scol, NULL, 0);
    case '{':
        advance(l, 1);
        return emit(l, out, SP_TOK_LBRACE, start, sline, scol, NULL, 0);
    case '}':
        advance(l, 1);
        return emit(l, out, SP_TOK_RBRACE, start, sline, scol, NULL, 0);
    case '.':
        advance(l, 1);
        return emit(l, out, SP_TOK_DOT, start, sline, scol, NULL, 0);
    case ',':
        advance(l, 1);
        return emit(l, out, SP_TOK_COMMA, start, sline, scol, NULL, 0);
    case ':':
        advance(l, 1);
        return emit(l, out, SP_TOK_COLON, start, sline, scol, NULL, 0);
    case '(':
        advance(l, 1);
        return emit(l, out, SP_TOK_LPAREN, start, sline, scol, NULL, 0);
    case ')':
        advance(l, 1);
        return emit(l, out, SP_TOK_RPAREN, start, sline, scol, NULL, 0);
    case '[':
        advance(l, 1);
        return emit(l, out, SP_TOK_LBRACKET, start, sline, scol, NULL, 0);
    case ']':
        advance(l, 1);
        return emit(l, out, SP_TOK_RBRACKET, start, sline, scol, NULL, 0);
    default:
        break;
    }

    if (c == '\0') {
        return fail(l, SP_ERR_SYNTAX, sline, scol, "NUL brut dans le source");
    }
    if (c >= 0x20 && c < 0x7f) {
        return fail(l, SP_ERR_SYNTAX, sline, scol,
                    "caractere inconnu '%c'", (unsigned char)c);
    }
    return fail(l, SP_ERR_SYNTAX, sline, scol,
                "caractere inconnu (octet 0x%02x)", (unsigned char)c);
}

const char *sp_token_kind_name(SpTokenKind kind)
{
    switch (kind) {
    case SP_TOK_EOF:
        return "EOF";
    case SP_TOK_NEWLINE:
        return "NEWLINE";
    case SP_TOK_INTEGER:
        return "INTEGER";
    case SP_TOK_DECIMAL:
        return "DECIMAL";
    case SP_TOK_STRING:
        return "STRING";
    case SP_TOK_IVAR:
        return "IVAR";
    case SP_TOK_CLASS_NAME:
        return "CLASS_NAME";
    case SP_TOK_IDENT:
        return "IDENT";
    case SP_TOK_KW_CLASS:
        return "class";
    case SP_TOK_KW_DEF:
        return "def";
    case SP_TOK_KW_END:
        return "end";
    case SP_TOK_KW_IF:
        return "if";
    case SP_TOK_KW_ELSIF:
        return "elsif";
    case SP_TOK_KW_ELSE:
        return "else";
    case SP_TOK_KW_WHILE:
        return "while";
    case SP_TOK_KW_RETURN:
        return "return";
    case SP_TOK_KW_BREAK:
        return "break";
    case SP_TOK_KW_NEXT:
        return "next";
    case SP_TOK_KW_NIL:
        return "nil";
    case SP_TOK_KW_TRUE:
        return "true";
    case SP_TOK_KW_FALSE:
        return "false";
    case SP_TOK_KW_SELF:
        return "self";
    case SP_TOK_KW_REQUIRE:
        return "require";
    case SP_TOK_KW_ENSURE:
        return "ensure";
    case SP_TOK_KW_INVARIANT:
        return "invariant";
    case SP_TOK_KW_OLD:
        return "old";
    case SP_TOK_KW_RESULT:
        return "result";
    case SP_TOK_KW_AND:
        return "and";
    case SP_TOK_KW_OR:
        return "or";
    case SP_TOK_KW_NOT:
        return "not";
    case SP_TOK_PLUS:
        return "+";
    case SP_TOK_MINUS:
        return "-";
    case SP_TOK_STAR:
        return "*";
    case SP_TOK_SLASH:
        return "/";
    case SP_TOK_PERCENT:
        return "%";
    case SP_TOK_ASSIGN:
        return "=";
    case SP_TOK_FATARROW:
        return "=>";
    case SP_TOK_EQ:
        return "==";
    case SP_TOK_NEQ:
        return "!=";
    case SP_TOK_LT:
        return "<";
    case SP_TOK_LE:
        return "<=";
    case SP_TOK_GT:
        return ">";
    case SP_TOK_GE:
        return ">=";
    case SP_TOK_PLUS_ASSIGN:
        return "+=";
    case SP_TOK_MINUS_ASSIGN:
        return "-=";
    case SP_TOK_AND_AND:
        return "&&";
    case SP_TOK_OR_OR:
        return "||";
    case SP_TOK_BANG:
        return "!";
    case SP_TOK_DOT:
        return ".";
    case SP_TOK_COMMA:
        return ",";
    case SP_TOK_COLON:
        return ":";
    case SP_TOK_LPAREN:
        return "(";
    case SP_TOK_RPAREN:
        return ")";
    case SP_TOK_LBRACKET:
        return "[";
    case SP_TOK_RBRACKET:
        return "]";
    case SP_TOK_LBRACE:
        return "{";
    case SP_TOK_RBRACE:
        return "}";
    case SP_TOK_PIPE:
        return "|";
    default:
        return "?";
    }
}
