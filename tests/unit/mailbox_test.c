/* mailbox_test.c — tests unitaires CP-16 : mailbox FIFO bornée et
 * registre des acteurs (allocation arène uniquement). */
#include "test.h"

#include <stdio.h>
#include <string.h>

#include "mailbox.h"
#include "vm.h"

int sp_test_failures = 0;

static void test_mailbox_fifo(void)
{
    SpArena a;
    SpMailbox mb;
    SpValue out;
    size_t i;

    ASSERT_TRUE(sp_arena_init(&a, 4096));
    ASSERT_TRUE(sp_mailbox_init(&mb, &a, 4));
    ASSERT_EQ(sp_mailbox_cap(&mb), 4);
    ASSERT_TRUE(sp_mailbox_is_empty(&mb));
    ASSERT_FALSE(sp_mailbox_is_full(&mb));

    /* FIFO : 1, 2, 3, 4 puis plein -> push refusé */
    for (i = 1; i <= 4; i++) {
        ASSERT_TRUE(sp_mailbox_push(&mb, sp_value_int((int64_t)i)));
    }
    ASSERT_TRUE(sp_mailbox_is_full(&mb));
    ASSERT_EQ(sp_mailbox_len(&mb), 4);
    ASSERT_FALSE(sp_mailbox_push(&mb, sp_value_int(5)));

    /* pop dans l'ordre, puis vide -> pop refusé */
    for (i = 1; i <= 4; i++) {
        ASSERT_TRUE(sp_mailbox_pop(&mb, &out));
    }
    ASSERT_TRUE(sp_mailbox_is_empty(&mb));
    ASSERT_FALSE(sp_mailbox_pop(&mb, &out));

    /* réutilisation après vidage (ring buffer) */
    ASSERT_TRUE(sp_mailbox_push(&mb, sp_value_int(42)));
    ASSERT_TRUE(sp_mailbox_pop(&mb, &out));
    ASSERT_TRUE(sp_mailbox_is_empty(&mb));

    sp_mailbox_destroy(&mb);
    sp_mailbox_destroy(&mb); /* idempotent */
    sp_arena_destroy(&a);
}

static void test_mailbox_fifo_values(void)
{
    SpArena a;
    SpMailbox mb;
    SpValue out;
    int64_t v;

    ASSERT_TRUE(sp_arena_init(&a, 4096));
    ASSERT_TRUE(sp_mailbox_init(&mb, &a, 8));
    ASSERT_TRUE(sp_mailbox_push(&mb, sp_value_int(10)));
    ASSERT_TRUE(sp_mailbox_push(&mb, sp_value_int(20)));
    ASSERT_TRUE(sp_mailbox_pop(&mb, &out));
    ASSERT_TRUE(sp_value_as_int(out, &v));
    ASSERT_EQ(v, 10);
    ASSERT_TRUE(sp_mailbox_pop(&mb, &out));
    ASSERT_TRUE(sp_value_as_int(out, &v));
    ASSERT_EQ(v, 20);
    ASSERT_FALSE(sp_mailbox_pop(&mb, &out));
    sp_arena_destroy(&a);
}

static void test_mailbox_bounds(void)
{
    SpArena a;
    SpMailbox mb;

    ASSERT_TRUE(sp_arena_init(&a, 256));
    /* cap 0 ou > SP_MAILBOX_CAP refusé */
    ASSERT_FALSE(sp_mailbox_init(&mb, &a, 0));
    ASSERT_FALSE(sp_mailbox_init(&mb, &a, SP_MAILBOX_CAP + 1));
    /* OOM : budget trop juste pour le ring buffer */
    ASSERT_FALSE(sp_mailbox_init(&mb, &a, SP_MAILBOX_CAP));
    /* NULL tolérés */
    ASSERT_FALSE(sp_mailbox_init(NULL, &a, 4));
    ASSERT_FALSE(sp_mailbox_init(&mb, NULL, 4));
    sp_mailbox_destroy(NULL);
    ASSERT_TRUE(sp_mailbox_is_empty(NULL));
    ASSERT_EQ(sp_mailbox_len(NULL), 0);
    ASSERT_EQ(sp_mailbox_cap(NULL), 0);
    ASSERT_FALSE(sp_mailbox_push(NULL, sp_value_int(1)));
    ASSERT_FALSE(sp_mailbox_pop(NULL, NULL));
    sp_arena_destroy(&a);
}

static void test_registry(void)
{
    SpRegistry r;
    SpActor *a = (SpActor *)0x1; /* opaque ici : le registre ne déréférence pas */
    SpActor *b = (SpActor *)0x2;
    SpActorId id_a, id_b;
    size_t i;

    sp_registry_init(&r);
    ASSERT_EQ(sp_registry_count(&r), 0);
    ASSERT_TRUE(sp_registry_get(&r, 1) == NULL);

    id_a = sp_registry_add(&r, a);
    id_b = sp_registry_add(&r, b);
    ASSERT_TRUE(id_a != SP_ACTOR_ID_NONE);
    ASSERT_TRUE(id_b != SP_ACTOR_ID_NONE);
    ASSERT_TRUE(id_a != id_b);
    ASSERT_EQ(sp_registry_count(&r), 2);
    ASSERT_TRUE(sp_registry_get(&r, id_a) == a);
    ASSERT_TRUE(sp_registry_get(&r, id_b) == b);

    /* retrait puis réutilisation du slot */
    sp_registry_remove(&r, id_a);
    ASSERT_EQ(sp_registry_count(&r), 1);
    ASSERT_TRUE(sp_registry_get(&r, id_a) == NULL);
    ASSERT_TRUE(sp_registry_add(&r, a) != SP_ACTOR_ID_NONE);

    /* registre plein : SP_ACTOR_MAX acteurs -> ajout refusé */
    sp_registry_init(&r);
    for (i = 0; i < SP_ACTOR_MAX; i++) {
        ASSERT_TRUE(sp_registry_add(&r, a) != SP_ACTOR_ID_NONE);
    }
    ASSERT_EQ(sp_registry_count(&r), SP_ACTOR_MAX);
    ASSERT_TRUE(sp_registry_add(&r, b) == SP_ACTOR_ID_NONE);

    /* arguments NULL sûrs */
    ASSERT_TRUE(sp_registry_add(NULL, a) == SP_ACTOR_ID_NONE);
    ASSERT_TRUE(sp_registry_get(NULL, 1) == NULL);
    sp_registry_remove(NULL, 1);
    ASSERT_EQ(sp_registry_count(NULL), 0);
}

int main(void)
{
    test_mailbox_fifo();
    test_mailbox_fifo_values();
    test_mailbox_bounds();
    test_registry();
    if (sp_test_failures == 0) {
        printf("mailbox_test : TOUT OK\n");
        return 0;
    }
    printf("mailbox_test : %d ECHEC(s)\n", sp_test_failures);
    return 1;
}
