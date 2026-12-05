/* env.h — frames d'exécution et slots de variables (CP-08).
 *
 * Règles (CODING_PLAN.md CP-08) :
 *  - un frame porte le `self` courant et les slots (paramètres puis
 *    locales) de la portée ; les slots sont initialisés à nil ;
 *  - chaque frame possède ses slots : deux méthodes qui utilisent le
 *    même nom ont des slots indépendants (CP-07, ISS-002) ;
 *  - les frames forment une pile chaînée (caller) : chaque frame est
 *    alloué dans l'arène (monotone), jamais désalloué individuellement ;
 *  - tout index passe par des accès contrôlés : un index hors frame est
 *    un bug interne (SP_ERR_INTERNAL côté évaluateur), jamais une
 *    lecture hors bornes.
 *
 * Le frame racine (CP-08) porte les locales du programme et le self
 * principal ; CP-09 ajoute les frames de méthode : paramètres liés aux
 * slots 0..param_count-1 puis locales à partir de param_count (le
 * resolver décale les locales, aucun chevauchement possible).
 */
#ifndef SP_ENV_H
#define SP_ENV_H

#include <stdbool.h>
#include <stddef.h>

#include "object.h"
#include "value.h"

typedef struct SpFrame {
    struct SpFrame *caller; /* NULL pour le frame racine */
    SpObject *self;         /* objet servant de self (jamais NULL) */
    SpValue *slots;         /* arène ; paramètres puis locales, nil */
    size_t slot_count;
} SpFrame;

/* Crée un frame avec slot_count slots initialisés à nil. false si
 * arène saturée ou arguments invalides (self == NULL refusé). */
bool sp_frame_new(SpArena *a, SpFrame *caller, SpObject *self,
                  size_t slot_count, SpFrame **out);

/* Lit le slot idx ; out inchangé et false si frame/idx invalides. */
bool sp_frame_get(const SpFrame *f, size_t idx, SpValue *out);

/* Écrit le slot idx ; false (frame inchangé) si frame/idx invalides. */
bool sp_frame_set(SpFrame *f, size_t idx, SpValue v);

#endif /* SP_ENV_H */
