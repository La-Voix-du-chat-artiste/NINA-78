/* arena.c — implémentation de l'arène monotone.
 *
 * SEUL fichier du projet autorisé à appeler malloc/free.
 * Les blocs sont chaînés ; une allocation qui ne tient pas dans le bloc
 * courant en déclenche un nouveau (taille clampée au budget restant).
 * Le budget compte la charge utile demandée, pas les en-têtes de blocs.
 */
#include "arena.h"

#include <stdlib.h>
#include <string.h>

#include "checked.h"
#include "config.h"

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
    a->initialized = true;
    return true;
}

void sp_arena_destroy(SpArena *a)
{
    struct SpArenaBlock *b;

    if (a == NULL) {
        return;
    }
    b = a->head;
    while (b != NULL) {
        struct SpArenaBlock *next = b->next;
        free(b); /* SEUL free du projet */
        b = next;
    }
    memset(a, 0, sizeof(*a));
}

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

    b = a->tail;
    if (b != NULL) {
        avail = b->cap - b->used;
        if (need <= avail) {
            void *p = (unsigned char *)b->payload + b->used;
            b->used += need;
            a->used_total += need;
            a->alloc_count++;
            memset(p, 0, n);
            return p;
        }
    }

    /* Nouveau bloc : au moins 'need', clampé au budget restant. */
    {
        size_t want = need > SP_ARENA_CHUNK ? need : SP_ARENA_CHUNK;
        size_t remaining;
        size_t cap;
        size_t block_size;

        if (a->used_total > a->budget || need > a->budget - a->used_total) {
            return NULL; /* plafond atteint : SP_ERR_OUT_OF_MEMORY côté VM */
        }
        remaining = a->budget - a->used_total;
        cap = want <= remaining ? want : remaining;
        if (cap < need) {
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
        b->used = need;
        if (a->tail != NULL) {
            a->tail->next = b;
        } else {
            a->head = b;
        }
        a->tail = b;
        a->used_total += need;
        a->alloc_count++;
        memset(b->payload, 0, n);
        return b->payload;
    }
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
