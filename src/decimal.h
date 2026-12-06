/* decimal.h — décimal fixe façon COBOL (CP-48).
 *
 * Pas de virgule flottante binaire : un décimal est un entier int64
 * `mantissa` mis à l'échelle fixe SP_DEC_SCALE (10^9), exactement comme
 * un PIC COBOL V9(9). Toute valeur décimale à au plus 9 chiffres après
 * la virgule est représentée sans aucune erreur d'arrondi.
 */
#ifndef SP_DECIMAL_H
#define SP_DECIMAL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Échelle fixe : 9 chiffres après la virgule (PIC V9(9)). */
#define SP_DEC_SCALE 1000000000LL
#define SP_DEC_SCALE_DIGITS 9

typedef enum {
    SP_DEC_OK,
    SP_DEC_OVERFLOW,   /* mantissa hors int64 */
    SP_DEC_DIV_ZERO
} SpDecStatus;

/* Conversion int64 -> décimal (mantissa = i * SP_DEC_SCALE). */
SpDecStatus sp_dec_from_int(int64_t i, int64_t *out);

/* Arithmétique fixe. mul tronque vers zéro (comportement COBOL par
 * défaut), div idem. */
SpDecStatus sp_dec_add(int64_t a, int64_t b, int64_t *out);
SpDecStatus sp_dec_sub(int64_t a, int64_t b, int64_t *out);
SpDecStatus sp_dec_mul(int64_t a, int64_t b, int64_t *out);
SpDecStatus sp_dec_div(int64_t a, int64_t b, int64_t *out);
SpDecStatus sp_dec_mod(int64_t a, int64_t b, int64_t *out);
SpDecStatus sp_dec_neg(int64_t a, int64_t *out);

/* Comparaison de mantisses (même échelle) : -1, 0, 1. */
int sp_dec_cmp(int64_t a, int64_t b);

/* Formattage exact dans `buf` (taille >= 32) : "-12.340000000" puis
 * élagage des zéros finaux ("-12.34") ; "0" pour zéro. Retourne le
 * nombre d'octets écrits, ou -1 si buf est trop petit. */
int sp_dec_format(int64_t mantissa, char *buf, size_t cap);

#endif /* SP_DECIMAL_H */
