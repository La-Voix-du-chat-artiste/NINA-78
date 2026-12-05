/* object.h — chaînes, tableaux, objets, classes, internage (CP-04).
 *
 * Règles (DISCOVERY.md §8.3) :
 *  - toute allocation passe par l'arène passée en premier paramètre ;
 *    aucune désallocation individuelle : la croissance alloue un nouveau
 *    buffer, l'ancien reste dans l'arène jusqu'à sp_vm_destroy ;
 *  - croissance contrôlée : capacité doublée via checked.h, plafonnée
 *    par SP_MAX_STRING_BYTES / SP_MAX_ARRAY_LEN / SP_MAX_INTERNED_NAMES ;
 *  - aucun accès C hors bornes : tout index passe par
 *    sp_array_normalize_index (index Ruby, négatifs inclus) ;
 *  - les structures ne sont pas comparées avec memcmp.
 */
#ifndef SP_OBJECT_H
#define SP_OBJECT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "arena.h"

#include "value.h"

/* --- Chaînes : len/capacity/bytes explicites, croissance contrôlée --- */

typedef struct SpString {
    size_t len;       /* octets utiles */
    size_t capacity;  /* octets alloués (>= len) */
    char *bytes;      /* dans l'arène ; pas de '\0' garanti : len fait foi */
} SpString;

/* Chaîne vide (capacity 0, bytes NULL). NULL si arène saturée. */
SpString *sp_string_new(SpArena *a);

/* Copie len octets dans une nouvelle chaîne. false si arène saturée
 * ou len > SP_MAX_STRING_BYTES. out peut être NULL (validation seule). */
bool sp_string_from_bytes(SpArena *a, const char *bytes, size_t len,
                          SpString **out);

/* Ajoute len octets en fin de chaîne, en réallouant si nécessaire.
 * false si arène saturée ou len total > SP_MAX_STRING_BYTES ; dans ce
 * cas *s est inchangée (aucune écriture partielle). */
bool sp_string_append(SpArena *a, SpString *s, const char *bytes, size_t len);

/* Égalité par octets (et par longueur). */
bool sp_string_equal(const SpString *x, const SpString *y);

/* String#length interne : octets utiles ; 0 si s == NULL. */
size_t sp_string_length(const SpString *s);

/* --- Tableaux d'SpValue : croissance contrôlée, index Ruby --- */

typedef struct SpArray {
    size_t len;
    size_t capacity;
    SpValue *items;   /* dans l'arène ; capacity >= len */
} SpArray;

/* Statut d'index : hors bornes deviendra SP_ERR_INDEX à l'évaluation. */
typedef enum {
    SP_INDEX_OK,
    SP_INDEX_OUT_OF_BOUNDS
} SpIndexStatus;

/* Tableau vide. NULL si arène saturée. */
SpArray *sp_array_new(SpArena *a);

/* Ajoute v en fin de tableau (croissance contrôlée). false si arène
 * saturée ou len atteindrait SP_MAX_ARRAY_LEN ; tableau inchangé. */
bool sp_array_push(SpArena *a, SpArray *arr, SpValue v);

/* Retire le dernier élément. false si vide (aucun changement). */
bool sp_array_pop(SpArray *arr, SpValue *out);

/* Normalise un index Ruby : -len <= i < len -> 0 <= pos < len.
 * Les index négatifs comptent depuis la fin (-1 = dernier).
 * Hors bornes -> SP_INDEX_OUT_OF_BOUNDS, *pos inchangée. */
SpIndexStatus sp_array_normalize_index(size_t len, int64_t index,
                                       size_t *pos);

/* Lecture par index Ruby. out inchangé si hors bornes. */
SpIndexStatus sp_array_get(const SpArray *arr, int64_t index, SpValue *out);

/* Écriture par index Ruby : hors bornes -> SP_INDEX_OUT_OF_BOUNDS
 * (IndexError côté évaluateur), aucune écriture partielle. */
SpIndexStatus sp_array_set(SpArray *arr, int64_t index, SpValue v);

/* Écriture par index Ruby avec ajout en fin (Array#[]=, CP-10) :
 * un index 0..len est accepté (len ajoute l'élément en fin, cf.
 * grammar.md §3), un index négatif valide (-len..-1) modifie
 * l'élément, tout autre index donne *status =
 * SP_INDEX_OUT_OF_BOUNDS (IndexError côté évaluateur), sans écriture
 * partielle. Retourne false uniquement si la croissance (ajout en
 * fin) échoue : arène saturée ou SP_MAX_ARRAY_LEN atteint (tableau
 * inchangé) ; le même index reste alors refusé au réessai. */
bool sp_array_set_extend(SpArena *a, SpArray *arr, int64_t index,
                         SpValue v, SpIndexStatus *status);

/* Array#length interne : nombre d'éléments ; 0 si arr == NULL. */
size_t sp_array_length(const SpArray *arr);

/* --- Internage des noms (ivars, classes) : identifiants stables --- */

typedef struct SpInternEntry {
    const char *bytes;   /* copie dans l'arène, terminée par '\0' */
    size_t len;
} SpInternEntry;

typedef struct SpIntern {
    size_t count;
    size_t capacity;
    SpInternEntry *entries; /* dans l'arène fournie à chaque sp_intern */
} SpIntern;

/* Prépare la table vide. false si t == NULL. Aucun pointeur d'arène
 * n'est conservé : la même table ne peut pas se retrouver liée à une
 * arène morte, et une copie de la structure reste inoffensive. */
bool sp_intern_init(SpIntern *t);

/* Interne (name, len) dans l'arène a et retourne son identifiant stable.
 * Interner deux fois le même nom donne le même id. false si arène
 * saturée, si a/t/out_id est NULL, ou si le nombre de noms dépasserait
 * SP_MAX_INTERNED_NAMES. */
bool sp_intern(SpIntern *t, SpArena *a, const char *name, size_t len,
               uint32_t *out_id);

/* Retourne les octets du nom d'id donné. false si id inconnu. */
bool sp_intern_name(const SpIntern *t, uint32_t id, const char **bytes,
                    size_t *len);

/* --- Classes et objets --- */

/* Classe : nom interné + parent (NULL pour la racine). Le corps des
 * méthodes et les invariants vivent dans les tables du resolver
 * (SpProgram) ; SpClass n'est que l'identité runtime des objets. */
typedef struct SpClass {
    uint32_t name;    /* id interné */
    SpClass *super;   /* NULL si pas de parent */
} SpClass;

SpClass *sp_class_new(SpArena *a, uint32_t name, SpClass *super);

/* Objet : classe + table d'ivars (noms internés, croissance contrôlée).
 * Les ivars absents valent nil (lecture sans échec). */
typedef struct SpIvarSlot {
    uint32_t name;
    SpValue value;
} SpIvarSlot;

typedef struct SpObject {
    SpClass *klass;
    size_t ivar_count;
    size_t ivar_capacity;
    SpIvarSlot *ivars;   /* dans l'arène */
} SpObject;

SpObject *sp_object_new(SpArena *a, SpClass *klass);

/* Lit l'ivar `name` ; absente -> out = nil et retour true. */
bool sp_object_get_ivar(const SpObject *o, uint32_t name, SpValue *out);

/* Écrit (ou ajoute) l'ivar `name`. false si arène saturée ou limite
 * d'ivars atteinte ; objet inchangé dans ce cas. */
bool sp_object_set_ivar(SpArena *a, SpObject *o, uint32_t name, SpValue v);

#endif /* SP_OBJECT_H */
