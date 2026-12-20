/* arena_test.c — tests unitaires CP-03 : alignement, zéro-init, plafond,
 * compteurs, hook alloc_fail_at, destruction idempotente.
 */
#include "test.h"

#include <stdint.h>
#include <stdlib.h>

#include "arena.h"
#include "config.h"
#include "vm.h"

int sp_test_failures = 0;

static void test_init_basic(void)
{
    SpArena a;

    ASSERT_TRUE(sp_arena_init(&a, 1024));
    ASSERT_EQ(sp_arena_used_bytes(&a), 0);
    ASSERT_EQ(sp_arena_budget(&a), 1024);
    ASSERT_EQ(sp_arena_alloc_count(&a), 0);
    sp_arena_destroy(&a);
    sp_arena_destroy(&a); /* idempotence */

    /* budget nul refusé ; pointeurs NULL refusés */
    ASSERT_FALSE(sp_arena_init(&a, 0));
    ASSERT_FALSE(sp_arena_init(NULL, 1024));
    ASSERT_EQ(sp_arena_alloc(NULL, 8) == NULL, 1);
    sp_arena_destroy(NULL);
}

static void test_zero_and_alignment(void)
{
    SpArena a;
    unsigned char *p;
    int *nums;
    size_t i;

    ASSERT_TRUE(sp_arena_init(&a, 4096));
    p = sp_arena_alloc(&a, 100);
    ASSERT_TRUE(p != NULL);
    for (i = 0; i < 100; i++) {
        if (p[i] != 0) {
            printf("ECHEC : octet %zu non nul apres alloc\n", i);
            sp_test_failures++;
            break;
        }
    }
    /* alignement max_align_t */
    ASSERT_TRUE(((uintptr_t)p % sizeof(max_align_t)) == 0);

    nums = sp_arena_alloc_array(&a, 10, sizeof(int));
    ASSERT_TRUE(nums != NULL);
    for (i = 0; i < 10; i++) {
        ASSERT_EQ(nums[i], 0);
        nums[i] = (int)i;
    }
    ASSERT_TRUE(((uintptr_t)nums % sizeof(max_align_t)) == 0);

    /* n == 0 : pointeur valide, compte comme allocation */
    ASSERT_TRUE(sp_arena_alloc(&a, 0) != NULL);

    /* sensibilité alignement : une taille non alignée ne doit pas
     * désaligner l'allocation suivante */
    {
        void *after_odd;

        ASSERT_TRUE(sp_arena_alloc(&a, 5) != NULL);
        after_odd = sp_arena_alloc(&a, 8);
        ASSERT_TRUE(after_odd != NULL);
        ASSERT_TRUE(((uintptr_t)after_odd % sizeof(max_align_t)) == 0);
    }
    sp_arena_destroy(&a);
}

static void test_budget(void)
{
    SpArena a;
    void *p;

    ASSERT_TRUE(sp_arena_init(&a, 64));
    p = sp_arena_alloc(&a, 64);
    ASSERT_TRUE(p != NULL); /* le budget exact passe */
    ASSERT_EQ(sp_arena_used_bytes(&a), 64);
    ASSERT_TRUE(sp_arena_alloc(&a, 1) == NULL); /* plus rien */
    ASSERT_EQ(sp_arena_used_bytes(&a), 64);
    sp_arena_destroy(&a);

    /* demande au-delà du budget dès le départ */
    ASSERT_TRUE(sp_arena_init(&a, 16));
    ASSERT_TRUE(sp_arena_alloc(&a, 17) == NULL);
    ASSERT_EQ(sp_arena_used_bytes(&a), 0);
    ASSERT_EQ(sp_arena_alloc_count(&a), 0);
    /* après l'échec, l'arène reste utilisable */
    p = sp_arena_alloc(&a, 8);
    ASSERT_TRUE(p != NULL);
    sp_arena_destroy(&a);

    /* multiplication contrôlée : count * size qui déborde */
    ASSERT_TRUE(sp_arena_init(&a, 1024));
    ASSERT_TRUE(sp_arena_alloc_array(&a, SIZE_MAX / 2 + 1, 2) == NULL);
    ASSERT_TRUE(sp_arena_alloc_array(&a, SIZE_MAX, SIZE_MAX) == NULL);
    ASSERT_EQ(sp_arena_used_bytes(&a), 0);
    sp_arena_destroy(&a);
}

static void test_multi_block(void)
{
    SpArena a;
    unsigned char *first;
    unsigned char *big;
    size_t i;

    /* plus grand qu'un bloc de 64 KiB : force plusieurs blocs */
    ASSERT_TRUE(sp_arena_init(&a, (size_t)256 * 1024));
    first = sp_arena_alloc(&a, 8);
    ASSERT_TRUE(first != NULL);
    big = sp_arena_alloc(&a, (size_t)200 * 1024);
    ASSERT_TRUE(big != NULL);
    for (i = 0; i < (size_t)200 * 1024; i += 4096) {
        ASSERT_EQ(big[i], 0);
    }
    ASSERT_TRUE(sp_arena_used_bytes(&a) >= (size_t)200 * 1024 + 8);
    ASSERT_TRUE(sp_arena_alloc_count(&a) >= 2);
    sp_arena_destroy(&a);
}

static void test_fail_hook(void)
{
    SpArena a;
    void *p;

    /* la tentative suivante échoue, sans effet de bord */
    ASSERT_TRUE(sp_arena_init(&a, 4096));
    p = sp_arena_alloc(&a, 8);
    ASSERT_TRUE(p != NULL);
    sp_arena_test_arm(1);
    ASSERT_TRUE(sp_arena_alloc(&a, 8) == NULL);
    /* désarmé après déclenchement : l'allocation suivante réussit */
    ASSERT_EQ(sp_arena_alloc_count(&a), 1);
    ASSERT_EQ(sp_arena_used_bytes(&a), 8);
    /* l'arène reste utilisable après l'échec injecté */
    p = sp_arena_alloc(&a, 8);
    ASSERT_TRUE(p != NULL);
    sp_arena_destroy(&a);
}

static void test_vm_lifecycle(void)
{
    SpVm vm;
    SpVmOptions opts = {0};

    opts.contracts = SP_CONTRACTS_ALL;
    opts.heap_bytes = 1024;
    opts.max_call_depth = 8;
    opts.max_steps = 0;
    opts.dump_ast = false;

    ASSERT_TRUE(sp_vm_init(&vm, &opts, "test.rb"));
    ASSERT_TRUE(sp_vm_ok(&vm));
    ASSERT_EQ(sp_arena_budget(&vm.arena), 1024);
    sp_vm_destroy(&vm);
    sp_vm_destroy(&vm); /* double destroy : LSan doit rester silencieux */

    /* options invalides */
    opts.heap_bytes = 0;
    ASSERT_FALSE(sp_vm_init(&vm, &opts, "test.rb"));
    opts.heap_bytes = 1024;
    opts.max_call_depth = 0;
    ASSERT_FALSE(sp_vm_init(&vm, &opts, "test.rb"));
}

int main(void)
{
    SP_TEST_BEGIN_RUN("arena_test");
    test_init_basic();
    test_zero_and_alignment();
    test_budget();
    test_multi_block();
    test_fail_hook();
    test_vm_lifecycle();
    SP_TEST_END_RUN();
}
