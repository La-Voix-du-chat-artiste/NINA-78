/* value.h — valeur taguée, vérité Ruby, égalité MVP (CP-04).
 *
 * Modèle DISCOVERY.md §7.2 : un tag, une union ; aucun accès au mauvais
 * membre (les accesseurs vérifient le tag). Une SpValue est initialisée
 * à zéro/nil et n'est jamais comparée avec memcmp.
 *
 * Les types pointés (SpString, SpArray, SpObject, SpClass) vivent tous
 * dans l'arène : aucun pointeur brut ne sort du projet, les valeurs ne
 * sont jamais désallouées individuellement.
 */
#ifndef SP_VALUE_H
#define SP_VALUE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct SpString SpString;
typedef struct SpArray SpArray;
typedef struct SpHash SpHash;   /* CP-49 */
typedef struct SpGraph SpGraph; /* CP-62 */
typedef struct SpProperty SpProperty; /* CP-64 */
typedef struct SpVector SpVector; /* CP-78 */
typedef struct SpBytes SpBytes;   /* fixed-length mutable byte buffer */
typedef struct SpGfxSession SpGfxSession; /* opaque native graphics session */
typedef struct SpObject SpObject;
typedef struct SpClass SpClass;
typedef struct SpArena SpArena; /* CP-18 : deep-copy inter-arènes */

/* CP-25 — valeur bloc (DISCOVERY.md §16) : littéral { |x| ... } de
 * première classe. Le noeud SP_NODE_BLOCK_LIT est adressé par son id
 * (uint32) : comme chaque VM d'acteur re-parse la même source de
 * façon déterministe, l'id est stable entre arènes — aucun pointeur
 * d'AST ne traverse jamais entre arènes. */
typedef struct SpBlock {
    uint32_t node;      /* noeud SP_NODE_BLOCK_LIT */
} SpBlock;

typedef enum {
    SP_VAL_NIL,
    SP_VAL_BOOL,
    SP_VAL_INT,
    SP_VAL_DECIMAL,    /* CP-48 : décimal fixe COBOL, mantissa int64 à
                        * l'échelle SP_DEC_SCALE (src/decimal.h) */
    SP_VAL_FLOAT,      /* CP-60 : IEEE 754 binary64 (double C) */
    SP_VAL_STRING,
    SP_VAL_ARRAY,
    SP_VAL_HASH,       /* CP-49 : table associative à clés String */
    SP_VAL_GRAPH,      /* CP-62 : graphe natif C (src/graph.h) */
    SP_VAL_PROPERTY,   /* CP-64 : store clé-valeur persisté (src/property.h) */
    SP_VAL_VECTOR,     /* CP-78 : buffer contigu de double (src/vector.h) */
    SP_VAL_OBJECT,
    SP_VAL_CLASS,
    SP_VAL_BLOCK,       /* CP-25 : littéral de bloc */
    /* Append new tags: persisted/native tag numbers of older values are
     * part of the runtime ABI and must not be renumbered. */
    SP_VAL_BYTES,      /* fixed-length arena-owned byte buffer */
    SP_VAL_GFX_SESSION /* opaque native graphics session */
} SpValueTag;

typedef struct SpValue {
    SpValueTag tag;
    union {
        bool boolean;
        int64_t integer;
        int64_t decimal;    /* CP-48 : mantissa à l'échelle SP_DEC_SCALE */
        double floating;    /* CP-60 : binary64 */
        SpString *string;
        SpArray *array;
        SpHash *hash;       /* CP-49 */
        SpGraph *graph;     /* CP-62 */
        SpProperty *property; /* CP-64 */
        SpVector *vector;   /* CP-78 */
        SpBytes *bytes;
        SpGfxSession *gfx_session;
        SpObject *object;
        SpClass *klass;
        SpBlock *block; /* CP-25 */
    } as;
} SpValue;

/* Constructeurs triviaux (aucune allocation). */
SpValue sp_value_nil(void);
SpValue sp_value_bool(bool b);
SpValue sp_value_int(int64_t i);
SpValue sp_value_decimal(int64_t mantissa); /* CP-48 */
SpValue sp_value_float(double d); /* CP-60 */

/* Constructeurs référentiels : le pointeur doit venir de l'arène. */
SpValue sp_value_string(SpString *s);
SpValue sp_value_array(SpArray *a);
SpValue sp_value_hash(SpHash *h); /* CP-49 */
SpValue sp_value_graph(SpGraph *g); /* CP-62 */
SpValue sp_value_property(SpProperty *p); /* CP-64 */
SpValue sp_value_vector(SpVector *v); /* CP-78 */
SpValue sp_value_bytes(SpBytes *b);
SpValue sp_value_gfx_session(SpGfxSession *s);
SpValue sp_value_object(SpObject *o);
SpValue sp_value_class(SpClass *k);
SpValue sp_value_block(SpBlock *b); /* CP-25 */

/* Vérité Ruby : seul nil et false sont faux ; 0, "" et [] sont vrais. */
bool sp_value_truthy(SpValue v);

/* Égalité MVP (docs/contracts.md, DISCOVERY.md) :
 *  - nil/bool/int : par valeur ;
 *  - chaînes : par octets (et longueur) ;
 *  - tableaux/objets/classes : par identité (pointeur) ;
 *  - tags différents : jamais égaux (nil != false). */
bool sp_value_equal(SpValue x, SpValue y);

/* Accesseurs vérifiés : retour false (et *out inchangé) si le tag ne
 * correspond pas — jamais d'accès au mauvais membre de l'union. */
bool sp_value_as_bool(SpValue v, bool *out);
bool sp_value_as_int(SpValue v, int64_t *out);
bool sp_value_as_decimal(SpValue v, int64_t *out); /* CP-48 */
bool sp_value_as_float(SpValue v, double *out); /* CP-60 */
bool sp_value_as_graph(SpValue v, SpGraph **out); /* CP-62 */
bool sp_value_as_property(SpValue v, SpProperty **out); /* CP-64 */
bool sp_value_as_vector(SpValue v, SpVector **out); /* CP-78 */
bool sp_value_as_bytes(SpValue v, SpBytes **out);
bool sp_value_as_gfx_session(SpValue v, SpGfxSession **out);
bool sp_value_as_string(SpValue v, SpString **out);
bool sp_value_as_array(SpValue v, SpArray **out);
bool sp_value_as_hash(SpValue v, SpHash **out); /* CP-49 */
bool sp_value_as_object(SpValue v, SpObject **out);
bool sp_value_as_class(SpValue v, SpClass **out);
bool sp_value_as_block(SpValue v, SpBlock **out); /* CP-25 */

/* CP-18 — deep-copy inter-arènes (feature Actor) : copie une valeur
 * dans l'arène `dst`, récursivement pour les chaînes et tableaux.
 * nil/bool/int copiés tels quels ; string/array copiés en profondeur ;
 * objet/classe/bloc refusés (SP_COPY_UNSUPPORTED : jamais de pointeur
 * partagé entre arènes — un bloc ne traverse pas par valeur, seul son
 * id de noeud est transmis à un acteur-bloc, CP-26). En cas d'échec,
 * *out n'est pas modifié.
 * `depth` est la profondeur courante (0 à l'appel initial). */
typedef enum {
    SP_COPY_OK,
    SP_COPY_OOM,        /* arène destination saturée */
    SP_COPY_DEPTH,      /* SP_COPY_DEPTH_MAX atteint */
    SP_COPY_UNSUPPORTED /* objet ou classe : non copiable entre arènes */
} SpCopyStatus;

SpCopyStatus sp_value_deep_copy(SpArena *dst, SpValue src, size_t depth,
                                SpValue *out);

#endif /* SP_VALUE_H */
