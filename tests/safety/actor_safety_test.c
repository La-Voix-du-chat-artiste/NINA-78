/* actor_safety_test.c — sûreté de la feature Actor (CP-21) : OOM
 * injecté sur la mailbox et la deep-copy, mailbox pleine, registre
 * plein, crash isolé. Aucun crash C, aucune fuite (LSan). */
#include "test.h"

#include <stdio.h>
#include <string.h>

#include "actor.h"
#include "scheduler.h"

int sp_test_failures = 0;

static bool noop_step(SpActorSystem *sys, SpActor *actor, SpValue msg)
{
    (void)sys;
    (void)actor;
    (void)msg;
    return true;
}

static void test_mailbox_full_and_oom(void)
{
    SpVm sup;
    SpActorSystem sys;
    SpActor *a;
    size_t i;

    ASSERT_TRUE(sp_vm_init(&sup, NULL, "sup.rb"));
    ASSERT_TRUE(sp_actor_system_init(&sys, &sup));
    a = sp_actor_spawn(&sys, NULL, "a.rb", "C", "run");
    ASSERT_TRUE(a != NULL);
    /* retire le message « start » pour contrôler le remplissage */
    ASSERT_TRUE(sp_mailbox_pop(&a->mailbox, &(SpValue){0}));

    /* remplir jusqu'au plafond : SP_MAILBOX_CAP pushes réussissent */
    for (i = 0; i < SP_MAILBOX_CAP; i++) {
        ASSERT_TRUE(sp_mailbox_push(&a->mailbox, sp_value_int((int64_t)i)));
    }
    ASSERT_TRUE(sp_mailbox_is_full(&a->mailbox));
    ASSERT_FALSE(sp_mailbox_push(&a->mailbox, sp_value_int(1)));

    /* OOM injecté : plus aucune allocation ne réussit */
    sp_arena_test_arm(1);
    ASSERT_FALSE(sp_mailbox_push(&a->mailbox, sp_value_int(1)));
    sp_arena_test_arm(0);

    sp_actor_system_destroy(&sys);
    sp_vm_destroy(&sup);
}

static void test_deep_copy_oom_midway(void)
{
    SpArena src, dst;
    SpArray *arr;
    SpValue out;
    size_t i;

    ASSERT_TRUE(sp_arena_init(&src, 1 << 16));
    ASSERT_TRUE(sp_arena_init(&dst, 1 << 16));
    arr = sp_array_new(&src);
    ASSERT_TRUE(arr != NULL);
    for (i = 0; i < 100; i++) {
        ASSERT_TRUE(sp_array_push(&src, arr, sp_value_int((int64_t)i)));
    }
    /* OOM pendant la copie : échec propre, out inchangé */
    sp_arena_test_arm(3);
    out = sp_value_int(999);
    ASSERT_EQ(sp_value_deep_copy(&dst, sp_value_array(arr), 0, &out),
              SP_COPY_OOM);
    ASSERT_EQ(out.tag, SP_VAL_INT);
    sp_arena_test_arm(0);
    /* sans OOM la copie réussit */
    ASSERT_EQ(sp_value_deep_copy(&dst, sp_value_array(arr), 0, &out),
              SP_COPY_OK);

    sp_arena_destroy(&src);
    sp_arena_destroy(&dst);
}

static void test_registry_full_and_crash(void)
{
    SpVm sup;
    SpActorSystem sys;
    size_t i;

    ASSERT_TRUE(sp_vm_init(&sup, NULL, "sup.rb"));
    ASSERT_TRUE(sp_actor_system_init(&sys, &sup));
    for (i = 0; i < SP_ACTOR_MAX; i++) {
        ASSERT_TRUE(sp_actor_spawn(&sys, NULL, "a.rb", "C", "run") != NULL);
    }
    ASSERT_TRUE(sp_actor_spawn(&sys, NULL, "a.rb", "C", "run") == NULL);

    /* crash du premier acteur : les autres restent RUNNING */
    {
        SpActor *first = sp_registry_get(&sys.reg, 1);
        ASSERT_TRUE(first != NULL);
        sp_vm_set_error(&first->vm, SP_ERR_LIMIT, 1, 1, "limite");
        sp_actor_crash(&sys, first, SP_ERR_LIMIT);
        ASSERT_EQ(first->state, SP_ACTOR_DEAD);
        ASSERT_EQ(sp_registry_count(&sys.reg), SP_ACTOR_MAX - 1);
        ASSERT_TRUE(sp_registry_get(&sys.reg, 2) != NULL);
        ASSERT_EQ(sp_registry_get(&sys.reg, 2)->state, SP_ACTOR_RUNNING);
    }
    /* scheduler avec tous les acteurs restants : pas de crash C */
    ASSERT_TRUE(sp_scheduler_run(&sys, noop_step) == SP_SCHED_CRASH);
    ASSERT_EQ(sys.first_crash, SP_ERR_LIMIT);

    sp_actor_system_destroy(&sys);
    sp_vm_destroy(&sup);
}

/* CP-26 — acteurs-bloc : pool plein avec spawn_block, pas de message
 * « start », crash isolé d'un acteur-bloc, destroy idempotent. */
static void test_block_actors(void)
{
    SpVm sup;
    SpActorSystem sys;
    size_t i;

    ASSERT_TRUE(sp_vm_init(&sup, NULL, "sup.rb"));
    ASSERT_TRUE(sp_actor_system_init(&sys, &sup));
    for (i = 0; i < SP_ACTOR_MAX; i++) {
        SpActor *a = sp_actor_spawn_block(&sys, NULL, "a.rb", 7);

        ASSERT_TRUE(a != NULL);
        ASSERT_EQ(a->block_node, 7);
        /* pas de message « start » dans un acteur-bloc */
        ASSERT_TRUE(sp_mailbox_is_empty(&a->mailbox));
    }
    ASSERT_TRUE(sp_actor_spawn_block(&sys, NULL, "a.rb", 7) == NULL);

    /* crash du premier acteur-bloc : les autres restent RUNNING */
    {
        SpActor *first = sp_registry_get(&sys.reg, 1);

        ASSERT_TRUE(first != NULL);
        sp_vm_set_error(&first->vm, SP_ERR_DIVIDE_BY_ZERO, 1, 1, "zero");
        sp_actor_crash(&sys, first, SP_ERR_DIVIDE_BY_ZERO);
        ASSERT_EQ(first->state, SP_ACTOR_DEAD);
        ASSERT_EQ(sp_registry_count(&sys.reg), SP_ACTOR_MAX - 1);
        ASSERT_TRUE(sp_registry_get(&sys.reg, 2) != NULL);
        ASSERT_EQ(sp_registry_get(&sys.reg, 2)->state, SP_ACTOR_RUNNING);
    }
    ASSERT_TRUE(sp_scheduler_run(&sys, noop_step) == SP_SCHED_CRASH);
    ASSERT_EQ(sys.first_crash, SP_ERR_DIVIDE_BY_ZERO);

    sp_actor_system_destroy(&sys);
    sp_vm_destroy(&sup);
}

int main(void)
{
    test_mailbox_full_and_oom();
    test_deep_copy_oom_midway();
    test_registry_full_and_crash();
    test_block_actors();
    if (sp_test_failures == 0) {
        printf("safety_actor : TOUT OK\n");
        return 0;
    }
    printf("safety_actor : %d ECHEC(s)\n", sp_test_failures);
    return 1;
}
