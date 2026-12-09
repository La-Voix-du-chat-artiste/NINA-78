/* graph.c — graphe first-class natif C (CP-62, DISCOVERY.md §32,
 * GRAPH_CODING_PLAN.md). 100 % arène (check-alloc). */
#include "graph.h"

#include <stdio.h>
#include <string.h>

#include "decimal.h"
#include "object.h" /* sp_string_equal, sp_array_new, sp_array_push */

#define SP_GRAPH_MAGIC "NGB1"
#define SP_GRAPH_VERSION 1u

SpGraph *sp_graph_new(SpArena *a)
{
    SpGraph *g = sp_arena_alloc(a, sizeof(SpGraph));

    if (g == NULL) {
        return NULL;
    }
    memset(g, 0, sizeof(*g));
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

        if (nn == NULL) {
            return -1;
        }
        if (g->names != NULL) {
            memcpy(nn, g->names, g->name_count * sizeof(SpString *));
        }
        g->names = nn;
        g->name_cap = ncap;
    }
    g->names[g->name_count] = s;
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
    g->nodes[g->node_count].edge_count = 0;
    return (int64_t)g->node_count++;
}

bool sp_graph_add_edge(SpArena *a, SpGraph *g, uint32_t src, uint32_t dst,
                       uint32_t type, double weight)
{
    SpGraphEdge *e;

    if (src >= g->node_count || dst >= g->node_count) {
        return false;
    }
    e = sp_arena_alloc(a, sizeof(SpGraphEdge));
    if (e == NULL) {
        return false;
    }
    e->dst = dst;
    e->type = type;
    e->weight = weight;
    e->next = g->nodes[src].edges;
    g->nodes[src].edges = e;
    g->nodes[src].edge_count++;
    return true;
}

const SpGraphNode *sp_graph_node(const SpGraph *g, uint32_t id)
{
    if (id >= g->node_count) {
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

    if (start >= g->node_count) {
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
            if (!seen[e->dst]) {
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

        if (left < 4 + 4) {
            return -1;
        }
        put_u32(&p, nd->label);
        left -= 4;
        put_u32(&p, (uint32_t)sp_hash_length(nd->props));
        left -= 4;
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
            total_edges += g->nodes[i].edge_count;
        }
        if (left < 4) {
            return -1;
        }
        put_u32(&p, (uint32_t)total_edges);
        left -= 4;
        for (i = 0; i < g->node_count; i++) {
            for (e = g->nodes[i].edges; e != NULL; e = e->next) {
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

        id = sp_graph_add_node(a, g, label, NULL);
        if (id < 0) {
            r.bad = true;
            break;
        }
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
