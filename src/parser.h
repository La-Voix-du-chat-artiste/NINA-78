/* parser.h — descente récursive + précédence (Pratt) -> AST (CP-06).
 *
 * Grammaire : docs/grammar.md §2 (gelée). Décisions :
 *  - `and`, `or`, `not` sont des mots réservés SANS production (hors
 *    EBNF gelée) -> SP_ERR_SYNTAX, comme `super` (voir issues.md) ;
 *  - les parenthèses sont transparentes : `(e)` produit le noeud de e ;
 *  - le pliage INT64_MIN (docs/grammar.md §5) : un littéral de
 *    magnitude 2^63 n'est légal que sous un moins unaire direct,
 *    parenthésage transparent accepté ; tout autre usage ->
 *    SP_ERR_INTEGER_OVERFLOW ;
 *  - les cibles d'affectation sont validées structurellement au parse
 *    (docs/grammar.md §3) : locale, @ivar, ou chaîne d'accès
 *    suffixée par [ ] / .name — SP_ERR_SYNTAX sinon ;
 *  - les contextes de old/result/return/break/next et les doublons
 *    sont du ressort du resolver (CP-07) ; le parser reste syntaxique.
 *
 * Erreurs (première gagne, via SpDiag) :
 *   - token hors grammaire, cible illégale, end manquant...
 *                                       -> SP_ERR_SYNTAX
 *   - littéral >= 2^63 hors moins unaire -> SP_ERR_INTEGER_OVERFLOW
 *   - SP_MAX_SYNTAX_DEPTH ou SP_MAX_NODES dépassés -> SP_ERR_LIMIT
 *   - arène saturée                      -> SP_ERR_OUT_OF_MEMORY
 */
#ifndef SP_PARSER_H
#define SP_PARSER_H

#include <stdbool.h>
#include <stddef.h>

#include "arena.h"
#include "ast.h"
#include "diag.h"
#include "lexer.h"

typedef struct SpParser {
    SpLexer lx;
    SpToken cur;        /* token courant (EOF terminal, non dépassé) */
    SpToken pending;    /* un token d'avance (lookahead) */
    bool has_pending;
    SpAst *ast;
    SpDiag *diag;
    size_t depth;       /* profondeur syntaxique courante */
    size_t end_off;     /* fin du dernier token consommé (spans) */
    bool saw_exec;      /* une instruction exécutable a été parsée :
                         * interdit toute `class` ultérieure */
    bool failed;
} SpParser;

/* Prépare le parser (initialise le lexer). src doit vivre jusqu'à
 * sp_parser_run ; diag doit être remis à zéro ; ast doit être
 * initialisée (sp_ast_init) sur la même arène. */
bool sp_parser_init(SpParser *p, const char *src, size_t len,
                    SpArena *arena, SpDiag *diag, SpAst *ast);

/* Parse le source entier. Retourne true et pose *program_out
 * (SP_NODE_PROGRAM) si le source est grammaticalement valide ;
 * retourne false si une erreur a été enregistrée dans diag. */
bool sp_parser_run(SpParser *p, SpNodeId *program_out);

#endif /* SP_PARSER_H */
