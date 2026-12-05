/* actor_test.c — tests unitaires CP-17 : spawn/destroy, VM+arène privées
 * par acteur, crash isolé avec notification superviseur. */
#include "test.h"

#include <stdio.h>

#include "actor.h"

int sp_test_failures = 0;

static void test_spawn_destroy(void)
{
    SpVm sup;
    SpActorSystem sys;
    SpActor *a, *b;

    ASSERT_TRUE(sp_vm_init(&sup, NULL, "sup.rb"));
    ASSERT_TRUE(sp_actor_system_init(&sys, &sup));
    ASSERT_EQ(sp_registry_count(&sys.reg), 0);

    a = sp_actor_spawn(&sys, NULL, "a.rb", "C", "run");
    b = sp_actor_spawn(&sys, NULL, "b.rb", "C", "run");
    ASSERT_TRUE(a != NULL);
    ASSERT_TRUE(b != NULL);
    ASSERT_TRUE(a != b);
    ASSERT_TRUE(a->id != SP_ACTOR_ID_NONE);
    ASSERT_TRUE(b->id != a->id);
    ASSERT_EQ(a->state, SP_ACTOR_RUNNING);
    ASSERT_EQ(sp_registry_count(&sys.reg), 2);
    ASSERT_TRUE(sp_registry_get(&sys.reg, a->id) == a);

    /* arènes privées : allouer dans l'acteur ne touche pas le superviseur */
    {
        size_t before = sp_arena_used_bytes(&sup.arena);
        ASSERT_TRUE(sp_arena_alloc(&a->vm.arena, 128) != NULL);
        ASSERT_EQ(sp_arena_used_bytes(&sup.arena), before);
    }

    sp_actor_destroy(&sys, a);
    ASSERT_EQ(a->state, SP_ACTOR_DEAD);
    ASSERT_EQ(sp_registry_count(&sys.reg), 1);
    ASSERT_TRUE(sp_registry_get(&sys.reg, a->id) == NULL);
    sp_actor_destroy(&sys, a); /* idempotent */
    sp_actor_destroy(&sys, NULL); /* sûr */
    ASSERT_EQ(sp_registry_count(&sys.reg), 1);

    sp_actor_system_destroy(&sys);
    ASSERT_EQ(sp_registry_count(&sys.reg), 0);
    sp_vm_destroy(&sup);
}

static void test_spawn_limit(void)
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
    ASSERT_EQ(sp_registry_count(&sys.reg), SP_ACTOR_MAX);
    sp_actor_system_destroy(&sys);
    sp_vm_destroy(&sup);
}

static void test_crash_isolated(void)
{
    SpVm sup;
    SpActorSystem sys;
    SpActor *a, *b;
    SpValue note;
    int64_t code;

    ASSERT_TRUE(sp_vm_init(&sup, NULL, "sup.rb"));
    ASSERT_TRUE(sp_actor_system_init(&sys, &sup));
    a = sp_actor_spawn(&sys, NULL, "a.rb", "C", "run");
    b = sp_actor_spawn(&sys, NULL, "b.rb", "C", "run");
    ASSERT_TRUE(a != NULL && b != NULL);

    sp_vm_set_error(&a->vm, SP_ERR_DIVIDE_BY_ZERO, 3, 5, "division par zero");
    sp_actor_crash(&sys, a, SP_ERR_DIVIDE_BY_ZERO);

    /* crash isolé : a DEAD, b toujours RUNNING, premier crash enregistré */
    ASSERT_EQ(a->state, SP_ACTOR_DEAD);
    ASSERT_EQ(b->state, SP_ACTOR_RUNNING);
    ASSERT_TRUE(sys.has_crash);
    ASSERT_EQ(sys.first_crash, SP_ERR_DIVIDE_BY_ZERO);
    ASSERT_TRUE(a->crash_diag.has_error);
    ASSERT_EQ(a->crash_diag.code, SP_ERR_DIVIDE_BY_ZERO);
    ASSERT_STREQ(a->crash_diag.msg, "division par zero");

    /* notification déposée dans la mailbox du superviseur */
    ASSERT_TRUE(sp_mailbox_pop(&sys.supervisor, &note));
    ASSERT_TRUE(sp_value_as_int(note, &code));
    ASSERT_EQ(code, SP_ERR_DIVIDE_BY_ZERO);

    /* second crash : first_crash inchangé */
    sp_actor_crash(&sys, b, SP_ERR_LIMIT);
    ASSERT_EQ(sys.first_crash, SP_ERR_DIVIDE_BY_ZERO);
    ASSERT_EQ(sp_registry_count(&sys.reg), 0);

    sp_actor_crash(&sys, a, SP_ERR_LIMIT); /* DEAD : no-op sûr */
    sp_actor_system_destroy(&sys);
    sp_vm_destroy(&sup);
}

/* CP-26 — acteur-bloc : spawn avec noeud de bloc, pas de message
 * « start », handle enregistré, destroy idempotent. */
static void test_spawn_block(void)
{
    SpVm sup;
    SpActorSystem sys;
    SpActor *a;

    ASSERT_TRUE(sp_vm_init(&sup, NULL, "sup.rb"));
    ASSERT_TRUE(sp_actor_system_init(&sys, &sup));
    a = sp_actor_spawn_block(&sys, NULL, "a.rb", 42);
    ASSERT_TRUE(a != NULL);
    ASSERT_EQ(a->block_node, 42);
    ASSERT_EQ(a->state, SP_ACTOR_RUNNING);
    ASSERT_TRUE(a->class_name[0] == '\0');
    ASSERT_TRUE(a->method_name[0] == '\0');
    /* pas de message « start » : le premier push est le message de
     * travail (déposé par Array#each) */
    ASSERT_TRUE(sp_mailbox_is_empty(&a->mailbox));
    ASSERT_TRUE(sp_registry_get(&sys.reg, a->id) == a);
    /* SP_NODE_INVALID refusé */
    ASSERT_TRUE(sp_actor_spawn_block(&sys, NULL, "a.rb",
                                     SP_NODE_INVALID) == NULL);
    /* le mode méthode reste intact : message « start » présent */
    {
        SpActor *m = sp_actor_spawn(&sys, NULL, "a.rb", "C", "run");

        ASSERT_TRUE(m != NULL);
        ASSERT_EQ(m->block_node, SP_NODE_INVALID);
        ASSERT_EQ(sp_mailbox_len(&m->mailbox), 1);
        sp_actor_destroy(&sys, m);
    }
    sp_actor_destroy(&sys, a);
    ASSERT_EQ(a->state, SP_ACTOR_DEAD);
    sp_actor_destroy(&sys, a); /* idempotent */
    sp_actor_system_destroy(&sys);
    sp_vm_destroy(&sup);
}

int main(void)
{
    test_spawn_destroy();
    test_spawn_limit();
    test_crash_isolated();
    test_spawn_block();
    if (sp_test_failures == 0) {
        printf("actor_test : TOUT OK\n");
        return 0;
    }
    printf("actor_test : %d ECHEC(s)\n", sp_test_failures);
    return 1;
}
