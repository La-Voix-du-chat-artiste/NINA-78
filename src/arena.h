/* arena.h — arène monotone bornée, propriétaire unique de la mémoire (CP-03).
 *
 * Règles (DISCOVERY.md §8, COBOL-inspired) :
 *  - TOUTE allocation du programme passe par ici ; aucun malloc/free
 *    ailleurs (vérifié par grep en porte de sortie).
 *  - Consommation monotone pendant un script : pas de libération
 *    individuelle, tout est rendu par sp_arena_destroy.
 *  - Plafond strict en octets (budget) : dépassement -> NULL, jamais
 *    d'abort ni de dépassement silencieux.
 *  - La mémoire retournée est alignée sur max_align_t et mise à zéro.
 *  - Toute arithmétique de taille passe par checked.h.
 */
#ifndef SP_ARENA_H
#define SP_ARENA_H

#include <stdbool.h>
#include <stddef.h>

/* La structure est publique (SpVm l'embedde par valeur) mais tout
 * accès passe par les fonctions ci-dessous ; les champs ne sont pas
 * destinés à être lus directement hors arena.c et tests. */
typedef struct SpArenaBlock {
    struct SpArenaBlock *next;
    size_t cap;            /* payload disponible dans ce bloc */
    size_t used;           /* payload déjà consommé */
    max_align_t payload[]; /* aligne tout le bloc sur max_align_t */
} SpArenaBlock;

/* CP-57 phase 3 : en-tête de chunk (16 octets, hors accounting) —
 * permet au GC mark-sweep conservateur de parcourir les allocations. */
typedef struct SpArenaChunk {
    size_t size;        /* taille payload (alignée), hors en-tête */
    union {
        struct SpArenaChunk *free_next; /* chaînage freelist si libre */
        size_t mark;                    /* bit de marquage si alloué */
    } u;
} SpArenaChunk;

typedef struct SpArena {
    SpArenaBlock *head;
    SpArenaBlock *tail;
    SpArenaChunk *free_list; /* CP-57 phase 3 : chunks libérés réutilisables */
    size_t budget;
    size_t max_budget;   /* CP-64 : plafond de croissance automatique
                          * (== budget par défaut : plafond strict) */
    size_t used_total;   /* somme des 'used' de tous les blocs */
    size_t alloc_count;
    bool initialized;
    /* A live opaque native session is owned by the global GFX pool, not by
     * this arena's chunks. Pin such arenas against mark-sweep collection;
     * destruction still releases the session through GFX_cleanup_arena. */
    bool native_session_pinned;
} SpArena;

/* Hook de test (CP-03) : armé via sp_arena_test_arm(n), la n-ième
 * tentative d'allocation suivante échoue en retournant NULL, sans effet
 * de bord sur l'état ; n == 0 désarme. Réservé aux tests ; le compteur
 * est désarmé après déclenchement. */
void sp_arena_test_arm(size_t nth);

/* Prépare l'arène. budget == 0 est refusé (retourne false).
 * Ne lit jamais *a : une variable de pile non initialisée est acceptée.
 * Ré-initialiser une arène vivante sans l'avoir détruite fuit ses blocs ;
 * sp_vm_init memset la VM avant, donc son chemin est sûr. */
bool sp_arena_init(SpArena *a, size_t budget);

/* CP-64 : autorise la croissance automatique du budget jusqu'à
 * max_budget (max_budget < budget -> ramené à budget). Par défaut
 * max == budget : plafond strict, aucun dépassement possible. */
void sp_arena_set_max(SpArena *a, size_t max_budget);

/* Libère tous les blocs et remet l'arène à zéro. Idempotente et sûre
 * sur arène jamais allouée ou déjà détruite. */
void sp_arena_destroy(SpArena *a);

/* Alloue n octets (n == 0 traité comme 1), alignés max_align_t, mis à
 * zéro. NULL si n dépasse le budget restant ou si le hook de test
 * déclenche ; dans ce cas l'état de l'arène est inchangé. */
void *sp_arena_alloc(SpArena *a, size_t n);

/* count * elem_size avec multiplication contrôlée ; échec -> NULL. */
void *sp_arena_alloc_array(SpArena *a, size_t count, size_t elem_size);

/* Octets de charge utile consommés (hors en-têtes de blocs). */
size_t sp_arena_used_bytes(const SpArena *a);

/* Plafond total en octets tel qu'initialisé. */
size_t sp_arena_budget(const SpArena *a);

/* Nombre de tentatives d'allocation réussies depuis l'initialisation. */
size_t sp_arena_alloc_count(const SpArena *a);

/* CP-57 phase 3 — GC mark-sweep CONSERVATEUR par arène (acteur).
 * Marque : (1) les chunks contenant les racines externes `roots`
 * (ex. vm.source, mailbox.slots — structures hors arène) ; (2) tout
 * mot aligné du payload qui pointe dans le payload d'un chunk de cette
 * arène (balayage conservateur : un faux positif retient un objet,
 * jamais l'inverse). Sweep : chunks non marqués -> freelist.
 * Retourne les octets payload libérés. Ne JAMAIS appeler pendant un
 * pas d'évaluation (les racines C-stack ne sont pas scannées). */
size_t sp_arena_gc(SpArena *a, const void **roots, size_t nroots);

#endif /* SP_ARENA_H */
