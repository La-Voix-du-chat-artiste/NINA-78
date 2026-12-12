/* vector.h — CP-78 : Vector, buffer contigu de double dans l'arène
 * (DISCOVERY.md §46 Option A). Pas de SpValue par élément : 8 octets
 * par scalaire, la moitié d'un Array de Float — et les builtins C
 * (add!/dot/...) sont auto-vectorisés par le compilateur (NEON arm64).
 *
 * Discipline arène identique à Graph (CP-62) / Property (CP-64) :
 * pointeur mutable, jamais partagé entre arènes (SP_COPY_UNSUPPORTED).
 */
#ifndef SP_VECTOR_H
#define SP_VECTOR_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "arena.h"
#include "object.h" /* SpIndexStatus, sp_array_normalize_index */

#define SP_MAX_VECTOR_LEN ((size_t)16 * 1024 * 1024) /* 16M doubles = 128 Mo */

typedef struct SpVector {
    size_t len;
    double *data; /* dans l'arène, len éléments */
} SpVector;

/* Nouveau vecteur zéro-rempli. NULL si arène saturée ou len > plafond. */
SpVector *sp_vector_new(SpArena *a, size_t len);

/* Accès normalisé (index Ruby, négatifs inclus). */
SpIndexStatus sp_vector_get(const SpVector *v, int64_t index, double *out);
SpIndexStatus sp_vector_set(SpVector *v, int64_t index, double value);

#endif /* SP_VECTOR_H */
