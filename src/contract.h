/* contract.h — exécution des contrats (CP-11, CP-12).
 *
 * Invariants de classe (`invariant`, AND racine -> enfant, frontière
 * dynamique, constructeur ; voir sp_contract_check_invariant), puis
 * préconditions (`require`), postconditions (`ensure`) et captures
 * `old(expr)`, conformément à docs/contracts.md :
 *  - héritage : groupes parent -> enfant ; `require` en OR entre
 *    groupes (premier groupe vrai gagne, les suivants ne sont pas
 *    évalués), AND interne à chaque groupe ; `ensure` en AND entre
 *    groupes et interne (premier faux arrête) ;
 *  - les paramètres sont liés PAR POSITION (slots 0..n-1 du frame) ;
 *  - vérité Ruby (seuls nil et false sont faux) ; une ERREUR pendant
 *    une clause (overflow, division par zéro, type...) propage avec
 *    son propre code et n'est jamais convertie en échec de contrat ;
 *  - pureté : l'évaluateur de contrat est séparé de l'évaluateur
 *    général (eval_contract_expr) et n'accepte que la liste blanche
 *    validée par le resolver (littéraux, self, paramètres, @ivar,
 *    result, old, opérateurs, length/size) ; il n'alloue JAMAIS
 *    (les littéraux chaîne sont servis par une table SpString stable
 *    préparée une fois par programme, sp_contract_prepare) ;
 *  - captures `old` : une par occurrence syntaxique (NodeId), valeurs
 *    stockées dans un cache par frame effectif, évaluées AVIDEMENT en
 *    ordre source après les préconditions et avant le corps ; chaque
 *    expression old est évaluée exactement une fois par appel ;
 *  - un échec de contrat est fatal : SP_ERR_PRECONDITION (corps non
 *    exécuté) ou SP_ERR_POSTCONDITION (après calcul du résultat) ;
 *    le diagnostic porte sur la clause, le message cite la méthode,
 *    le label (s'il existe) et la position de l'appel.
 *
 * L'orchestration (appel depuis call_method, avant/après le corps,
 * mode --contracts=off) vit dans eval.c ; ce module n'effectue aucun
 * contrôle mémoire affaibli : toute allocation passe par l'arène.
 */
#ifndef SP_CONTRACT_H
#define SP_CONTRACT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "arena.h"
#include "ast.h"
#include "diag.h"
#include "env.h"
#include "object.h"
#include "resolve.h"

/* Contexte d'exécution des contrats d'un appel. Rempli par eval.c
 * (call_method) ; `result` n'est significatif que pour les
 * postconditions. */
typedef struct SpContractCtx {
    SpArena *arena;
    SpDiag *diag;
    SpAst *ast;
    const SpProgram *prog;
    SpObject *self;        /* récepteur de l'appel (jamais NULL) */
    int32_t real_class;    /* index de la classe réelle du récepteur */
    uint32_t method_sym;   /* symbole interné du nom de méthode */
    const SpFrame *frame;  /* frame effectif : paramètres aux slots
                            * 0..param_count-1 */
    SpValue result;        /* valeur de retour (postconditions) */
    SpValue *old_cache;    /* captures old(), index par occurrence */
    size_t old_count;      /* 0 tant que capture_old n'a pas tourné */
    SpString *lit_strings; /* table des littéraux chaîne de contrat
                            * (sp_contract_prepare), index dans n->ival */
    size_t lit_count;
    uint32_t call_line;    /* position de l'appel (message) */
    uint32_t call_col;
} SpContractCtx;

/* Prépare UNE fois par programme les littéraux chaîne des clauses de
 * contrat : un SpString stable dans l'arène par noeud STR_LIT (octets
 * pointant sur le texte de l'AST, aucune copie). Évite toute structure
 * transitoire sur la pile (stack-use-after-return) et toute allocation
 * pendant l'évaluation d'une clause. *out = table (NULL si aucun
 * littéral), *out_count = taille. false : arène saturée/limite. */
bool sp_contract_prepare(SpArena *arena, SpDiag *diag, SpAst *ast,
                         const SpProgram *prog, SpString **out,
                         size_t *out_count);

/* Préconditions effectives : groupes parent -> enfant, OR entre
 * groupes, AND interne. true : au moins un groupe vrai (ou aucune
 * clause) ; false : diagnostic SP_ERR_PRECONDITION (ou l'erreur
 * d'évaluation survenue dans une clause). Le corps ne doit être
 * exécuté que si cette fonction retourne true. */
bool sp_contract_check_pre(SpContractCtx *cx);

/* Capture avidement chaque `old(expr)` des postconditions effectives,
 * en ordre source (parent puis enfant, clauses dans l'ordre) : compte
 * les occurrences, alloue le cache dans l'arène, évalue chaque
 * expression exactement une fois. false : erreur d'évaluation d'une
 * capture (le corps ne doit pas s'exécuter). */
bool sp_contract_capture_old(SpContractCtx *cx);

/* Postconditions effectives : AND parent -> enfant et interne, avec
 * `result` (valeur de retour) et le cache `old`. true : toutes vraies
 * (ou aucune clause) ; false : SP_ERR_POSTCONDITION ou erreur. */
bool sp_contract_check_post(SpContractCtx *cx);

/* Invariants de classe (CP-12) : composition AND racine -> enfant
 * (l'invariant du parent s'applique à l'enfant), clauses dans l'ordre
 * source au sein d'une classe. Aucune référence à `frame` n'est
 * valide dans un invariant (le resolver interdit paramètres et
 * locales) : cx->frame peut être NULL. true : tous vrais (ou aucun
 * invariant sur la chaîne) ; false : SP_ERR_INVARIANT (diagnostic
 * citant le label, la classe propriétaire et la position de l'appel)
 * ou erreur d'évaluation. */
bool sp_contract_check_invariant(SpContractCtx *cx);

#endif /* SP_CONTRACT_H */
