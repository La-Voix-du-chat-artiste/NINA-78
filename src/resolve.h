/* resolve.h — resolver et tables sémantiques (CP-07).
 *
 * Transforme l'AST syntaxique (CP-06) en programme vérifié, sans
 * l'exécuter. Règles posées ici (CODING_PLAN.md CP-07, docs/contracts.md) :
 *  - tous les noms (classes, méthodes, paramètres, locales, ivars) sont
 *    internés (SpIntern) ; la résolution est écrite EN PLACE dans les
 *    noeuds AST via les champs op/ival (voir SpResolveKind) : CP-08
 *    lira des références déjà résolues ;
 *  - classes : uniques, parent défini AVANT l'enfant (donc pas de
 *    cycle possible, mais la chaîne est quand même bornée), methods
 *    uniques par classe ;
 *  - locales : portée méthode entière (une affectation n'importe où
 *    dans le corps déclare la locale, ISS-002) ; deux méthodes qui
 *    utilisent le même nom obtiennent des slots indépendants ;
 *  - contexte des mots de contrat : `result` seulement en clause
 *    `ensure` d'une méthode (jamais dans `initialize`), `old(expr)`
 *    seulement en clause `ensure` (jamais `old(result)`, jamais
 *    imbriqué) ; `return` seulement dans un corps de méthode ;
 *    `break`/`next` seulement dans une boucle `while` d'un corps ;
 *  - pureté des expressions de contrat : liste blanche exacte de
 *    docs/contracts.md §2 (aucun appel utilisateur, aucune affectation,
 *    aucun tableau ; seuls `length`/`size` sans argument sont admis) ;
 *  - une clause `require`/`ensure` dont l'expression est un littéral
 *    chaîne est la forme Ruby `require "fichier"` -> SP_ERR_UNSUPPORTED
 *    (chargement de fichier non supporté, ISS-014) ;
 *  - redéfinition héritant de contrats : même arité positionnelle.
 *
 * Erreurs (première gagne, via SpDiag) :
 *   - doublons, parent inconnu ou tardif, contexte illégal, pureté,
 *     arité -> SP_ERR_RESOLVE
 *   - `require "fichier"`                     -> SP_ERR_UNSUPPORTED
 *   - nom de classe inconnu, bare name inconnu -> SP_ERR_NAME
 *   - profondeur d'AST au-delà de SP_MAX_SYNTAX_DEPTH -> SP_ERR_LIMIT
 *   - arène saturée                            -> SP_ERR_OUT_OF_MEMORY
 */
#ifndef SP_RESOLVE_H
#define SP_RESOLVE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "arena.h"
#include "ast.h"
#include "diag.h"
#include "lexer.h"
#include "object.h"

/* Marquage en place des noeuds (champ `op` des SpAstNode ; `ival` porte
 * l'index ou le symbole quand il est pertinent). Un noeud non marqué
 * (op == SP_RSLT_NONE) n'a pas besoin de résolution (littéraux,
 * opérateurs...). */
typedef enum {
    SP_RSLT_NONE = 0,
    SP_RSLT_PARAM,      /* NAME  : ival = index du paramètre */
    SP_RSLT_LOCAL,      /* NAME  : ival = slot de locale */
    SP_RSLT_CALL,       /* NAME  : appel zéro argument (nom inchangé,
                         *        dispatch dynamique) */
    SP_RSLT_IVAR,       /* IVAR_REF : ival = symbole interné */
    SP_RSLT_CLASS,      /* CLASS_REF : ival = index de classe */
    SP_RSLT_RESULT,     /* RESULT : référence au résultat */
    SP_RSLT_OLD         /* OLD   : capture old(expr) */
} SpResolveKind;

/* CP-80 : types inférés par slot (--infer, DISCOVERY §49). */
#define SP_ST_UNK   0
#define SP_ST_INT   1
#define SP_ST_DBL   2
#define SP_ST_DEC   3
#define SP_ST_STR   4
#define SP_ST_OTHER 5

typedef struct SpMethodInfo {
    uint32_t name;      /* symbole interné */
    int32_t owner;      /* index de classe propriétaire */
    SpNodeId node;      /* noeud SP_NODE_METHOD_DEF */
    const SpAst *ast;   /* CP-74 : AST d'où vient la méthode (require) */
    size_t param_count;
    size_t local_count; /* slots de locales (hors paramètres) */
    uint8_t *slot_types; /* CP-80 : param_count+local_count entrées,
                          * NULL si --infer inactif */
} SpMethodInfo;

typedef struct SpClassInfo {
    uint32_t name;      /* symbole interné */
    int32_t super;      /* index du parent, -1 si racine */
    SpNodeId node;      /* noeud SP_NODE_CLASS_DEF */
    const SpAst *ast;   /* CP-74 : AST d'où vient la classe (require) */
    size_t method_first;    /* tranche dans methods[] */
    size_t method_count;
    size_t invariant_first; /* tranche dans invariants[] (SpNodeId) */
    size_t invariant_count;
} SpClassInfo;

/* CP-74 : un fichier chargé par require. */
typedef struct SpRequiredFile {
    SpString *path;   /* chemin tel que passé à require */
    SpAst *ast;        /* AST du fichier (arène) */
    SpNodeId prog;     /* noeud SP_NODE_PROGRAM de ce fichier */
} SpRequiredFile;

typedef struct SpProgram {
    SpIntern names;         /* table des symboles */
    /* CP-51 (DISCOVERY.md §25) : arène du pool de chaînes littérales,
     * partagée read-only par toutes les VMs (superviseur + acteurs) —
     * pointe vers l'arène du superviseur. Jamais muté : String#+ copie
     * toujours dans une chaîne neuve. */
    SpArena *lit_arena;
    bool lit_arena_ready;
    SpClassInfo *classes;   /* arène ; ordre source */
    size_t class_count;
    size_t class_cap;       /* CP-74 : capacité (croissance append) */
    SpMethodInfo *methods;  /* arène ; ordre source */
    size_t method_count;
    SpNodeId *invariants;   /* arène ; noeuds de classe */
    size_t invariant_count;
    size_t invariant_cap;   /* CP-74 */
    size_t top_local_count; /* slots de locales du programme (CP-08 :
                             * frame racine, initialisées à nil) */
    SpNodeId program_node;
    /* CP-74 : registry require-once (fichiers chargés, arène) */
    SpRequiredFile *required;
    size_t required_count;
    size_t required_cap;
    size_t klasses_built; /* classes runtime déjà construites (CP-74) */
} SpProgram;

/* Résout tout le programme (classes puis corps puis code de niveau
 * programme). program est le noeud SP_NODE_PROGRAM produit par le
 * parser. true : *out rempli (les noeuds AST sont marqués en place) ;
 * false : diagnostic enregistré dans diag, *out inchangé. */
bool sp_resolve(SpArena *arena, SpDiag *diag, SpAst *ast,
                SpNodeId program, SpProgram *out);

/* CP-80 : active l'inférence de types par slot (--infer) pour les
 * prochains appels à sp_resolve/sp_resolve_into. */
void sp_resolve_set_infer(bool infer);

/* CP-74 (require) : résout un programme SUPPLÉMENTAIRE dans un SpProgram
 * existant (table d'internage partagée, classes/méthodes ajoutées en
 * fin de table). program_node de prog est restauré après l'appel. */
bool sp_resolve_into(SpArena *arena, SpDiag *diag, SpAst *ast,
                     SpNodeId program, SpProgram *prog);

/* Index de classe par symbole interné ; -1 si inconnu. */
int32_t sp_resolve_class_by_name(const SpProgram *p, uint32_t name);

/* Recherche de méthode dans klass et ses ancêtres (dispatch dynamique
 * préparé : la cible exacte reste du ressort du runtime). Pose
 * *def_class avec la classe qui définit la trouvée ; -1 si absente. */
int32_t sp_resolve_find_method(const SpProgram *p, int32_t klass,
                               uint32_t name, int32_t *def_class);

#endif /* SP_RESOLVE_H */
