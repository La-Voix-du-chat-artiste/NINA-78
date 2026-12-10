/* property.h — Property : persistance clé-valeur transactionnelle façon
 * PStore, adossée à MasgPack (CP-64, DISCOVERY.md §34,
 * PROPERTY_CODING_PLAN.md).
 *
 * Un Property = chemin de fichier + SpHash en mémoire (clés String).
 * Le fichier est "PRP1" + MasgPack.pack(hash) (CP-63) : aucun codec
 * maison. 100 % arène (check-alloc). Pointeur mutable : JAMAIS copiable
 * entre arènes (SP_COPY_UNSUPPORTED, comme Graph CP-62) — un seul
 * acteur propriétaire par fichier (discipline CP-50..52).
 */
#ifndef SP_PROPERTY_H
#define SP_PROPERTY_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "arena.h"
#include "hash.h"
#include "value.h"

#define SP_PROPERTY_MAGIC "PRP1"
#define SP_PROPERTY_MAGIC_LEN 4u

typedef struct SpProperty {
    SpString *path;   /* chemin du fichier, arène */
    SpHash *data;     /* clés String -> valeurs, arène */
    bool in_tx;       /* dans transaction : []= n'auto-save pas (save
                       * unique au commit, façon PStore) */
} SpProperty;

typedef enum {
    SP_PROP_OK = 0,
    SP_PROP_OOM,          /* arène saturée */
    SP_PROP_IO,           /* fichier corrompu / inouvrable / rename KO */
    SP_PROP_UNSUPPORTED,  /* valeur non sérialisable (graph/objet/...) */
    SP_PROP_LIMIT         /* profondeur ou taille max (MasgPack) */
} SpPropStatus;

/* Nouveau store vide adossé à path (la clé path doit être une SpString
 * de l'arène). NULL si arène saturée. */
SpProperty *sp_property_new(SpArena *a, SpString *path);

/* Charge path : fichier absent -> store vide (OK) ; présent ->
 * "PRP1" + MasgPack ; en-tête invalide ou contenu tronqué ->
 * SP_PROP_IO. *out inchangé en cas d'erreur. */
SpPropStatus sp_property_load(SpArena *a, SpString *path,
                              SpProperty **out);

/* Sérialise data ("PRP1" + MasgPack) et écrit path.tmp puis rename en
 * path (écriture atomique). */
SpPropStatus sp_property_save(SpArena *a, const SpProperty *p);

#endif /* SP_PROPERTY_H */
