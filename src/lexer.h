/* lexer.h — source -> tokens localisés (CP-05).
 *
 * Le lexer ne copie jamais la source : chaque token porte un span
 * (offset, length) dans le buffer source, et la longueur qui fait foi
 * est `len` (aucun strlen, cf. ticket point 5). Les seuls contenus
 * décodés sont :
 *   - STRING : les octets après traitement des échappements ;
 *   - INTEGER : la magnitude décimale sans les `_`.
 * Ils sont alloués dans l'arène, et le token y accède par
 * (text_offset, text_len). La magnitude est stockée SANS PERTE
 * jusqu'à 2^63 incluse : la validation contre int64_t (cas unique
 * `-9223372036854775808` -> INT64_MIN) appartient au parser, pas au
 * lexer (ticket point 7, docs/grammar.md §5).
 *
 * Erreurs (première gagne, via SpDiag, formes docs/grammar.md §6) :
 *   - caractère inconnu, NUL brut, chaîne non terminée, échappement
 *     inconnu, `\r` isolé, zéro de tête, ivar mal formé -> SP_ERR_SYNTAX
 *   - token > SP_MAX_TOKEN_BYTES, plus de SP_MAX_TOKENS tokens
 *                                      -> SP_ERR_LIMIT
 */
#ifndef SP_LEXER_H
#define SP_LEXER_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "arena.h"
#include "config.h"
#include "diag.h"

typedef enum {
    SP_TOK_EOF = 0,
    SP_TOK_NEWLINE,
    /* littéraux */
    SP_TOK_INTEGER,
    SP_TOK_DECIMAL,    /* CP-48 : littéral à virgule, décimal fixe COBOL */
    SP_TOK_FLOAT,      /* CP-60 : suffixe f ou exposant -> IEEE 754 binary64 */
    SP_TOK_STRING,
    /* noms */
    SP_TOK_IVAR,
    SP_TOK_CLASS_NAME,
    SP_TOK_IDENT,
    /* mots réservés (docs/grammar.md §1) */
    SP_TOK_KW_CLASS,
    SP_TOK_KW_DEF,
    SP_TOK_KW_END,
    SP_TOK_KW_IF,
    SP_TOK_KW_ELSIF,
    SP_TOK_KW_ELSE,
    SP_TOK_KW_WHILE,
    SP_TOK_KW_RETURN,
    SP_TOK_KW_BREAK,
    SP_TOK_KW_NEXT,
    SP_TOK_KW_NIL,
    SP_TOK_KW_TRUE,
    SP_TOK_KW_FALSE,
    SP_TOK_KW_SELF,
    SP_TOK_KW_REQUIRE,
    SP_TOK_KW_ENSURE,
    SP_TOK_KW_INVARIANT,
    SP_TOK_KW_OLD,
    SP_TOK_KW_RESULT,
    SP_TOK_KW_AND,
    SP_TOK_KW_OR,
    SP_TOK_KW_NOT,
    /* opérateurs et ponctuation */
    SP_TOK_PLUS,
    SP_TOK_MINUS,
    SP_TOK_STAR,
    SP_TOK_SLASH,
    SP_TOK_PERCENT,
    SP_TOK_ASSIGN,      /* =   */
    SP_TOK_FATARROW,    /* =>  CP-49 : paire de hash */
    SP_TOK_EQ,          /* ==  */
    SP_TOK_NEQ,         /* !=  */
    SP_TOK_LT,          /* <   */
    SP_TOK_LE,          /* <=  */
    SP_TOK_GT,          /* >   */
    SP_TOK_GE,          /* >=  */
    SP_TOK_PLUS_ASSIGN, /* +=  */
    SP_TOK_MINUS_ASSIGN,/* -=  */
    SP_TOK_AND_AND,     /* &&  */
    SP_TOK_OR_OR,       /* ||  */
    SP_TOK_BANG,        /* !   */
    SP_TOK_DOT,         /* .   */
    SP_TOK_COMMA,       /* ,   */
    SP_TOK_COLON,       /* :   */
    SP_TOK_LPAREN,      /* (   */
    SP_TOK_RPAREN,      /* )   */
    SP_TOK_LBRACKET,    /* [   */
    SP_TOK_RBRACKET,    /* ]   */
    /* CP-23 — blocs (DISCOVERY.md §16) : littéraux { |x| ... } et
     * blocs attachés à un appel. `|` seul ; `||` reste SP_TOK_OR_OR. */
    SP_TOK_LBRACE,      /* {   */
    SP_TOK_RBRACE,      /* }   */
    SP_TOK_PIPE,        /* |   */
    SP_TOK_KIND_COUNT
} SpTokenKind;

typedef struct SpToken {
    SpTokenKind kind;
    uint32_t line;      /* 1-based ; position du début du token */
    uint32_t col;
    size_t offset;      /* span dans le source (jamais via strlen) */
    size_t len;         /* 0 pour EOF */
    /* Contenu décodé, alloué dans l'arène du lexer (longueur qui fait
     * foi : text_len, des NUL décodés peuvent y figurer) :
     *  - STRING : octets après échappements ;
     *  - INTEGER : chiffres décimaux de la magnitude, `_` retirés ;
     *  - autres : text == NULL et text_len == 0. */
    const char *text;
    size_t text_len;
} SpToken;

typedef struct SpLexer {
    const char *src;
    size_t len;
    size_t pos;
    uint32_t line;
    uint32_t col;
    size_t token_count;
    SpArena *arena;     /* contient les octets décodés des tokens */
    SpDiag *diag;       /* première erreur gagne ; doit être à zéro */
} SpLexer;

/* Prépare le lexer. src doit vivre au moins jusqu'au dernier
 * sp_lexer_next (sp_vm->source convient). diag doit être un SpDiag
 * remis à zéro. Retourne false si un argument est NULL. */
bool sp_lexer_init(SpLexer *l, const char *src, size_t len, SpArena *arena,
                   SpDiag *diag);

/* Extrait le token suivant dans out. Retourne true tant qu'un token
 * (y compris SP_TOK_EOF, terminal) a été produit ; false si une erreur
 * a été enregistrée dans diag — dans ce cas *out est inchangé et il ne
 * faut plus appeler. Un flux valide se termine toujours par
 * SP_TOK_EOF. */
bool sp_lexer_next(SpLexer *l, SpToken *out);

/* Nom symbolique stable d'un kind (jamais NULL ; pratique pour les
 * dumps et les tests). */
const char *sp_token_kind_name(SpTokenKind kind);

#endif /* SP_LEXER_H */
