#include "test.h"

#include "bytes.h"
#include "value.h"

int sp_test_failures = 0;

static void test_zero_and_fixed_buffer(void)
{
    SpArena arena;
    SpBytes *bytes;
    uint8_t value = 99;

    ASSERT_TRUE(sp_arena_init(&arena, 4096));
    bytes = sp_bytes_new(&arena, 0);
    ASSERT_TRUE(bytes != NULL);
    ASSERT_EQ(sp_bytes_length(bytes), 0);
    ASSERT_TRUE(sp_bytes_data(bytes) == NULL);
    ASSERT_EQ(sp_bytes_get(bytes, 0, &value), SP_INDEX_OUT_OF_BOUNDS);
    ASSERT_EQ(sp_bytes_set(bytes, 0, 1), SP_INDEX_OUT_OF_BOUNDS);
    sp_arena_destroy(&arena);

    ASSERT_TRUE(sp_arena_init(&arena, 4096));
    bytes = sp_bytes_new(&arena, 4);
    ASSERT_TRUE(bytes != NULL);
    ASSERT_EQ(sp_bytes_length(bytes), 4);
    ASSERT_TRUE(sp_bytes_data(bytes) != NULL);
    ASSERT_EQ(sp_bytes_get(bytes, 0, &value), SP_INDEX_OK);
    ASSERT_EQ(value, 0);
    ASSERT_EQ(sp_bytes_set(bytes, 0, 65), SP_INDEX_OK);
    ASSERT_EQ(sp_bytes_set(bytes, -1, 66), SP_INDEX_OK);
    ASSERT_EQ(sp_bytes_get(bytes, 0, &value), SP_INDEX_OK);
    ASSERT_EQ(value, 65);
    ASSERT_EQ(sp_bytes_get(bytes, -1, &value), SP_INDEX_OK);
    ASSERT_EQ(value, 66);
    ASSERT_EQ(sp_bytes_get(bytes, 4, &value), SP_INDEX_OUT_OF_BOUNDS);
    ASSERT_EQ(value, 66);
    ASSERT_EQ(sp_bytes_set(bytes, 4, 1), SP_INDEX_OUT_OF_BOUNDS);
    ASSERT_EQ(sp_bytes_get(bytes, -5, &value), SP_INDEX_OUT_OF_BOUNDS);
    ASSERT_EQ(sp_bytes_new(&arena, SP_MAX_BYTES_LEN + 1), NULL);
    sp_arena_destroy(&arena);
}

static void test_value_semantics_and_oom(void)
{
    SpArena a;
    SpArena b;
    SpBytes *bytes;
    SpBytes *other;
    SpValue source;
    SpValue copy;

    ASSERT_TRUE(sp_arena_init(&a, 4096));
    ASSERT_TRUE(sp_arena_init(&b, 4096));
    bytes = sp_bytes_new(&a, 2);
    other = sp_bytes_new(&a, 2);
    ASSERT_TRUE(bytes != NULL && other != NULL);
    source = sp_value_bytes(bytes);
    ASSERT_TRUE(sp_value_equal(source, source));
    ASSERT_FALSE(sp_value_equal(source, sp_value_bytes(other)));
    copy = sp_value_int(77);
    ASSERT_EQ(sp_value_deep_copy(&b, source, 0, &copy),
              SP_COPY_UNSUPPORTED);
    ASSERT_EQ(copy.tag, SP_VAL_INT);
    ASSERT_EQ(copy.as.integer, 77);
    sp_arena_destroy(&a);
    sp_arena_destroy(&b);

    ASSERT_TRUE(sp_arena_init(&a, 32));
    sp_arena_test_arm(1);
    ASSERT_TRUE(sp_bytes_new(&a, 8) == NULL);
    sp_arena_test_arm(0);
    sp_arena_destroy(&a);

    /* The structure and payload are separate allocations: fail the second
     * one too and verify that no partial Bytes value is returned. */
    ASSERT_TRUE(sp_arena_init(&a, 4096));
    sp_arena_test_arm(2);
    ASSERT_TRUE(sp_bytes_new(&a, 8) == NULL);
    sp_arena_test_arm(0);
    sp_arena_destroy(&a);

    /* Older persisted/native tag numbers must remain stable. */
    ASSERT_EQ(SP_VAL_OBJECT, 11);
    ASSERT_EQ(SP_VAL_CLASS, 12);
    ASSERT_EQ(SP_VAL_BLOCK, 13);
    ASSERT_EQ(SP_VAL_BYTES, 14);
    ASSERT_EQ(SP_VAL_GFX_SESSION, 15);
}

int main(void)
{
    SP_TEST_BEGIN_RUN("bytes_test");
    test_zero_and_fixed_buffer();
    test_value_semantics_and_oom();
    SP_TEST_END_RUN();
}
