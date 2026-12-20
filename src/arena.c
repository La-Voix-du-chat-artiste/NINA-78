/* arena.c — implémentation de l'arène monotone.
 *
 * SEUL fichier du projet autorisé à appeler malloc/free.
 * Les blocs sont chaînés ; une allocation qui ne tient pas dans le bloc
 * courant en déclenche un nouveau (taille clampée au budget restant).
 * Le budget compte la charge utile demandée, pas les en-têtes de blocs.
 */
#include "arena.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "checked.h"
#include "config.h"
#include "gfx_internal.h"

/* Taille par défaut d'un nouveau bloc (payload). */
#define SP_ARENA_CHUNK ((size_t)64 * 1024)

static size_t g_fail_countdown = 0;

void sp_arena_test_arm(size_t nth)
{
    g_fail_countdown = nth;
}

/* align_up utilise un masque : l'alignement doit être une puissance de 2. */
_Static_assert((sizeof(max_align_t) & (sizeof(max_align_t) - 1u)) == 0,
               "sizeof(max_align_t) doit etre une puissance de 2");

static size_t sp_align_up(size_t n)
{
    const size_t align = sizeof(max_align_t);

    if (n > SIZE_MAX - (align - 1u)) {
        return 0; /* l'arrondi déborderait */
    }
    return (n + (align - 1u)) & ~(align - 1u);
}

bool sp_arena_init(SpArena *a, size_t budget)
{
    if (a == NULL || budget == 0) {
        return false;
    }
    /* N'effectue AUCUNE lecture de *a : l'appelant peut fournir une
     * variable de pile non initialisée. Une arène déjà vivante doit être
     * détruite avant ré-initialisation, sinon ses blocs fuient. */
    memset(a, 0, sizeof(*a));
    a->budget = budget;
    a->max_budget = budget; /* par défaut : plafond strict */
    a->initialized = true;
    return true;
}

void sp_arena_set_max(SpArena *a, size_t max_budget)
{
    if (a == NULL || !a->initialized) {
        return;
    }
    a->max_budget = max_budget < a->budget ? a->budget : max_budget;
}

void sp_arena_destroy(SpArena *a)
{
    struct SpArenaBlock *b;

    if (a == NULL) {
        return;
    }
    GFX_cleanup_arena(a);
    b = a->head;
    while (b != NULL) {
        struct SpArenaBlock *next = b->next;
        free(b); /* SEUL free du projet */
        b = next;
    }
    memset(a, 0, sizeof(*a));
}

/* CP-57 phase 3 : chaque allocation est précédée d'un en-tête de chunk
 * (16 octets, aligné max_align_t, HORS accounting used_total). */
#define SP_CHUNK_HDR ((size_t)sizeof(SpArenaChunk))
_Static_assert((SP_CHUNK_HDR & (sizeof(max_align_t) - 1u)) == 0,
               "l'en-tete de chunk doit preserver l'alignement max_align_t");

void *sp_arena_alloc(SpArena *a, size_t n)
{
    struct SpArenaBlock *b;
    size_t need;
    size_t avail;

    if (a == NULL || !a->initialized) {
        return NULL;
    }
    if (n == 0) {
        n = 1; /* un pointeur valide distinct par allocation */
    }
    need = sp_align_up(n);
    if (need == 0) {
        return NULL; /* débordement d'arrondi = demande absurde */
    }

    /* Hook de test : la Nième tentative échoue sans effet de bord. */
    if (g_fail_countdown > 0) {
        g_fail_countdown--;
        if (g_fail_countdown == 0) {
            return NULL;
        }
    }

    /* CP-57 phase 3 : freelist d'abord (first-fit, split si le reste
     * vaut au moins un chunk + 16 octets). */
    {
        SpArenaChunk **pp;
        for (pp = &a->free_list; *pp != NULL; pp = &(*pp)->u.free_next) {
            SpArenaChunk *c = *pp;
            if (c->size >= need) {
                if (c->size - need >= SP_CHUNK_HDR + 16) {
                    SpArenaChunk *rest =
                        (SpArenaChunk *)((unsigned char *)c + SP_CHUNK_HDR +
                                         need);
                    rest->size = c->size - need - SP_CHUNK_HDR;
                    rest->u.free_next = c->u.free_next;
                    c->size = need;
                    c->u.free_next = NULL;
                    *pp = rest;
                } else {
                    *pp = c->u.free_next;
                }
                c->u.mark = 0;
                a->used_total += c->size;
                a->alloc_count++;
                memset((unsigned char *)c + SP_CHUNK_HDR, 0, n);
                return (unsigned char *)c + SP_CHUNK_HDR;
            }
        }
    }

    b = a->tail;
    if (b != NULL) {
        avail = b->cap - b->used;
        if (SP_CHUNK_HDR + need <= avail) {
            SpArenaChunk *c = (SpArenaChunk *)((unsigned char *)b->payload +
                                               b->used);
            void *p = (unsigned char *)c + SP_CHUNK_HDR;
            c->size = need;
            c->u.mark = 0;
            b->used += SP_CHUNK_HDR + need;
            a->used_total += need;
            a->alloc_count++;
            memset(p, 0, n);
            return p;
        }
    }

    /* Nouveau bloc : au moins 'need', clampé au budget restant. */
    {
        size_t want = need + SP_CHUNK_HDR > SP_ARENA_CHUNK
                          ? need + SP_CHUNK_HDR
                          : SP_ARENA_CHUNK;
        size_t remaining;
        size_t cap;
        size_t block_size;

        if (a->used_total > a->budget ||
            need > a->budget - a->used_total) {
            /* CP-64 : croissance automatique du budget jusqu'à
             * max_budget (64 Mo -> 256 Mo par défaut côté VM) ; au-delà,
             * plafond atteint : SP_ERR_OUT_OF_MEMORY côté VM. */
            size_t target;

            if (a->budget >= a->max_budget) {
                return NULL;
            }
            if (sp_checked_mul_size(a->budget, 2, &target) != SP_ARITH_OK ||
                target < a->used_total + need) {
                if (sp_checked_add_size(a->used_total, need, &target) !=
                    SP_ARITH_OK) {
                    return NULL;
                }
            }
            if (target > a->max_budget) {
                target = a->max_budget;
            }
            if (target <= a->budget) {
                return NULL;
            }
            a->budget = target;
        }
        remaining = a->budget - a->used_total;
        /* Le budget compte la charge utile (used_total) ; l'en-tête de
         * chunk est des métadonnées : le bloc peut dépasser 'remaining'
         * d'au plus SP_CHUNK_HDR. */
        cap = want <= remaining + SP_CHUNK_HDR ? want : remaining + SP_CHUNK_HDR;
        if (cap < SP_CHUNK_HDR + need) {
            return NULL;
        }
        if (sp_checked_add_size(cap, sizeof(struct SpArenaBlock),
                                &block_size) != SP_ARITH_OK) {
            return NULL;
        }
        b = malloc(block_size); /* SEUL malloc du projet */
        if (b == NULL) {
            return NULL; /* OOM système : traité comme plafond */
        }
        b->next = NULL;
        b->cap = cap;
        b->used = SP_CHUNK_HDR + need;
        if (a->tail != NULL) {
            a->tail->next = b;
        } else {
            a->head = b;
        }
        a->tail = b;
        {
            SpArenaChunk *c = (SpArenaChunk *)b->payload;
            c->size = need;
            c->u.mark = 0;
        }
        a->used_total += need;
        a->alloc_count++;
        memset((unsigned char *)b->payload + SP_CHUNK_HDR, 0, n);
        return (unsigned char *)b->payload + SP_CHUNK_HDR;
    }
}

/* CP-57 phase 3 — retrouve le chunk dont le payload contient p. */
static SpArenaChunk *sp_arena_find_chunk(SpArena *a,
                                         const unsigned char *p)
{
    struct SpArenaBlock *b;

    for (b = a->head; b != NULL; b = b->next) {
        const unsigned char *base = (const unsigned char *)b->payload;
        if (p >= base && p < base + b->used) {
            size_t off = 0;
            while (off + SP_CHUNK_HDR <= b->used) {
                SpArenaChunk *c = (SpArenaChunk *)(base + off);
                const unsigned char *pl = base + off + SP_CHUNK_HDR;
                if (p >= pl && p < pl + c->size) {
                    return c;
                }
                if (c->size == 0) {
                    break; /* sécurité : évite une boucle infinie */
                }
                off += SP_CHUNK_HDR + c->size;
            }
            return NULL; /* dans la zone d'en-tête du bloc */
        }
    }
    return NULL;
}

size_t sp_arena_gc(SpArena *a, const void **roots, size_t nroots)
{
    struct SpArenaBlock *b;
    size_t freed = 0;
    size_t i;
    const size_t align = sizeof(max_align_t);

    if (a == NULL || !a->initialized) {
        return 0;
    }
    /* Native GFX sessions have pool-global ownership and no GC finalizer.
     * Do not collect an arena that can still own a usable session. */
    if (GFX_arena_pinned(a)) {
        return 0;
    }

    /* (1) racines externes explicites. */
    for (i = 0; i < nroots; i++) {
        SpArenaChunk *c =
            sp_arena_find_chunk(a, (const unsigned char *)roots[i]);
        if (c != NULL) {
            c->u.mark = 1;
        }
    }

    /* (2) balayage conservateur des payloads : tout mot aligné qui
     * pointe dans le payload d'un chunk de cette arène marque ce chunk. */
    for (b = a->head; b != NULL; b = b->next) {
        size_t off;
        for (off = 0; off + sizeof(size_t) <= b->used; off += align) {
            size_t w;
            memcpy(&w, (const unsigned char *)b->payload + off,
                   sizeof(size_t));
            if (w != 0 && (w & (align - 1u)) == 0) {
                SpArenaChunk *c = sp_arena_find_chunk(
                    a, (const unsigned char *)(uintptr_t)w);
                if (c != NULL) {
                    c->u.mark = 1;
                }
            }
        }
    }

    /* (3) sweep : chunks non marqués -> freelist. */
    for (b = a->head; b != NULL; b = b->next) {
        size_t off = 0;
        while (off + SP_CHUNK_HDR <= b->used) {
            SpArenaChunk *c = (SpArenaChunk *)((unsigned char *)b->payload +
                                               off);
            size_t sz = c->size;
            if (sz == 0) {
                break; /* sécurité */
            }
            if (c->u.mark) {
                c->u.mark = 0;
            } else {
                c->u.free_next = a->free_list;
                a->free_list = c;
                a->used_total -= sz;
                freed += sz;
            }
            off += SP_CHUNK_HDR + sz;
        }
    }
    return freed;
}

void *sp_arena_alloc_array(SpArena *a, size_t count, size_t elem_size)
{
    size_t total;

    if (sp_checked_mul_size(count, elem_size, &total) != SP_ARITH_OK) {
        return NULL;
    }
    return sp_arena_alloc(a, total);
}

size_t sp_arena_used_bytes(const SpArena *a)
{
    return a != NULL ? a->used_total : 0;
}

size_t sp_arena_budget(const SpArena *a)
{
    return a != NULL ? a->budget : 0;
}

size_t sp_arena_alloc_count(const SpArena *a)
{
    return a != NULL ? a->alloc_count : 0;
}
