/* graph.h — graphe first-class natif C (CP-62, DISCOVERY.md §32).
 *
 * Nœuds/arêtes en arène uniquement (check-alloc). Un graphe est un
 * pointeur mutable : JAMAIS copiable entre arènes (SP_COPY_UNSUPPORTED,
 * comme objet/classe) — il vit dans l'arène du superviseur, les acteurs
 * y accèdent read-only via les builtins (discipline CP-51).
 *
 * MVP : liste d'adjacence chaînée par nœud (ajout O(1)) ; labels et
 * types d'arêtes internés (SpString arène). Pas de suppression.
 */
#ifndef SP_GRAPH_H
#define SP_GRAPH_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "arena.h"
#include "hash.h"
#include "value.h"

typedef struct SpGraphEdge {
    uint32_t dst;
    uint32_t type;              /* id interné dans g->names */
    double weight;              /* CP-60 */
    struct SpGraphEdge *next;   /* liste d'adjacence du nœud source */
} SpGraphEdge;

typedef struct SpGraphNode {
    uint32_t label;             /* id interné dans g->names */
    SpHash *props;              /* clés String, arène */
    SpGraphEdge *edges;         /* tête de liste */
    uint32_t edge_count;
} SpGraphNode;

typedef struct SpGraph {
    SpGraphNode *nodes;         /* tableau dense, arène */
    size_t node_count;
    size_t node_cap;
    SpString **names;           /* labels/types internés, arène */
    size_t name_count;
    size_t name_cap;
} SpGraph;

SpGraph *sp_graph_new(SpArena *a);

/* Interne une chaîne (label ou type) ; retourne son id (créée si
 * absente). -1 si arène saturée. */
int64_t sp_graph_intern(SpArena *a, SpGraph *g, SpString *s);

/* Ajoute un nœud ; retourne son id (>= 0) ou -1 si OOM. props peut être
 * NULL (hash vide créé). */
int64_t sp_graph_add_node(SpArena *a, SpGraph *g, uint32_t label,
                          SpHash *props);

/* Ajoute une arête orientée src -> dst. false si id inconnu ou OOM. */
bool sp_graph_add_edge(SpArena *a, SpGraph *g, uint32_t src, uint32_t dst,
                       uint32_t type, double weight);

const SpGraphNode *sp_graph_node(const SpGraph *g, uint32_t id);

/* BFS depuis start, profondeur max max_depth (0 = illimité) ; pousse les
 * ids visités (ordre de visite, ex-aequo par id) dans out (créé).
 * false si start inconnu ou OOM. */
bool sp_graph_bfs(SpArena *a, const SpGraph *g, uint32_t start,
                  int64_t max_depth, SpArray **out);

/* Sérialisation binaire (magic "NGB1") dans buf (cap) ; retourne la
 * longueur ou -1. Props : valeurs scalaires uniquement (nil/bool/int/
 * décimal/float/string) ; autre -> -2 (unsupported). */
int64_t sp_graph_serialize(const SpGraph *g, char *buf, size_t cap);

/* Désérialisation ; retourne le graphe (arène a) ou NULL si corrompu.
 * *err : 0 ok, 1 io/tronqué, 2 type de prop non supporté. */
SpGraph *sp_graph_deserialize(SpArena *a, const char *buf, size_t len,
                              int *err);

#endif /* SP_GRAPH_H */
