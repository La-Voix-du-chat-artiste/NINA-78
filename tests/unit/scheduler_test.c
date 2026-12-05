/* scheduler_test.c — tests unitaires CP-19 : ordonnancement coopératif
 * déterministe, crash isolé, limites. */
#include "test.h"

#include <stdio.h>

#include "scheduler.h"

int sp_test_failures = 0;

/* Enregistre l'ordre d'exécution des pas : id acteur + valeur message. */
static SpActorId g_order_ids[64];
static int64_t g_order_vals[64];
static size_t g_order_len;

static bool recording_step(SpActorSystem *sys, SpActor *actor, SpValue msg)
{
    int64_t v = 0;

    (void)sys;
    /* Simule une méthode qui consomme tous ses messages : le scheduler
     * dépile le déclencheur, le pas draine le reste de la mailbox. */
    do {
        if (g_order_len < 64) {
            g_order_ids[g_order_len] = actor->id;
            (void)sp_value_as_int(msg, &v);
            g_order_vals[g_order_len] = v;
            g_order_len++;
        }
    } while (sp_mailbox_pop(&actor->mailbox, &msg));
    return true; /* méthode terminée : le scheduler détruit l'acteur */
}

static bool crash_on_seven(SpActorSystem *sys, SpActor *actor, SpValue msg)
{
    int64_t v = 0;

    (void)sys;
    (void)sp_value_as_int(msg, &v);
    if (g_order_len < 64) {
        g_order_ids[g_order_len] = actor->id;
        g_order_vals[g_order_len] = v;
        g_order_len++;
    }
    if (v == 7) {
        sp_vm_set_error(&actor->vm, SP_ERR_DIVIDE_BY_ZERO, 1, 1, "boom");
        return false;
    }
    /* draine le reste de la mailbox sans enregistrer */
    while (sp_mailbox_pop(&actor->mailbox, &msg)) {
        (void)sp_value_as_int(msg, &v);
        if (v == 7) {
            sp_vm_set_error(&actor->vm, SP_ERR_DIVIDE_BY_ZERO, 1, 1, "boom");
            return false;
        }
    }
    return true;
}

static void test_round_robin_order(void)
{
    SpVm sup;
    SpActorSystem sys;
    SpActor *a, *b;

    ASSERT_TRUE(sp_vm_init(&sup, NULL, "sup.rb"));
    ASSERT_TRUE(sp_actor_system_init(&sys, &sup));
    a = sp_actor_spawn(&sys, NULL, "a.rb", "C", "run");
    b = sp_actor_spawn(&sys, NULL, "b.rb", "C", "run");
    ASSERT_TRUE(a != NULL && b != NULL);

    /* spawn dépose un message « start » (0) ; a: 0,1,2 ; b: 0,10
     * -> un pas par acteur, par id croissant : a draine 0,1,2 puis b 0,10 */
    ASSERT_TRUE(sp_mailbox_push(&a->mailbox, sp_value_int(1)));
    ASSERT_TRUE(sp_mailbox_push(&a->mailbox, sp_value_int(2)));
    ASSERT_TRUE(sp_mailbox_push(&b->mailbox, sp_value_int(10)));

    {
        SpActorId id_a = a->id, id_b = b->id; /* ids remis à 0 au destroy */
        g_order_len = 0;
        ASSERT_EQ(sp_scheduler_run(&sys, recording_step), SP_SCHED_OK);
        ASSERT_EQ(g_order_len, 5);
        ASSERT_EQ(g_order_ids[0], id_a);
        ASSERT_EQ(g_order_vals[0], 0);
        ASSERT_EQ(g_order_ids[1], id_a);
        ASSERT_EQ(g_order_vals[1], 1);
        ASSERT_EQ(g_order_ids[2], id_a);
        ASSERT_EQ(g_order_vals[2], 2);
        ASSERT_EQ(g_order_ids[3], id_b);
        ASSERT_EQ(g_order_vals[3], 0);
        ASSERT_EQ(g_order_ids[4], id_b);
        ASSERT_EQ(g_order_vals[4], 10);
    }

    sp_actor_system_destroy(&sys);
    sp_vm_destroy(&sup);
}

static void test_crash_isolation(void)
{
    SpVm sup;
    SpActorSystem sys;
    SpActor *a, *b;

    ASSERT_TRUE(sp_vm_init(&sup, NULL, "sup.rb"));
    ASSERT_TRUE(sp_actor_system_init(&sys, &sup));
    a = sp_actor_spawn(&sys, NULL, "a.rb", "C", "run");
    b = sp_actor_spawn(&sys, NULL, "b.rb", "C", "run");
    ASSERT_TRUE(sp_mailbox_push(&a->mailbox, sp_value_int(7)));  /* crash */
    ASSERT_TRUE(sp_mailbox_push(&b->mailbox, sp_value_int(10))); /* continue */

    {
        SpActorId id_a = a->id, id_b = b->id; /* ids remis à 0 au destroy */
        g_order_len = 0;
        ASSERT_EQ(sp_scheduler_run(&sys, crash_on_seven), SP_SCHED_CRASH);
        ASSERT_TRUE(sys.has_crash);
        ASSERT_EQ(sys.first_crash, SP_ERR_DIVIDE_BY_ZERO);
        ASSERT_EQ(a->state, SP_ACTOR_DEAD);
        /* a: start(0) enregistré, puis 7 drainé -> crash ; b: start(0),
         * puis 10 drainé silencieux -> OK. b a bien tout consommé. */
        ASSERT_EQ(g_order_len, 2);
        ASSERT_EQ(g_order_ids[0], id_a);
        ASSERT_EQ(g_order_vals[0], 0);
        ASSERT_EQ(g_order_ids[1], id_b);
        ASSERT_TRUE(sp_mailbox_is_empty(&b->mailbox));
    }

    sp_actor_system_destroy(&sys);
    sp_vm_destroy(&sup);
}

static void test_blocked_actor_limit(void)
{
    SpVm sup;
    SpActorSystem sys;
    SpActor *a;

    ASSERT_TRUE(sp_vm_init(&sup, NULL, "sup.rb"));
    ASSERT_TRUE(sp_actor_system_init(&sys, &sup));
    a = sp_actor_spawn(&sys, NULL, "a.rb", "C", "run");
    ASSERT_TRUE(a != NULL);
    /* retire le message « start » : aucun message -> acteur bloqué en
     * fin de run -> SP_SCHED_LIMIT */
    ASSERT_TRUE(sp_mailbox_pop(&a->mailbox, &(SpValue){0}));
    ASSERT_EQ(sp_scheduler_run(&sys, recording_step), SP_SCHED_LIMIT);
    ASSERT_EQ(a->state, SP_ACTOR_RUNNING);

    sp_actor_system_destroy(&sys);
    sp_vm_destroy(&sup);
}

static void test_null_safety(void)
{
    ASSERT_EQ(sp_scheduler_run(NULL, recording_step), SP_SCHED_LIMIT);
}

int main(void)
{
    test_round_robin_order();
    test_crash_isolation();
    test_blocked_actor_limit();
    test_null_safety();
    if (sp_test_failures == 0) {
        printf("scheduler_test : TOUT OK\n");
        return 0;
    }
    printf("scheduler_test : %d ECHEC(s)\n", sp_test_failures);
    return 1;
}
