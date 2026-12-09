/* ast.h — table de noeuds AST à identifiants (CP-06).
 *
 * Règles (CODING_PLAN.md §1.5) :
 *  - aucun pointeur nu de noeud exposé : l'AST est une table de noeuds
 *    adressés par SpNodeId (uint32) ; les liens parent/enfant/frère sont
 *    des identifiants contrôlés ;
 *  - toute allocation passe par l'arène (monotone, bornée) ;
 *  - le nombre de noeuds est plafonné par SP_MAX_NODES -> SP_ERR_LIMIT ;
 *  - chaque noeud porte un span source (offset, len) et sa position
 *    ligne/colonne 1-based pour les diagnostics.
 *
 * Frères : les enfants d'un noeud forment une liste chaînée
 * (first_child / next_sibling / last_child) — aucun contiguïté
 * supposée, l'ordre source est conservé.
 *
 * Textes : node.text pointe soit dans le buffer source (noms, sans
 * copie — la longueur qui fait foi est text_len), soit dans l'arène
 * (contenu décodé d'un STRING par le lexer). Aucun strlen.
 *
 * Flags :
 *  - SP_NODEFLAG_PEND   : littéral de magnitude 2^63 en attente du
 *    moins unaire (docs/grammar.md §5). Tout ancrage dans un noeud
 *    parent sans pliage -> SP_ERR_INTEGER_OVERFLOW ;
 *  - SP_NODEFLAG_FOLDED : constante INT64_MIN issue du pliage unique
 *    `- 2^63` ; un moins unaire direct dessus est refusé.
 */
#ifndef SP_AST_H
#define SP_AST_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#include "arena.h"
#include "config.h"

typedef enum {
    SP_NODE_PROGRAM = 0,
    /* structure */
    SP_NODE_CLASS_DEF,      /* texte : nom de classe ; enfant CLASS_REF
                             * optionnel en tête = parent (`< Parent`) */
    SP_NODE_METHOD_DEF,     /* texte : nom ; enfants : PARAM, contrats,
                             * corps */
    SP_NODE_PARAM,          /* texte : nom du paramètre */
    SP_NODE_CONTRACT,       /* op = token require/ensure/invariant ;
                             * texte : label (peut être NULL) ;
                             * enfant : expression */
    SP_NODE_BLOCK,          /* séquence d'instructions */
    /* instructions */
    SP_NODE_IF,             /* enfants : [cond, alors, sinon|elsif] ;
                             * sinon = BLOCK ou IF imbriqué (elsif) */
    SP_NODE_WHILE,          /* enfants : [cond, corps] */
    SP_NODE_RETURN,         /* enfant optionnel : valeur */
    SP_NODE_BREAK,
    SP_NODE_NEXT,
    SP_NODE_EXPR_STMT,      /* enfant : expression dont la valeur est
                             * ignorée */
    /* littéraux et références */
    SP_NODE_INT_LIT,        /* ival ; flags PEND/FOLDED (§5) */
    SP_NODE_DEC_LIT,        /* CP-48 : ival = mantissa à l'échelle
                             * SP_DEC_SCALE (décimal fixe COBOL) */
    SP_NODE_FLOAT_LIT,      /* CP-60 : fval = IEEE 754 binary64 */
    SP_NODE_STR_LIT,        /* texte : octets décodés (arène) */
    SP_NODE_NIL_LIT,
    SP_NODE_TRUE_LIT,
    SP_NODE_FALSE_LIT,
    SP_NODE_SELF,
    SP_NODE_RESULT,         /* `result`, uniquement en contrat (CP-07) */
    SP_NODE_OLD,            /* `old(expr)`, uniquement en contrat */
    SP_NODE_IVAR_REF,       /* texte : nom avec `@` */
    SP_NODE_CLASS_REF,      /* texte : nom de classe */
    SP_NODE_NAME,           /* identifiant nu : locale ou appel zéro
                             * argument (résolu en CP-07, ISS-002) */
    /* appels et accès */
    SP_NODE_CALL,           /* name(args) ; texte : nom ; enfants : args */
    SP_NODE_METHOD_CALL,    /* recv.name(args) ; texte : nom ;
                             * enfants : recv puis args */
    SP_NODE_INDEX,          /* enfants : [recepteur, index] */
    SP_NODE_ARRAY_LIT,      /* enfants : éléments */
    SP_NODE_HASH_LIT,       /* CP-49 : enfants = paires clé,valeur dans
                             * l'ordre source */
    /* opérateurs */
    SP_NODE_UNARY,          /* op = SP_TOK_MINUS ou SP_TOK_BANG */
    SP_NODE_BINARY,         /* op = token d'opérateur binaire */
    SP_NODE_ASSIGN,         /* op = SP_TOK_ASSIGN */
    SP_NODE_OP_ASSIGN,      /* op = SP_TOK_PLUS_ASSIGN / MINUS_ASSIGN */
    /* CP-23 — blocs (DISCOVERY.md §16) : littéral de bloc, expression
     * primaire produisant une valeur bloc. Enfants : PARAM* (ordre
     * source) puis un unique BLOCK (corps). Le resolver y écrit
     * op = nombre de paramètres, ival = nombre de locales du corps. */
    SP_NODE_BLOCK_LIT,
    SP_NODE_KIND_COUNT
} SpNodeKind;

typedef uint32_t SpNodeId;
#define SP_NODE_INVALID ((SpNodeId)0xFFFFFFFFu)

typedef enum {
    SP_NODEFLAG_NONE = 0,
    SP_NODEFLAG_PEND = 1 << 0,   /* magnitude 2^63, attend `-` unaire */
    SP_NODEFLAG_FOLDED = 1 << 1, /* plié en INT64_MIN (cas unique §5) */
    SP_NODEFLAG_PAREN = 1 << 2   /* a traversé des parenthèses : jamais
                                  * cible d'affectation (grammar.md §3) */
} SpNodeFlags;

typedef struct SpAstNode {
    SpNodeKind kind;
    uint8_t flags;
    uint32_t line;      /* 1-based, début du noeud */
    uint32_t col;
    uint32_t offset;    /* span source ; le source est plafonné à
                         * 16 MiB donc uint32 suffit */
    uint32_t len;       /* 0 possible (noeud synthétique) */
    uint32_t op;        /* SpTokenKind de l'opérateur ou de la clause */
    int64_t ival;       /* INT_LIT */
    double fval;        /* FLOAT_LIT (CP-60) */
    const char *text;   /* octets du nom ou de la chaîne ; jamais
                         * terminé par garantie : text_len fait foi */
    uint32_t text_len;
    SpNodeId first_child;
    SpNodeId last_child;
    SpNodeId next_sibling;
    /* CP-23 : bloc attaché à un appel (`recv.m(args) { |x| ... }`) —
     * noeud SP_NODE_BLOCK_LIT, ou SP_NODE_INVALID si aucun. Jamais un
     * enfant de la liste (les enfants de CALL/METHOD_CALL restent le
     * récepteur puis les arguments). */
    SpNodeId block;
} SpAstNode;

#define SP_AST_BLOCK_NODES ((size_t)256)
#define SP_AST_MAX_BLOCKS ((size_t)256) /* 256 * 256 = SP_MAX_NODES */

typedef struct SpAstBlock {
    struct SpAstBlock *next;
    SpAstNode nodes[SP_AST_BLOCK_NODES];
} SpAstBlock;

typedef struct SpAst {
    SpArena *arena;
    SpAstBlock *blocks[SP_AST_MAX_BLOCKS]; /* NULL au-delà du dernier */
    size_t node_count;
} SpAst;

/* La table couvre exactement SP_MAX_NODES, et le span uint32 couvre le
 * source maximal : deux invariants de compilation. */
_Static_assert(SP_AST_BLOCK_NODES * SP_AST_MAX_BLOCKS == SP_MAX_NODES,
               "SP_AST_MAX_BLOCKS * SP_AST_BLOCK_NODES doit valoir "
               "SP_MAX_NODES");
_Static_assert((size_t)0xFFFFFFFFu >= SP_MAX_SOURCE_BYTES,
               "offset uint32 insuffisant pour SP_MAX_SOURCE_BYTES");

/* Prépare une AST vide. false si ast == NULL. */
bool sp_ast_init(SpAst *ast, SpArena *arena);

/* Noeud par identifiant ; NULL si ast/id invalides ou hors table. */
SpAstNode *sp_ast_get(SpAst *ast, SpNodeId id);

/* Crée un noeud (mis à zéro, span de départ posé). Retourne
 * SP_NODE_INVALID si la limite SP_MAX_NODES est atteinte ou si
 * l'arène est saturée. */
SpNodeId sp_ast_new(SpAst *ast, SpNodeKind kind, uint32_t line,
                    uint32_t col, size_t offset);

/* Ajuste la longueur du span (fin du dernier token consommé). */
void sp_ast_set_len(SpAst *ast, SpNodeId id, size_t len);

/* Pose le texte (pointeur non copié : source ou arène). */
void sp_ast_set_text(SpAst *ast, SpNodeId id, const char *bytes,
                     size_t len);

/* Ajoute child en fin de la liste d'enfants de parent (ordre source
 * conservé). false si parent/child invalides. */
bool sp_ast_add_child(SpAst *ast, SpNodeId parent, SpNodeId child);

/* i-ème enfant (ordre source) ; SP_NODE_INVALID si hors borne. */
SpNodeId sp_ast_child(const SpAst *ast, const SpAstNode *n, size_t i);

size_t sp_ast_node_count(const SpAst *ast);

/* Nom symbolique stable d'un kind (jamais NULL ; dumps et tests). */
const char *sp_node_kind_name(SpNodeKind kind);

/* Dump borné : au plus max_lines lignes sur out, indentation de deux
 * espaces par niveau. La récursion est plafonnée à SP_MAX_SYNTAX_DEPTH :
 * un AST plus profond (chaîne binaire très longue) est tronqué
 * silencieusement plutôt que de risquer un débordement de pile.
 * Retourne le nombre de lignes écrites. */
size_t sp_ast_dump(const SpAst *ast, FILE *out, size_t max_lines);

#endif /* SP_AST_H */
