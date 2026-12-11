/* graph.c — graphe first-class natif C (CP-62, DISCOVERY.md §32,
 * GRAPH_CODING_PLAN.md). 100 % arène (check-alloc). */
#include "graph.h"

#include <stdio.h>
#include <string.h>

#include "decimal.h"
#include "masgpack.h"
#include "object.h" /* sp_string_equal, sp_array_new, sp_array_push */

#define SP_GRAPH_MAGIC "NGB1"
#define SP_GRAPH_VERSION 2u /* CP-65 : octet alive par nœud */

SpGraph *sp_graph_new(SpArena *a)
{
    SpGraph *g = sp_arena_alloc(a, sizeof(SpGraph));

    if (g == NULL) {
        return NULL;
    }
    memset(g, 0, sizeof(*g));
    g->arena = a; /* CP-66 */
    return g;
}

int64_t sp_graph_intern(SpArena *a, SpGraph *g, SpString *s)
{
    size_t i;

    for (i = 0; i < g->name_count; i++) {
        if (sp_string_equal(g->names[i], s)) {
            return (int64_t)i;
        }
    }
    if (g->name_count == g->name_cap) {
        size_t ncap = g->name_cap == 0 ? 8 : g->name_cap * 2;
        SpString **nn =
            sp_arena_alloc_array(a, ncap, sizeof(SpString *));
        uint8_t *nk = sp_arena_alloc_array(a, ncap, sizeof(uint8_t));
        uint32_t **li = sp_arena_alloc_array(a, ncap, sizeof(uint32_t *));
        uint32_t *ll = sp_arena_alloc_array(a, ncap, sizeof(uint32_t));
        uint32_t *lc = sp_arena_alloc_array(a, ncap, sizeof(uint32_t));

        if (nn == NULL || nk == NULL || li == NULL || ll == NULL ||
            lc == NULL) {
            return -1;
        }
        if (g->names != NULL) {
            memcpy(nn, g->names, g->name_count * sizeof(SpString *));
            memcpy(nk, g->name_kind, g->name_count * sizeof(uint8_t));
            memcpy(li, g->lab_ids, g->name_count * sizeof(uint32_t *));
            memcpy(ll, g->lab_len, g->name_count * sizeof(uint32_t));
            memcpy(lc, g->lab_cap, g->name_count * sizeof(uint32_t));
        }
        g->names = nn;
        g->name_kind = nk;
        g->lab_ids = li;
        g->lab_len = ll;
        g->lab_cap = lc;
        g->name_cap = ncap;
    }
    g->names[g->name_count] = s;
    g->name_kind[g->name_count] = 0;
    g->lab_ids[g->name_count] = NULL;
    g->lab_len[g->name_count] = 0;
    g->lab_cap[g->name_count] = 0;
    return (int64_t)g->name_count++;
}

int64_t sp_graph_add_node(SpArena *a, SpGraph *g, uint32_t label,
                          SpHash *props)
{
    if (g->node_count == g->node_cap) {
        size_t ncap = g->node_cap == 0 ? 16 : g->node_cap * 2;
        SpGraphNode *nn =
            sp_arena_alloc_array(a, ncap, sizeof(SpGraphNode));

        if (nn == NULL) {
            return -1;
        }
        if (g->nodes != NULL) {
            memcpy(nn, g->nodes, g->node_count * sizeof(SpGraphNode));
        }
        g->nodes = nn;
        g->node_cap = ncap;
    }
    if (props == NULL) {
        props = sp_hash_new(a);
        if (props == NULL) {
            return -1;
        }
    }
    g->nodes[g->node_count].label = label;
    g->nodes[g->node_count].props = props;
    g->nodes[g->node_count].edges = NULL;
    g->nodes[g->node_count].in_edges = NULL;
    g->nodes[g->node_count].edge_count = 0;
    g->nodes[g->node_count].alive = 1;
    /* CP-65 : index label (ids croissants par construction) */
    g->name_kind[label] |= 1u;
    if (g->lab_len[label] == g->lab_cap[label]) {
        uint32_t ncap = g->lab_cap[label] == 0 ? 4 : g->lab_cap[label] * 2;
        uint32_t *ni = sp_arena_alloc_array(a, ncap, sizeof(uint32_t));

        if (ni == NULL) {
            return -1;
        }
        if (g->lab_ids[label] != NULL) {
            memcpy(ni, g->lab_ids[label],
                   g->lab_len[label] * sizeof(uint32_t));
        }
        g->lab_ids[label] = ni;
        g->lab_cap[label] = ncap;
    }
    g->lab_ids[label][g->lab_len[label]++] = (uint32_t)g->node_count;
    return (int64_t)g->node_count++;
}

bool sp_graph_add_edge(SpArena *a, SpGraph *g, uint32_t src, uint32_t dst,
                       uint32_t type, double weight)
{
    SpGraphEdge *e;

    if (src >= g->node_count || dst >= g->node_count ||
        !g->nodes[src].alive || !g->nodes[dst].alive) {
        return false;
    }
    e = sp_arena_alloc(a, sizeof(SpGraphEdge));
    if (e == NULL) {
        return false;
    }
    e->src = src;
    e->dst = dst;
    e->type = type;
    e->weight = weight;
    e->next = g->nodes[src].edges;
    g->nodes[src].edges = e;
    g->nodes[src].edge_count++;
    /* CP-65 : index entrant pour go_back */
    g->name_kind[type] |= 2u;
    e->next_in = g->nodes[dst].in_edges;
    g->nodes[dst].in_edges = e;
    return true;
}

const SpGraphNode *sp_graph_node(const SpGraph *g, uint32_t id)
{
    if (id >= g->node_count || !g->nodes[id].alive) {
        return NULL;
    }
    return &g->nodes[id];
}

bool sp_graph_bfs(SpArena *a, const SpGraph *g, uint32_t start,
                  int64_t max_depth, SpArray **out)
{
    SpArray *queue;
    SpArray *visited;
    bool *seen;
    int64_t *depth;
    size_t qh = 0;

    if (start >= g->node_count || !g->nodes[start].alive) {
        return false;
    }
    queue = sp_array_new(a);
    visited = sp_array_new(a);
    seen = sp_arena_alloc_array(a, g->node_count, sizeof(bool));
    depth = sp_arena_alloc_array(a, g->node_count, sizeof(int64_t));
    if (queue == NULL || visited == NULL || seen == NULL ||
        depth == NULL) {
        return false;
    }
    memset(seen, 0, g->node_count * sizeof(bool));
    if (!sp_array_push(a, queue, sp_value_int((int64_t)start))) {
        return false;
    }
    seen[start] = true;
    depth[start] = 0;
    while (qh < queue->len) {
        uint32_t cur = (uint32_t)queue->items[qh].as.integer;
        const SpGraphEdge *e;

        if (!sp_array_push(a, visited, sp_value_int((int64_t)cur))) {
            return false;
        }
        if (max_depth > 0 && depth[cur] >= max_depth) {
            qh++;
            continue; /* on visite mais on n'étend pas */
        }
        for (e = g->nodes[cur].edges; e != NULL; e = e->next) {
            if (!seen[e->dst] && g->nodes[e->dst].alive) {
                seen[e->dst] = true;
                depth[e->dst] = depth[cur] + 1;
                if (!sp_array_push(a, queue,
                                   sp_value_int((int64_t)e->dst))) {
                    return false;
                }
            }
        }
        qh++;
    }
    *out = visited;
    return true;
}

/* ---- CP-65 : vocabulaire GQ (DISCOVERY.md §35) --------------------- */

static void sort_u32(uint32_t *v, size_t n)
{
    size_t i, j;

    for (i = 1; i < n; i++) {
        uint32_t k = v[i];

        for (j = i; j > 0 && v[j - 1] > k; j--) {
            v[j] = v[j - 1];
        }
        v[j] = k;
    }
}

bool sp_graph_find(SpArena *a, const SpGraph *g, uint32_t label,
                   SpArray **out)
{
    SpArray *r = sp_array_new(a);
    uint32_t i;

    if (r == NULL) {
        return false;
    }
    if (label < g->name_count) {
        for (i = 0; i < g->lab_len[label]; i++) {
            uint32_t id = g->lab_ids[label][i];

            if (g->nodes[id].alive &&
                !sp_array_push(a, r, sp_value_int((int64_t)id))) {
                return false;
            }
        }
    }
    *out = r;
    return true;
}

size_t sp_graph_count_label(const SpGraph *g, uint32_t label)
{
    size_t n = 0;
    uint32_t i;

    if (label < g->name_count) {
        for (i = 0; i < g->lab_len[label]; i++) {
            if (g->nodes[g->lab_ids[label][i]].alive) {
                n++;
            }
        }
    }
    return n;
}

static bool collect_names(SpArena *a, const SpGraph *g, uint8_t bit,
                          SpArray **out)
{
    SpArray *r = sp_array_new(a);
    size_t i;

    if (r == NULL) {
        return false;
    }
    for (i = 0; i < g->name_count; i++) {
        if ((g->name_kind[i] & bit) &&
            !sp_array_push(a, r, sp_value_string(g->names[i]))) {
            return false;
        }
    }
    *out = r;
    return true;
}

bool sp_graph_labels(SpArena *a, const SpGraph *g, SpArray **out)
{
    return collect_names(a, g, 1u, out);
}

bool sp_graph_edge_types(SpArena *a, const SpGraph *g, SpArray **out)
{
    return collect_names(a, g, 2u, out);
}

static bool collect_side(SpArena *a, const SpGraph *g, uint32_t id,
                         uint32_t type, bool backward, SpArray **out)
{
    const SpGraphNode *nd;
    const SpGraphEdge *e;
    SpArray *r;
    uint32_t *tmp;
    size_t n = 0, i;

    nd = sp_graph_node(g, id);
    if (nd == NULL) {
        return false;
    }
    r = sp_array_new(a);
    tmp = sp_arena_alloc_array(a, g->node_count > 0 ? g->node_count : 1,
                               sizeof(uint32_t));
    if (r == NULL || tmp == NULL) {
        return false;
    }
    for (e = backward ? nd->in_edges : nd->edges; e != NULL;
         e = backward ? e->next_in : e->next) {
        uint32_t other = backward ? e->src : e->dst;

        if (e->type == type && g->nodes[other].alive) {
            tmp[n++] = other;
        }
    }
    sort_u32(tmp, n);
    for (i = 0; i < n; i++) {
        if (!sp_array_push(a, r, sp_value_int((int64_t)tmp[i]))) {
            return false;
        }
    }
    *out = r;
    return true;
}

bool sp_graph_go(SpArena *a, const SpGraph *g, uint32_t id, uint32_t type,
                 SpArray **out)
{
    return collect_side(a, g, id, type, false, out);
}

bool sp_graph_go_back(SpArena *a, const SpGraph *g, uint32_t id,
                      uint32_t type, SpArray **out)
{
    return collect_side(a, g, id, type, true, out);
}

bool sp_graph_set_prop(SpArena *a, SpGraph *g, uint32_t id, SpString *key,
                       SpValue v)
{
    if (id >= g->node_count || !g->nodes[id].alive) {
        return false;
    }
    return sp_hash_set(a, g->nodes[id].props, key, v);
}

bool sp_graph_drop(SpGraph *g, uint32_t id)
{
    if (id >= g->node_count || !g->nodes[id].alive) {
        return false;
    }
    g->nodes[id].alive = 0;
    return true;
}

/* ---- CP-66 : persistance snapshot + WAL (DISCOVERY.md §36) --------- */

#define SP_GRAPH_REG_MAX 64
static SpGraph *g_reg[SP_GRAPH_REG_MAX];
static size_t g_reg_n;

static void wal_path(const SpGraph *g, char *buf, size_t cap)
{
    size_t n = strlen(g->path);

    if (n + 5 > cap) {
        n = cap - 5;
    }
    memcpy(buf, g->path, n);
    memcpy(buf + n, ".wal", 5);
}

void sp_graph_mark_persist(SpArena *a, SpGraph *g, const char *path)
{
    size_t n = strlen(path);

    g->path = sp_arena_alloc(a, n + 1);
    if (g->path == NULL) {
        return;
    }
    memcpy(g->path, path, n + 1);
    g->persist = 1;
    g->dirty = 0;
    if (g_reg_n < SP_GRAPH_REG_MAX) {
        g_reg[g_reg_n++] = g;
    }
}

bool sp_graph_wal_append(SpGraph *g, const SpString *record)
{
    char wpath[4104];
    FILE *f;

    if (!g->persist || g->replaying || g->path == NULL) {
        return true; /* graphe non persistant : rien à faire */
    }
    wal_path(g, wpath, sizeof(wpath));
    f = fopen(wpath, "ab");
    if (f == NULL) {
        return false;
    }
    if (fwrite(record->bytes, 1, record->len, f) != record->len) {
        (void)fclose(f);
        return false;
    }
    if (fclose(f) != 0) {
        return false;
    }
    g->dirty = 1;
    return true;
}

bool sp_graph_wal_replay(SpArena *a, SpGraph *g, const char *buf,
                         size_t len)
{
    const char *p = buf;
    size_t left = len;

    g->replaying = 1;
    while (left >= 4) {
        uint32_t rlen = (uint32_t)(unsigned char)p[0] |
                        ((uint32_t)(unsigned char)p[1] << 8) |
                        ((uint32_t)(unsigned char)p[2] << 16) |
                        ((uint32_t)(unsigned char)p[3] << 24);
        SpValue rec;
        SpArray *arr;
        const char *op;

        p += 4;
        left -= 4;
        if (rlen > left) {
            g->replaying = 0;
            return false; /* WAL tronqué : on refuse plutôt que deviner */
        }
        if (sp_mp_decode(a, p, rlen, &rec) != SP_MP_OK ||
            rec.tag != SP_VAL_ARRAY ||
            !sp_value_as_array(rec, &arr) || arr->len < 1 ||
            arr->items[0].tag != SP_VAL_STRING) {
            g->replaying = 0;
            return false;
        }
        op = arr->items[0].as.string->bytes;
        if (arr->len == 3 && memcmp(op, "add_node", 8) == 0 &&
            arr->items[1].tag == SP_VAL_STRING) {
            int64_t lid = sp_graph_intern(a, g, arr->items[1].as.string);
            SpHash *props = NULL;

            if (lid < 0) {
                g->replaying = 0;
                return false;
            }
            if (arr->items[2].tag == SP_VAL_HASH) {
                props = arr->items[2].as.hash;
            }
            if (sp_graph_add_node(a, g, (uint32_t)lid, props) < 0) {
                g->replaying = 0;
                return false;
            }
        } else if (arr->len == 5 && memcmp(op, "add_edge", 8) == 0 &&
                   arr->items[1].tag == SP_VAL_INT &&
                   arr->items[2].tag == SP_VAL_INT &&
                   arr->items[3].tag == SP_VAL_STRING) {
            int64_t tid = sp_graph_intern(a, g, arr->items[3].as.string);
            double w = 1.0;

            if (tid < 0) {
                g->replaying = 0;
                return false;
            }
            if (arr->items[4].tag == SP_VAL_FLOAT) {
                w = arr->items[4].as.floating;
            } else if (arr->items[4].tag == SP_VAL_INT) {
                w = (double)arr->items[4].as.integer;
            }
            if (!sp_graph_add_edge(a, g, (uint32_t)arr->items[1].as.integer,
                                   (uint32_t)arr->items[2].as.integer,
                                   (uint32_t)tid, w)) {
                g->replaying = 0;
                return false;
            }
        } else if (arr->len == 4 && memcmp(op, "set", 3) == 0 &&
                   arr->items[1].tag == SP_VAL_INT &&
                   arr->items[2].tag == SP_VAL_STRING) {
            if (!sp_graph_set_prop(a, g, (uint32_t)arr->items[1].as.integer,
                                   arr->items[2].as.string, arr->items[3])) {
                g->replaying = 0;
                return false;
            }
        } else if (arr->len == 2 && memcmp(op, "drop", 4) == 0 &&
                   arr->items[1].tag == SP_VAL_INT) {
            (void)sp_graph_drop(g, (uint32_t)arr->items[1].as.integer);
        } else {
            g->replaying = 0;
            return false; /* op inconnu : WAL d'une autre version */
        }
        p += rlen;
        left -= rlen;
    }
    g->replaying = 0;
    g->dirty = 0;
    return true;
}

size_t sp_graph_serialize_cap(const SpGraph *g)
{
    size_t cap = 16, i;
    SpHashNode *hn;
    const SpGraphEdge *e;

    for (i = 0; i < g->name_count; i++) {
        cap += 4 + g->names[i]->len;
    }
    cap += 4;
    for (i = 0; i < g->node_count; i++) {
        cap += 9; /* label + prop_count + alive */
        for (hn = g->nodes[i].props->head; hn != NULL;
             hn = hn->order_next) {
            size_t vlen = 9;

            if (hn->value.tag == SP_VAL_STRING &&
                hn->value.as.string != NULL) {
                vlen = 5 + hn->value.as.string->len;
            }
            cap += 4 + hn->key->len + vlen;
        }
    }
    cap += 4;
    for (i = 0; i < g->node_count; i++) {
        for (e = g->nodes[i].edges; e != NULL; e = e->next) {
            cap += 20;
        }
    }
    return cap;
}

bool sp_graph_checkpoint(SpGraph *g)
{
    char wpath[4104];
    char *buf;
    size_t cap;
    int64_t n;
    FILE *f;

    if (!g->persist || !g->dirty || g->path == NULL) {
        return true;
    }
    cap = sp_graph_serialize_cap(g);
    buf = sp_arena_alloc(g->arena, cap);
    if (buf == NULL) {
        return false;
    }
    n = sp_graph_serialize(g, buf, cap);
    if (n < 0) {
        return false;
    }
    f = fopen(g->path, "wb");
    if (f == NULL) {
        return false;
    }
    if (fwrite(buf, 1, (size_t)n, f) != (size_t)n || fclose(f) != 0) {
        return false;
    }
    /* tronque le WAL : le snapshot contient tout */
    wal_path(g, wpath, sizeof(wpath));
    f = fopen(wpath, "wb");
    if (f == NULL) {
        return false;
    }
    if (fclose(f) != 0) {
        return false;
    }
    g->dirty = 0;
    return true;
}

void sp_graph_wal_truncate(SpGraph *g)
{
    char wpath[4104];
    FILE *f;

    if (!g->persist || g->path == NULL) {
        return;
    }
    wal_path(g, wpath, sizeof(wpath));
    f = fopen(wpath, "wb");
    if (f != NULL) {
        (void)fclose(f);
    }
    g->dirty = 0;
}

void sp_graph_checkpoint_all(void)
{
    size_t i;

    for (i = 0; i < g_reg_n; i++) {
        (void)sp_graph_checkpoint(g_reg[i]);
    }
}

void sp_graph_unregister_arena(SpArena *a)
{
    size_t i, w = 0;

    for (i = 0; i < g_reg_n; i++) {
        if (g_reg[i]->arena != a) {
            g_reg[w++] = g_reg[i];
        }
    }
    g_reg_n = w;
}

/* ---- CP-71 : historique de révisions `.ghist` (DISCOVERY.md §38) ---- */

#define SP_GHIST_MAGIC "GHST1"
#define SP_GHIST_HDR_LEN 13 /* 5 magic + 8 identity */

void sp_graph_ghist_path(const SpGraph *g, char *buf, size_t cap)
{
    size_t n = strlen(g->path);

    if (n + 7 > cap) {
        n = cap - 7;
    }
    memcpy(buf, g->path, n);
    memcpy(buf + n, ".ghist", 7);
}

static uint64_t ghist_identity(const char *path)
{
    /* FNV-1a 64 — mot d'identité du graphe (anti sidecar copié d'ailleurs) */
    uint64_t h = 1469598103934665603ULL;
    const unsigned char *p = (const unsigned char *)path;

    while (*p != 0) {
        h ^= *p++;
        h *= 1099511628211ULL;
    }
    return h;
}

static char *ghist_read_all(SpArena *a, const char *path, size_t *out_len)
{
    FILE *f = fopen(path, "rb");
    char *buf;
    long n;

    if (f == NULL) {
        return NULL;
    }
    if (fseek(f, 0, SEEK_END) != 0 || (n = ftell(f)) < 0 ||
        fseek(f, 0, SEEK_SET) != 0) {
        (void)fclose(f);
        return NULL;
    }
    buf = sp_arena_alloc(a, (size_t)n + 1);
    if (buf == NULL) {
        (void)fclose(f);
        return NULL;
    }
    if (n > 0 && fread(buf, 1, (size_t)n, f) != (size_t)n) {
        (void)fclose(f);
        return NULL;
    }
    (void)fclose(f);
    *out_len = (size_t)n;
    return buf;
}

bool sp_graph_ghist_append(SpGraph *g, uint64_t gen, const SpString *payload)
{
    char hpath[4104];
    FILE *f;
    unsigned char hdr[13]; /* 5 magic + 8 identity, ou 12 frame */
    int i;

    if (!g->persist || g->path == NULL) {
        return true; /* non persistant : rien sur disque */
    }
    sp_graph_ghist_path(g, hpath, sizeof(hpath));
    f = fopen(hpath, "ab");
    if (f == NULL) {
        return false;
    }
    /* header si le fichier est vide (premier commit) */
    if (ftell(f) == 0) {
        uint64_t id = ghist_identity(g->path);

        memcpy(hdr, SP_GHIST_MAGIC, 5);
        for (i = 0; i < 8; i++) {
            hdr[5 + i] = (unsigned char)((id >> (8 * i)) & 0xFFu);
        }
        if (fwrite(hdr, 1, SP_GHIST_HDR_LEN, f) != SP_GHIST_HDR_LEN) {
            (void)fclose(f);
            return false;
        }
    }
    for (i = 0; i < 8; i++) {
        hdr[i] = (unsigned char)((gen >> (8 * i)) & 0xFFu);
    }
    hdr[8] = (unsigned char)(payload->len & 0xFFu);
    hdr[9] = (unsigned char)((payload->len >> 8) & 0xFFu);
    hdr[10] = (unsigned char)((payload->len >> 16) & 0xFFu);
    hdr[11] = (unsigned char)((payload->len >> 24) & 0xFFu);
    if (fwrite(hdr, 1, 12, f) != 12 ||
        fwrite(payload->bytes, 1, payload->len, f) != payload->len) {
        (void)fclose(f);
        return false;
    }
    if (fclose(f) != 0) {
        return false;
    }
    g->generation = gen;
    g->watermark = gen;
    return true;
}

bool sp_graph_ghist_scan(SpGraph *g, const char *buf, size_t len)
{
    const char *p = buf;
    size_t left = len;
    uint64_t last = 0;

    if (len == 0) {
        g->generation = 0;
        g->watermark = 0;
        return true; /* pas encore de .ghist */
    }
    if (len < SP_GHIST_HDR_LEN || memcmp(buf, SP_GHIST_MAGIC, 5) != 0) {
        return false;
    }
    p += SP_GHIST_HDR_LEN;
    left -= SP_GHIST_HDR_LEN;
    while (left >= 12) {
        uint64_t gen = 0;
        uint32_t rlen;
        int i;

        for (i = 0; i < 8; i++) {
            gen |= (uint64_t)(unsigned char)p[i] << (8 * i);
        }
        rlen = (uint32_t)(unsigned char)p[8] |
               ((uint32_t)(unsigned char)p[9] << 8) |
               ((uint32_t)(unsigned char)p[10] << 16) |
               ((uint32_t)(unsigned char)p[11] << 24);
        p += 12;
        left -= 12;
        if (rlen > left) {
            return false; /* frame tronquée : on refuse */
        }
        if (gen <= last) {
            return false; /* génération non monotone : frame splicée */
        }
        last = gen;
        p += rlen;
        left -= rlen;
    }
    if (left != 0) {
        return false;
    }
    g->generation = last;
    g->watermark = last;
    return true;
}

bool sp_graph_ghist_read(SpArena *a, SpGraph *g, uint64_t from, uint64_t to,
                         SpArray **out)
{
    char hpath[4104];
    char *buf;
    size_t len = 0;
    const char *p;
    size_t left;
    SpArray *arr;

    *out = NULL;
    if (!g->persist || g->path == NULL) {
        return false;
    }
    sp_graph_ghist_path(g, hpath, sizeof(hpath));
    buf = ghist_read_all(a, hpath, &len);
    if (buf == NULL) {
        return false;
    }
    arr = sp_array_new(a);
    if (arr == NULL) {
        /* buffer arène */
        return false;
    }
    if (len > 0) {
        if (len < SP_GHIST_HDR_LEN ||
            memcmp(buf, SP_GHIST_MAGIC, 5) != 0) {
            /* buffer arène */
            return false;
        }
        p = buf + SP_GHIST_HDR_LEN;
        left = len - SP_GHIST_HDR_LEN;
        while (left >= 12) {
            uint64_t gen = 0;
            uint32_t rlen;
            int i;
            SpValue rec;

            for (i = 0; i < 8; i++) {
                gen |= (uint64_t)(unsigned char)p[i] << (8 * i);
            }
            rlen = (uint32_t)(unsigned char)p[8] |
                   ((uint32_t)(unsigned char)p[9] << 8) |
                   ((uint32_t)(unsigned char)p[10] << 16) |
                   ((uint32_t)(unsigned char)p[11] << 24);
            p += 12;
            left -= 12;
            if (rlen > left) {
                /* buffer arène */
                return false;
            }
            if (gen > from && gen <= to &&
                sp_mp_decode(a, p, rlen, &rec) == SP_MP_OK &&
                rec.tag == SP_VAL_ARRAY) {
                if (!sp_array_push(a, arr, rec)) {
                    /* buffer arène */
                    return false;
                }
            }
            p += rlen;
            left -= rlen;
        }
    }
    *out = arr;
    return true;
}

/* ---- sérialisation binaire (little-endian explicite) -------------- */

static void put_u32(char **p, uint32_t v)
{
    (*p)[0] = (char)(v & 0xFFu);
    (*p)[1] = (char)((v >> 8) & 0xFFu);
    (*p)[2] = (char)((v >> 16) & 0xFFu);
    (*p)[3] = (char)((v >> 24) & 0xFFu);
    *p += 4;
}

static void put_u64(char **p, uint64_t v)
{
    int i;

    for (i = 0; i < 8; i++) {
        (*p)[i] = (char)((v >> (8 * i)) & 0xFFu);
    }
    *p += 8;
}

static void put_double(char **p, double d)
{
    uint64_t bits;

    memcpy(&bits, &d, sizeof(bits));
    put_u64(p, bits);
}

static void put_str(char **p, const SpString *s)
{
    put_u32(p, (uint32_t)s->len);
    memcpy(*p, s->bytes, s->len);
    *p += s->len;
}

/* returns: >=0 longueur, -1 cap insuffisante, -2 prop non scalaire */
static int64_t ser_value(char **p, size_t *left, SpValue v)
{
    if (*left < 1) {
        return -1;
    }
    switch (v.tag) {
    case SP_VAL_NIL:
        (*p)[0] = 'n';
        *p += 1;
        *left -= 1;
        return 0;
    case SP_VAL_BOOL:
        if (*left < 2) {
            return -1;
        }
        (*p)[0] = 'b';
        (*p)[1] = v.as.boolean ? 1 : 0;
        *p += 2;
        *left -= 2;
        return 0;
    case SP_VAL_INT:
        if (*left < 9) {
            return -1;
        }
        (*p)[0] = 'i';
        {
            char *q = *p + 1;

            put_u64(&q, (uint64_t)v.as.integer);
            *p = q;
        }
        *left -= 9;
        return 0;
    case SP_VAL_DECIMAL:
        if (*left < 9) {
            return -1;
        }
        (*p)[0] = 'd';
        {
            char *q = *p + 1;

            put_u64(&q, (uint64_t)v.as.decimal);
            *p = q;
        }
        *left -= 9;
        return 0;
    case SP_VAL_FLOAT:
        if (*left < 9) {
            return -1;
        }
        (*p)[0] = 'f';
        {
            char *q = *p + 1;

            put_double(&q, v.as.floating);
            *p = q;
        }
        *left -= 9;
        return 0;
    case SP_VAL_STRING:
        if (*left < 5 + v.as.string->len) {
            return -1;
        }
        (*p)[0] = 's';
        {
            char *q = *p + 1;

            put_str(&q, v.as.string);
            *p = q;
        }
        *left -= 5 + v.as.string->len;
        return 0;
    default:
        return -2;
    }
}

int64_t sp_graph_serialize(const SpGraph *g, char *buf, size_t cap)
{
    char *p = buf;
    size_t left = cap;
    size_t i;

    if (cap < 8) {
        return -1;
    }
    memcpy(p, SP_GRAPH_MAGIC, 4);
    p += 4;
    left -= 4;
    put_u32(&p, SP_GRAPH_VERSION);
    left -= 4;
    put_u32(&p, (uint32_t)g->name_count);
    left -= 4;
    for (i = 0; i < g->name_count; i++) {
        if (left < 4 + g->names[i]->len) {
            return -1;
        }
        put_str(&p, g->names[i]);
        left -= 4 + g->names[i]->len;
    }
    put_u32(&p, (uint32_t)g->node_count);
    left -= 4;
    for (i = 0; i < g->node_count; i++) {
        const SpGraphNode *nd = &g->nodes[i];
        SpHashNode *hn;

        if (left < 4 + 4 + 1) {
            return -1;
        }
        put_u32(&p, nd->label);
        left -= 4;
        put_u32(&p, (uint32_t)sp_hash_length(nd->props));
        left -= 4;
        p[0] = (char)nd->alive; /* CP-65, version 2 */
        p += 1;
        left -= 1;
        for (hn = nd->props->head; hn != NULL; hn = hn->order_next) {
            int64_t r;

            if (left < 4 + hn->key->len + 1) {
                return -1;
            }
            put_str(&p, hn->key);
            left -= 4 + hn->key->len;
            r = ser_value(&p, &left, hn->value);
            if (r != 0) {
                return r;
            }
        }
    }
    /* section arêtes séparée : tous les nœuds existent déjà au load */
    {
        size_t total_edges = 0;
        const SpGraphEdge *e;

        for (i = 0; i < g->node_count; i++) {
            const SpGraphEdge *e2;

            if (!g->nodes[i].alive) {
                continue;
            }
            for (e2 = g->nodes[i].edges; e2 != NULL; e2 = e2->next) {
                if (g->nodes[e2->dst].alive) {
                    total_edges++;
                }
            }
        }
        if (left < 4) {
            return -1;
        }
        put_u32(&p, (uint32_t)total_edges);
        left -= 4;
        for (i = 0; i < g->node_count; i++) {
            if (!g->nodes[i].alive) {
                continue;
            }
            for (e = g->nodes[i].edges; e != NULL; e = e->next) {
                if (!g->nodes[e->dst].alive) {
                    continue;
                }
                if (left < 20) {
                    return -1;
                }
                put_u32(&p, (uint32_t)i);
                put_u32(&p, e->dst);
                put_u32(&p, e->type);
                put_double(&p, e->weight);
                left -= 20;
            }
        }
    }
    return (int64_t)(p - buf);
}

/* ---- désérialisation ---------------------------------------------- */

typedef struct {
    const char *p;
    size_t left;
    bool bad;
} Rd;

static uint32_t get_u32(Rd *r)
{
    uint32_t v;

    if (r->left < 4) {
        r->bad = true;
        return 0;
    }
    v = (uint32_t)(unsigned char)r->p[0] |
        ((uint32_t)(unsigned char)r->p[1] << 8) |
        ((uint32_t)(unsigned char)r->p[2] << 16) |
        ((uint32_t)(unsigned char)r->p[3] << 24);
    r->p += 4;
    r->left -= 4;
    return v;
}

static uint64_t get_u64(Rd *r)
{
    uint64_t v = 0;
    int i;

    if (r->left < 8) {
        r->bad = true;
        return 0;
    }
    for (i = 0; i < 8; i++) {
        v |= (uint64_t)(unsigned char)r->p[i] << (8 * i);
    }
    r->p += 8;
    r->left -= 8;
    return v;
}

static double get_double(Rd *r)
{
    uint64_t bits = get_u64(r);
    double d;

    memcpy(&d, &bits, sizeof(d));
    return d;
}

static bool get_str(Rd *r, SpArena *a, SpString **out)
{
    uint32_t len = get_u32(r);

    if (r->bad || r->left < len) {
        r->bad = true;
        return false;
    }
    if (!sp_string_from_bytes(a, r->p, len, out)) {
        r->bad = true;
        return false;
    }
    r->p += len;
    r->left -= len;
    return true;
}

static bool get_value(Rd *r, SpArena *a, SpValue *out, int *err)
{
    char tag;

    if (r->left < 1) {
        r->bad = true;
        return false;
    }
    tag = r->p[0];
    r->p += 1;
    r->left -= 1;
    switch (tag) {
    case 'n':
        *out = sp_value_nil();
        return true;
    case 'b':
        if (r->left < 1) {
            r->bad = true;
            return false;
        }
        *out = sp_value_bool(r->p[0] != 0);
        r->p += 1;
        r->left -= 1;
        return true;
    case 'i':
        *out = sp_value_int((int64_t)get_u64(r));
        return !r->bad;
    case 'd':
        *out = sp_value_decimal((int64_t)get_u64(r));
        return !r->bad;
    case 'f':
        *out = sp_value_float(get_double(r));
        return !r->bad;
    case 's': {
        SpString *s = NULL;

        if (!get_str(r, a, &s)) {
            return false;
        }
        *out = sp_value_string(s);
        return true;
    }
    default:
        *err = 2;
        r->bad = true;
        return false;
    }
}

SpGraph *sp_graph_deserialize(SpArena *a, const char *buf, size_t len,
                              int *err)
{
    Rd r;
    SpGraph *g;
    uint32_t version, name_count, node_count, i;

    *err = 0;
    r.p = buf;
    r.left = len;
    r.bad = false;
    if (len < 8 || memcmp(buf, SP_GRAPH_MAGIC, 4) != 0) {
        *err = 1;
        return NULL;
    }
    r.p += 4;
    r.left -= 4;
    version = get_u32(&r);
    if (r.bad || version != SP_GRAPH_VERSION) {
        *err = 1;
        return NULL;
    }
    g = sp_graph_new(a);
    if (g == NULL) {
        *err = 1;
        return NULL;
    }
    name_count = get_u32(&r);
    for (i = 0; i < name_count && !r.bad; i++) {
        SpString *s = NULL;

        if (!get_str(&r, a, &s)) {
            break;
        }
        if (sp_graph_intern(a, g, s) < 0) {
            r.bad = true;
        }
    }
    node_count = get_u32(&r);
    for (i = 0; i < node_count && !r.bad; i++) {
        uint32_t label = get_u32(&r);
        uint32_t prop_count = get_u32(&r);
        uint32_t j;
        int64_t id;
        uint8_t alive = 1;

        if (version >= 2u && r.left >= 1) {
            alive = (uint8_t)r.p[0];
            r.p += 1;
            r.left -= 1;
        }
        id = sp_graph_add_node(a, g, label, NULL);
        if (id < 0) {
            r.bad = true;
            break;
        }
        g->nodes[id].alive = alive;
        for (j = 0; j < prop_count && !r.bad; j++) {
            SpString *k = NULL;
            SpValue v;

            if (!get_str(&r, a, &k)) {
                break;
            }
            if (!get_value(&r, a, &v, err)) {
                break;
            }
            if (!sp_hash_set(a, g->nodes[id].props, k, v)) {
                r.bad = true;
            }
        }
    }
    /* section arêtes : tous les nœuds sont chargés */
    {
        uint32_t ec = get_u32(&r);
        uint32_t k;

        for (k = 0; k < ec && !r.bad; k++) {
            uint32_t src = get_u32(&r);
            uint32_t dst = get_u32(&r);
            uint32_t type = get_u32(&r);
            double w = get_double(&r);

            if (!sp_graph_add_edge(a, g, src, dst, type, w)) {
                r.bad = true;
            }
        }
    }
    if (r.bad) {
        *err = *err != 0 ? *err : 1;
        return NULL;
    }
    return g;
}
