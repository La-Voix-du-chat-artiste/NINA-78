/* object_test.c — chaînes, tableaux, internage, classes, objets (CP-04). */
#include "test.h"

#include <string.h>

#include "arena.h"
#include "config.h"
#include "object.h"

int sp_test_failures = 0;

/* Porte CP-04 : constructeurs zéro-initialisés (arène), champs vides. */
static void test_zero_init(void)
{
    SpArena a;
    SpString *s;
    SpArray *arr;
    SpObject *o;
    SpClass *k;

    ASSERT_TRUE(sp_arena_init(&a, 1 << 16));

    s = sp_string_new(&a);
    ASSERT_TRUE(s != NULL);
    ASSERT_EQ(s->len, 0);
    ASSERT_EQ(s->capacity, 0);
    ASSERT_TRUE(s->bytes == NULL);
    ASSERT_EQ(sp_string_length(s), 0);
    ASSERT_EQ(sp_string_length(NULL), 0);

    arr = sp_array_new(&a);
    ASSERT_TRUE(arr != NULL);
    ASSERT_EQ(arr->len, 0);
    ASSERT_EQ(arr->capacity, 0);
    ASSERT_TRUE(arr->items == NULL);
    ASSERT_EQ(sp_array_length(arr), 0);
    ASSERT_EQ(sp_array_length(NULL), 0);

    k = sp_class_new(&a, 7, NULL);
    ASSERT_TRUE(k != NULL);
    if (k == NULL) {
        sp_arena_destroy(&a);
        return;
    }
    ASSERT_EQ(k->name, 7);
    ASSERT_TRUE(k->super == NULL);

    o = sp_object_new(&a, k);
    ASSERT_TRUE(o != NULL);
    if (o == NULL) {
        sp_arena_destroy(&a);
        return;
    }
    ASSERT_TRUE(o->klass == k);
    ASSERT_EQ(o->ivar_count, 0);
    ASSERT_EQ(o->ivar_capacity, 0);
    ASSERT_TRUE(o->ivars == NULL);

    sp_arena_destroy(&a);
}

static void test_string_growth(void)
{
    SpArena a;
    SpString *s;
    size_t i;

    ASSERT_TRUE(sp_arena_init(&a, 1 << 20));
    ASSERT_TRUE(sp_string_new(&a) != NULL);

    /* croissance au-delà de la capacité initiale : contenu préservé */
    ASSERT_TRUE(sp_string_from_bytes(&a, "abc", 3, &s));
    ASSERT_TRUE(sp_string_append(&a, s, "defghijklmnopqrstuvwxyz", 23));
    ASSERT_EQ(s->len, 26);
    ASSERT_TRUE(s->capacity >= s->len);
    ASSERT_TRUE(strncmp(s->bytes, "abcdefghijklmnopqrstuvwxyz", 26) == 0);

    /* vider puis rallonger : append sur chaîne vide */
    {
        SpString *empty = sp_string_new(&a);

        ASSERT_TRUE(empty != NULL);
        ASSERT_EQ(empty->len, 0);
        ASSERT_TRUE(sp_string_append(&a, empty, "x", 1));
        ASSERT_EQ(empty->len, 1);
        ASSERT_TRUE(empty->bytes[0] == 'x');
    }

    /* beaucoup d'appends : aucun dépassement, len exact */
    {
        SpString *big = sp_string_new(&a);

        ASSERT_TRUE(big != NULL);
        for (i = 0; i < 1000; i++) {
            ASSERT_TRUE(sp_string_append(&a, big, "ab", 2));
        }
        ASSERT_EQ(big->len, 2000);
        ASSERT_TRUE(big->bytes[0] == 'a' && big->bytes[1999] == 'b');
    }

    /* NULL/len 0 tolérés ; NULL/len > 0 refusé */
    ASSERT_TRUE(sp_string_append(&a, s, NULL, 0));
    ASSERT_EQ(s->len, 26);
    ASSERT_FALSE(sp_string_append(&a, s, NULL, 3));
    ASSERT_EQ(s->len, 26); /* inchangée après refus */
    ASSERT_FALSE(sp_string_append(&a, NULL, "x", 1));

    /* auto-ajout complet : croissance, l'ancien buffer reste lisible */
    {
        SpString *self = sp_string_new(&a);

        ASSERT_TRUE(self != NULL);
        ASSERT_TRUE(sp_string_append(&a, self, "abc", 3));
        ASSERT_TRUE(sp_string_append(&a, self, self->bytes, self->len));
        ASSERT_EQ(self->len, 6);
        ASSERT_TRUE(memcmp(self->bytes, "abcabc", 6) == 0);
    }

    /* chevauchement en place (sans croissance) : src [3,6), dst [5,8).
     * memcpy serait UB ; memmove doit produire un résultat déterministe.
     * Les octets 5..7 sont dans la capacité (arène zéro-initialisée). */
    {
        SpString *ov = sp_string_new(&a);

        ASSERT_TRUE(ov != NULL);
        ASSERT_TRUE(sp_string_append(&a, ov, "ab", 2));    /* capacité 4 */
        ASSERT_TRUE(sp_string_append(&a, ov, "cde", 3));   /* capacité 8 */
        ASSERT_EQ(ov->capacity, 8);
        ASSERT_TRUE(sp_string_append(&a, ov, ov->bytes + 3, 3));
        ASSERT_EQ(ov->len, 8);
        ASSERT_TRUE(memcmp(ov->bytes, "abcdede", 7) == 0);
    }

    /* dépassement de SP_MAX_STRING_BYTES refusé, chaîne inchangée */
    ASSERT_FALSE(sp_string_from_bytes(&a, NULL, SP_MAX_STRING_BYTES + 1,
                                      NULL));
    sp_arena_destroy(&a);
}

static void test_string_equality(void)
{
    SpArena a;
    SpString *x, *y, *e1, *e2;

    ASSERT_TRUE(sp_arena_init(&a, 1 << 16));
    ASSERT_TRUE(sp_string_from_bytes(&a, "abc", 3, &x));
    ASSERT_TRUE(sp_string_from_bytes(&a, "abc", 3, &y));
    ASSERT_TRUE(sp_string_from_bytes(&a, "abd", 3, NULL));
    ASSERT_TRUE(sp_string_from_bytes(&a, "ab", 2, NULL));
    ASSERT_TRUE(sp_string_new(&a) != NULL);
    ASSERT_TRUE(sp_string_new(&a) != NULL);
    ASSERT_TRUE(sp_string_from_bytes(&a, "", 0, &e1));
    ASSERT_TRUE(sp_string_from_bytes(&a, "", 0, &e2));

    ASSERT_TRUE(sp_string_equal(x, y));
    ASSERT_TRUE(sp_string_equal(x, x));
    ASSERT_TRUE(sp_string_equal(e1, e2));
    ASSERT_EQ(sp_string_length(e1), 0);
    ASSERT_FALSE(sp_string_equal(x, e1));
    sp_arena_destroy(&a);
}

static void test_array_push_pop_index(void)
{
    SpArena a;
    SpArray *arr;
    SpValue out;
    size_t pos;

    ASSERT_TRUE(sp_arena_init(&a, 1 << 20));
    arr = sp_array_new(&a);
    ASSERT_TRUE(arr != NULL);

    /* pop sur vide : refus, aucun changement */
    ASSERT_FALSE(sp_array_pop(arr, &out));
    ASSERT_EQ(arr->len, 0);

    ASSERT_TRUE(sp_array_push(&a, arr, sp_value_int(10)));
    ASSERT_TRUE(sp_array_push(&a, arr, sp_value_int(20)));
    ASSERT_TRUE(sp_array_push(&a, arr, sp_value_int(30)));
    ASSERT_EQ(arr->len, 3);
    ASSERT_EQ(sp_array_length(arr), 3);
    ASSERT_TRUE(arr->capacity >= arr->len);
    ASSERT_FALSE(sp_array_push(&a, NULL, sp_value_int(1)));

    /* index positifs */
    ASSERT_EQ(sp_array_get(arr, 0, &out), SP_INDEX_OK);
    ASSERT_TRUE(sp_value_equal(out, sp_value_int(10)));
    ASSERT_EQ(sp_array_get(arr, 2, &out), SP_INDEX_OK);
    ASSERT_TRUE(sp_value_equal(out, sp_value_int(30)));

    /* index négatifs : -1 = dernier */
    ASSERT_EQ(sp_array_get(arr, -1, &out), SP_INDEX_OK);
    ASSERT_TRUE(sp_value_equal(out, sp_value_int(30)));
    ASSERT_EQ(sp_array_get(arr, -3, &out), SP_INDEX_OK);
    ASSERT_TRUE(sp_value_equal(out, sp_value_int(10)));

    /* hors bornes : jamais d'accès C, out inchangé */
    out = sp_value_int(99);
    ASSERT_EQ(sp_array_get(arr, 3, &out), SP_INDEX_OUT_OF_BOUNDS);
    ASSERT_TRUE(sp_value_equal(out, sp_value_int(99)));
    ASSERT_EQ(sp_array_get(arr, -4, &out), SP_INDEX_OUT_OF_BOUNDS);
    ASSERT_EQ(sp_array_get(arr, INT64_MIN, &out), SP_INDEX_OUT_OF_BOUNDS);
    ASSERT_EQ(sp_array_get(arr, INT64_MAX, &out), SP_INDEX_OUT_OF_BOUNDS);

    /* écritures : valides et invalides, aucune partielle */
    ASSERT_EQ(sp_array_set(arr, 1, sp_value_int(22)), SP_INDEX_OK);
    ASSERT_EQ(sp_array_set(arr, -3, sp_value_int(11)), SP_INDEX_OK);
    ASSERT_TRUE(sp_value_equal(arr->items[0], sp_value_int(11)));
    ASSERT_TRUE(sp_value_equal(arr->items[1], sp_value_int(22)));
    ASSERT_EQ(sp_array_set(arr, 3, sp_value_int(99)),
              SP_INDEX_OUT_OF_BOUNDS);
    ASSERT_EQ(sp_array_set(arr, -4, sp_value_int(99)),
              SP_INDEX_OUT_OF_BOUNDS);
    ASSERT_EQ(arr->len, 3);

    /* normalisation directe */
    ASSERT_EQ(sp_array_normalize_index(3, -1, &pos), SP_INDEX_OK);
    ASSERT_EQ(pos, 2);
    ASSERT_EQ(sp_array_normalize_index(3, -3, &pos), SP_INDEX_OK);
    ASSERT_EQ(pos, 0);
    ASSERT_EQ(sp_array_normalize_index(0, 0, &pos),
              SP_INDEX_OUT_OF_BOUNDS);
    ASSERT_EQ(sp_array_normalize_index(0, -1, &pos),
              SP_INDEX_OUT_OF_BOUNDS);

    /* pop : dernier sorti, len décrémenté */
    ASSERT_TRUE(sp_array_pop(arr, &out));
    ASSERT_TRUE(sp_value_equal(out, sp_value_int(30)));
    ASSERT_EQ(arr->len, 2);
    ASSERT_EQ(sp_array_get(arr, 1, &out), SP_INDEX_OK);
    ASSERT_TRUE(sp_value_equal(out, sp_value_int(22)));

    /* croissance : beaucoup de push, tous relisibles */
    {
        SpArray *big = sp_array_new(&a);
        size_t i;

        ASSERT_TRUE(big != NULL);
        for (i = 0; i < 5000; i++) {
            ASSERT_TRUE(sp_array_push(&a, big, sp_value_int((int64_t)i)));
        }
        ASSERT_EQ(big->len, 5000);
        ASSERT_EQ(sp_array_get(big, 4999, &out), SP_INDEX_OK);
        ASSERT_TRUE(sp_value_equal(out, sp_value_int(4999)));
        ASSERT_EQ(sp_array_get(big, -1, &out), SP_INDEX_OK);
        ASSERT_TRUE(sp_value_equal(out, sp_value_int(4999)));
    }

    /* écriture hors bornes ne crée jamais d'élément */
    ASSERT_EQ(sp_array_set(arr, 5, sp_value_int(1)),
              SP_INDEX_OUT_OF_BOUNDS);
    ASSERT_EQ(arr->len, 2);

    sp_arena_destroy(&a);
}

static void test_intern(void)
{
    SpArena a;
    SpIntern t;
    uint32_t id_a, id_a2, id_b, id_empty;
    const char *bytes;
    size_t len;

    ASSERT_TRUE(sp_arena_init(&a, 1 << 18));
    ASSERT_TRUE(sp_intern_init(&t));

    ASSERT_TRUE(sp_intern(&t, &a, "abc", 3, &id_a));
    ASSERT_TRUE(sp_intern(&t, &a, "abc", 3, &id_a2));
    ASSERT_TRUE(sp_intern(&t, &a, "abcd", 4, &id_b));
    ASSERT_TRUE(sp_intern(&t, &a, "", 0, &id_empty));
    ASSERT_EQ(id_a, id_a2);              /* même nom -> même id */
    ASSERT_TRUE(id_a != id_b);
    ASSERT_TRUE(id_b != id_empty);

    ASSERT_TRUE(sp_intern_name(&t, id_b, &bytes, &len));
    ASSERT_EQ(len, 4);
    ASSERT_TRUE(memcmp(bytes, "abcd", 4) == 0);
    ASSERT_TRUE(sp_intern_name(&t, id_empty, &bytes, &len));
    ASSERT_EQ(len, 0);
    ASSERT_TRUE(bytes[0] == '\0');

    /* id inconnu refusé, jamais d'accès hors table */
    ASSERT_FALSE(sp_intern_name(&t, 99, &bytes, &len));
    ASSERT_FALSE(sp_intern_name(&t, (uint32_t)t.count, &bytes, &len));

    /* nom de longueur absurde : len + 1 serait un dépassement size_t,
     * refusé par l'arithmétique contrôlée avant toute allocation */
    ASSERT_FALSE(sp_intern(&t, &a, "x", SIZE_MAX, &id_a));
    ASSERT_EQ(t.count, 3);

    /* préfixes distincts ne fusionnent pas */
    {
        uint32_t id_p1, id_p2;

        ASSERT_TRUE(sp_intern(&t, &a, "@x", 2, &id_p1));
        ASSERT_TRUE(sp_intern(&t, &a, "@xy", 3, &id_p2));
        ASSERT_TRUE(id_p1 != id_p2);
    }

    sp_arena_destroy(&a);
}

static void test_classes_and_objects(void)
{
    SpArena a;
    SpIntern t;
    SpClass *animal, *dog;
    SpObject *o;
    uint32_t name_id, legs_id;
    SpValue out;

    ASSERT_TRUE(sp_arena_init(&a, 1 << 18));
    ASSERT_TRUE(sp_intern_init(&t));
    ASSERT_TRUE(sp_intern(&t, &a, "Animal", 6, &name_id));
    ASSERT_TRUE(sp_intern(&t, &a, "Dog", 3, &legs_id));

    animal = sp_class_new(&a, name_id, NULL);
    ASSERT_TRUE(animal != NULL);
    dog = sp_class_new(&a, legs_id, animal); /* hérite d'Animal */
    ASSERT_TRUE(dog != NULL && dog->super == animal);

    o = sp_object_new(&a, dog);
    ASSERT_TRUE(o != NULL && o->klass == dog);

    /* ivar absente : nil, sans échec */
    ASSERT_TRUE(sp_object_get_ivar(o, legs_id, &out));
    ASSERT_TRUE(sp_value_equal(out, sp_value_nil()));

    /* écriture puis relecture */
    ASSERT_TRUE(sp_object_set_ivar(&a, o, legs_id, sp_value_int(4)));
    ASSERT_TRUE(sp_object_get_ivar(o, legs_id, &out));
    ASSERT_TRUE(sp_value_equal(out, sp_value_int(4)));

    /* réécriture : même slot, pas de croissance */
    ASSERT_TRUE(sp_object_set_ivar(&a, o, legs_id, sp_value_int(5)));
    ASSERT_EQ(o->ivar_count, 1);
    ASSERT_TRUE(sp_object_get_ivar(o, legs_id, &out));
    ASSERT_TRUE(sp_value_equal(out, sp_value_int(5)));

    /* deuxième ivar : slots indépendants */
    ASSERT_TRUE(sp_intern(&t, &a, "@name", 5, &name_id));
    ASSERT_TRUE(sp_object_set_ivar(&a, o, name_id,
                                   sp_value_int(0)));
    ASSERT_EQ(o->ivar_count, 2);
    ASSERT_TRUE(sp_object_get_ivar(o, legs_id, &out));
    ASSERT_TRUE(sp_value_equal(out, sp_value_int(5)));

    /* beaucoup d'ivars : croissance contrôlée, tous relisibles */
    {
        SpObject *big = sp_object_new(&a, dog);
        uint32_t id;
        size_t i;
        char label[16];

        ASSERT_TRUE(big != NULL);
        for (i = 0; i < 100; i++) {
            int n = snprintf(label, sizeof(label), "@f%zu", i);

            ASSERT_TRUE(n > 0 && (size_t)n < sizeof(label));
            ASSERT_TRUE(sp_intern(&t, &a, label, (size_t)n, &id));
            ASSERT_TRUE(sp_object_set_ivar(&a, big, id,
                                           sp_value_int((int64_t)i)));
        }
        ASSERT_EQ(big->ivar_count, 100);
        for (i = 0; i < 100; i++) {
            int n = snprintf(label, sizeof(label), "@f%zu", i);

            ASSERT_TRUE(n > 0 && (size_t)n < sizeof(label));
            ASSERT_TRUE(sp_intern(&t, &a, label, (size_t)n, &id));
            ASSERT_TRUE(sp_object_get_ivar(big, id, &out));
            ASSERT_TRUE(sp_value_equal(out, sp_value_int((int64_t)i)));
        }
    }

    sp_arena_destroy(&a);
}

static void test_arena_pressure(void)
{
    SpArena a;
    SpArray *arr;
    size_t pushed = 0;

    /* budget minuscule : push finit par échouer proprement */
    ASSERT_TRUE(sp_arena_init(&a, 512));
    arr = sp_array_new(&a);
    ASSERT_TRUE(arr != NULL);
    if (arr == NULL) {
        sp_arena_destroy(&a);
        return;
    }
    while (pushed < 100000 && sp_array_push(&a, arr, sp_value_int(1))) {
        pushed++;
    }
    ASSERT_TRUE(pushed > 0 && pushed < 100000); /* échec contrôlé */
    ASSERT_TRUE(arr->len == pushed);            /* cohérence interne */
    sp_arena_test_arm(1);                       /* hook : OOM au prochain alloc */
    ASSERT_FALSE(sp_array_push(&a, arr, sp_value_int(2)));
    ASSERT_EQ(arr->len, pushed);                /* inchangé après échec */
    sp_arena_destroy(&a);
}

int main(void)
{
    SP_TEST_BEGIN_RUN("object_test");
    test_zero_init();
    test_string_growth();
    test_string_equality();
    test_array_push_pop_index();
    test_intern();
    test_classes_and_objects();
    test_arena_pressure();
    SP_TEST_END_RUN();
}
