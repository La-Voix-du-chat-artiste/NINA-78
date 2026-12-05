/* checked.h — arithmétique et conversions contrôlées (CP-02).
 *
 * Règle unique : aucune opération C signée n'est exécutée si son résultat
 * n'est pas représentable. En cas d'échec, `*out` n'est JAMAIS modifié.
 *
 * Séparation volontaire : ce module ne connaît ni la VM ni les codes
 * d'erreur. Il retourne SpArithStatus ; vm/eval mappe vers SpErrorCode.
 */
#ifndef SP_CHECKED_H
#define SP_CHECKED_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum {
    SP_ARITH_OK = 0,
    SP_ARITH_OVERFLOW,
    SP_ARITH_DIV_ZERO
} SpArithStatus;

/* Sémantique Ruby (division plancher, modulo du signe du diviseur).
 * b == 0 -> SP_ARITH_DIV_ZERO.
 * a == INT64_MIN && b == -1 -> SP_ARITH_OVERFLOW (LIM-006), y compris
 * pour le modulo, dont le résultat mathématique vaudrait 0. */
SpArithStatus sp_checked_add_i64(int64_t a, int64_t b, int64_t *out);
SpArithStatus sp_checked_sub_i64(int64_t a, int64_t b, int64_t *out);
SpArithStatus sp_checked_neg_i64(int64_t a, int64_t *out);
SpArithStatus sp_checked_mul_i64(int64_t a, int64_t b, int64_t *out);
SpArithStatus sp_checked_div_i64(int64_t a, int64_t b, int64_t *out);
SpArithStatus sp_checked_mod_i64(int64_t a, int64_t b, int64_t *out);

SpArithStatus sp_checked_add_size(size_t a, size_t b, size_t *out);
SpArithStatus sp_checked_mul_size(size_t a, size_t b, size_t *out);

/* Conversions : false = hors domaine, sortie intacte. */
bool sp_checked_i64_to_size(int64_t v, size_t *out);   /* v >= 0 */
bool sp_checked_size_to_i64(size_t v, int64_t *out);   /* v <= INT64_MAX */
bool sp_checked_i64_to_u32(int64_t v, uint32_t *out);  /* 0 <= v <= UINT32_MAX */
bool sp_checked_size_to_u32(size_t v, uint32_t *out);  /* v <= UINT32_MAX */

/* Littéraux décimaux (docs/grammar.md §5).
 *
 * sp_checked_parse_u64_magnitude : `digits[0..len)` doit être non vide et
 * ne contenir que '0'..'9'. Aucun signe, aucun '_' (le lexer les retire
 * avant), aucun dépassement de UINT64_MAX.
 *
 * sp_checked_magnitude_to_i64 : positive exige magnitude <= INT64_MAX ;
 * négative accepte magnitude == 2^63 (donne INT64_MIN). Toute magnitude
 * supérieure est refusée. C'est l'unique règle qui autorise `-2^63`. */
bool sp_checked_parse_u64_magnitude(const char *digits, size_t len,
                                    uint64_t *out);
bool sp_checked_magnitude_to_i64(uint64_t magnitude, bool negative,
                                 int64_t *out);

#endif /* SP_CHECKED_H */
