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
    uint32_t src;               /* CP-65 : renseigné pour la liste entrante */
    uint32_t dst;
    uint32_t type;              /* id interné dans g->names */
    double weight;              /* CP-60 */
    struct SpGraphEdge *next;   /* liste d'adjacence sortante de src */
    struct SpGraphEdge *next_in; /* CP-65 : liste entrante de dst */
} SpGraphEdge;

typedef struct SpGraphNode {
    uint32_t label;             /* id interné dans g->names */
    SpHash *props;              /* clés String, arène */
    SpGraphEdge *edges;         /* tête de liste sortante */
    SpGraphEdge *in_edges;      /* CP-65 : tête de liste entrante (go_back) */
    uint32_t edge_count;
    uint8_t alive;              /* CP-65 : 0 = tombstone (drop) */
} SpGraphNode;

typedef struct SpGraph {
    SpGraphNode *nodes;         /* tableau dense, arène */
    size_t node_count;
    size_t node_cap;
    SpString **names;           /* labels/types internés, arène */
    size_t name_count;
    size_t name_cap;
    uint8_t *name_kind;         /* CP-65 : bit0 = label, bit1 = type d'arête */
    uint32_t **lab_ids;         /* CP-65 : par label, ids de nœuds (croissants) */
    uint32_t *lab_len;
    uint32_t *lab_cap;
    SpArena *arena;             /* CP-66 : arène de création (checkpoint) */
    char *path;                 /* CP-66 : snapshot associé, NULL si non persistant */
    uint8_t persist;            /* CP-66 : Graph.open -> WAL actif */
    uint8_t dirty;              /* CP-66 : mutations depuis le dernier checkpoint */
    uint8_t replaying;          /* CP-66 : replay WAL en cours (pas de ré-append) */
    uint64_t generation;        /* CP-71 : dernière génération .ghist enregistrée */
    uint64_t watermark;         /* CP-71 : génération publiée (mono-writer) */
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

/* CP-65 : nœud vivant uniquement (tombstone -> NULL, comme id inconnu). */
const SpGraphNode *sp_graph_node(const SpGraph *g, uint32_t id);

/* CP-65 — vocabulaire GQ (DISCOVERY.md §35) :
 * find : ids vivants du label (croissants) ; label inconnu -> liste vide.
 * count_label : nombre de nœuds vivants du label.
 * labels / edge_types : noms internés utilisés comme label / type.
 * go / go_back : voisins par type d'arête (ids vivants, triés croissant).
 * set_prop : pose une propriété (false si nœud mort ou OOM).
 * drop : tombstone (false si déjà mort). */
bool sp_graph_find(SpArena *a, const SpGraph *g, uint32_t label,
                   SpArray **out);
size_t sp_graph_count_label(const SpGraph *g, uint32_t label);
bool sp_graph_labels(SpArena *a, const SpGraph *g, SpArray **out);
bool sp_graph_edge_types(SpArena *a, const SpGraph *g, SpArray **out);
bool sp_graph_go(SpArena *a, const SpGraph *g, uint32_t id, uint32_t type,
                 SpArray **out);
bool sp_graph_go_back(SpArena *a, const SpGraph *g, uint32_t id,
                      uint32_t type, SpArray **out);
bool sp_graph_set_prop(SpArena *a, SpGraph *g, uint32_t id, SpString *key,
                       SpValue v);
bool sp_graph_drop(SpGraph *g, uint32_t id);

/* CP-66 — persistance snapshot + WAL (DISCOVERY.md §36,
 * GRAPH_WAL_CODING_PLAN.md). Un record WAL = u32 LE len + payload
 * MasgPack `["op", args…]`. */
void sp_graph_mark_persist(SpArena *a, SpGraph *g, const char *path);
bool sp_graph_wal_append(SpGraph *g, const SpString *record);
bool sp_graph_wal_replay(SpArena *a, SpGraph *g, const char *buf,
                         size_t len);
size_t sp_graph_serialize_cap(const SpGraph *g);
bool sp_graph_checkpoint(SpGraph *g); /* snapshot + tronque le WAL si dirty */
void sp_graph_wal_truncate(SpGraph *g); /* tronque path.wal, dirty = 0 */
void sp_graph_checkpoint_all(void);   /* tous les graphes persistants dirty */
/* CP-71/ISS-059 : retire du registry les graphes dont l'arène est celle
 * passée (appelé à la destruction d'un acteur : son arène va être libérée). */
void sp_graph_unregister_arena(SpArena *a);

/* CP-71 — historique de révisions `.ghist` (DISCOVERY.md §38,
 * RUCKBICK_CODING_PLAN.md). Sidecar append-only, JAMAIS tronqué par le
 * checkpoint. Header : magic "GHST1" + u64 identity (hash FNV du path).
 * Frame : u64 LE génération + u32 LE len + payload MasgPack
 * ["commit", branch, author, deltas]. */
void sp_graph_ghist_path(const SpGraph *g, char *buf, size_t cap);
bool sp_graph_ghist_append(SpGraph *g, uint64_t gen, const SpString *payload);
/* Scanne le .ghist : met à jour g->generation / g->watermark.
 * buf = contenu du fichier (peut être NULL/0 si absent -> header à
 * écrire au premier append). false si corrompu. */
bool sp_graph_ghist_scan(SpGraph *g, const char *buf, size_t len);
/* Lit les frames de génération dans ]from, to] et pousse chaque payload
 * décodé (Array) dans out (créé). false si OOM ou .ghist illisible. */
bool sp_graph_ghist_read(SpArena *a, SpGraph *g, uint64_t from, uint64_t to,
                         SpArray **out);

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
