/* vm_test.c — tests unitaires CP-01 : parse_size, cycle de vie VM,
 * première erreur gagnante, mapping des codes de sortie. */
#include "test.h"

#include "vm.h"

int sp_test_failures = 0;

static void test_parse_size(void)
{
    size_t v = 12345;

    ASSERT_TRUE(sp_parse_size("0", &v));
    ASSERT_EQ(v, 0);
    ASSERT_TRUE(sp_parse_size("1", &v));
    ASSERT_EQ(v, 1);
    ASSERT_TRUE(sp_parse_size("67108864", &v));
    ASSERT_EQ(v, 67108864);
#if SIZE_MAX > UINT32_MAX
    ASSERT_TRUE(sp_parse_size("18446744073709551615", &v)); /* SIZE_MAX 64 bits */
    ASSERT_TRUE(v == SIZE_MAX);
#endif

    /* refus : vide, signe, espace, lettre, dépassement */
    ASSERT_FALSE(sp_parse_size("", &v));
    ASSERT_FALSE(sp_parse_size("-1", &v));
    ASSERT_FALSE(sp_parse_size("+1", &v));
    ASSERT_FALSE(sp_parse_size(" 1", &v));
    ASSERT_FALSE(sp_parse_size("1 ", &v));
    ASSERT_FALSE(sp_parse_size("abc", &v));
    ASSERT_FALSE(sp_parse_size("1x", &v));
#if SIZE_MAX > UINT32_MAX
    ASSERT_FALSE(sp_parse_size("18446744073709551616", &v));
#endif
    ASSERT_FALSE(sp_parse_size("99999999999999999999999", &v));
    ASSERT_FALSE(sp_parse_size(NULL, &v));

    /* en cas d'échec, la sortie n'est pas modifiée */
    v = 42;
    ASSERT_FALSE(sp_parse_size("12x", &v));
    ASSERT_EQ(v, 42);
}

static void test_vm_lifecycle(void)
{
    SpVm vm;
    SpVmOptions opts = {0};

    ASSERT_TRUE(sp_vm_init(&vm, NULL, "script.rb"));
    ASSERT_EQ(vm.opts.heap_bytes, SP_DEFAULT_HEAP_BYTES);
    ASSERT_EQ(vm.opts.max_call_depth, SP_DEFAULT_MAX_CALL_DEPTH);
    ASSERT_EQ(vm.opts.max_steps, SP_DEFAULT_MAX_STEPS);
    ASSERT_TRUE(vm.opts.contracts == SP_CONTRACTS_ALL);
    ASSERT_TRUE(sp_vm_ok(&vm));
    sp_vm_destroy(&vm);
    sp_vm_destroy(&vm); /* idempotent, pas de crash */

    /* options explicites */
    opts.contracts = SP_CONTRACTS_OFF;
    opts.heap_bytes = 1024;
    opts.max_call_depth = 8;
    opts.max_steps = 100;
    opts.dump_ast = true;
    ASSERT_TRUE(sp_vm_init(&vm, &opts, "x.rb"));
    ASSERT_TRUE(vm.opts.contracts == SP_CONTRACTS_OFF);
    ASSERT_EQ(vm.opts.heap_bytes, 1024);
    ASSERT_EQ(vm.opts.max_steps, 100);
    sp_vm_destroy(&vm);

    /* options invalides refusées à l'init */
    opts.heap_bytes = 0;
    ASSERT_FALSE(sp_vm_init(&vm, &opts, "x.rb"));
    sp_vm_destroy(&vm);

    /* usage après destruction : réinitialisation possible, état repart à neuf */
    sp_vm_destroy(&vm);
    ASSERT_TRUE(sp_vm_init(&vm, NULL, "again.rb"));
    ASSERT_TRUE(sp_vm_ok(&vm));
    ASSERT_FALSE(vm.diag.has_error);
    sp_vm_destroy(&vm);

    ASSERT_FALSE(sp_vm_init(NULL, NULL, "x.rb"));
}

static void test_first_error_wins(void)
{
    SpVm vm;

    ASSERT_TRUE(sp_vm_init(&vm, NULL, "s.rb"));
    ASSERT_TRUE(sp_vm_ok(&vm));

    sp_vm_set_error(&vm, SP_ERR_PRECONDITION, 3, 5, "require '%s' failed",
                    "positive");
    ASSERT_TRUE(!sp_vm_ok(&vm));
    ASSERT_TRUE(vm.diag.has_error);
    ASSERT_TRUE(vm.diag.code == SP_ERR_PRECONDITION);
    ASSERT_EQ(vm.diag.line, 3);
    ASSERT_EQ(vm.diag.col, 5);
    ASSERT_STREQ(vm.diag.msg, "require 'positive' failed");
    ASSERT_FALSE(vm.diag.truncated);

    /* les erreurs suivantes sont ignorées */
    sp_vm_set_error(&vm, SP_ERR_INVARIANT, 9, 1, "second");
    ASSERT_TRUE(vm.diag.code == SP_ERR_PRECONDITION);
    ASSERT_STREQ(vm.diag.msg, "require 'positive' failed");

    /* troncature propre, pas de dépassement */
    sp_vm_destroy(&vm);
    ASSERT_TRUE(sp_vm_init(&vm, NULL, "s.rb"));
    sp_vm_set_error(&vm, SP_ERR_LIMIT, 1, 1,
                    "012345678901234567890123456789012345678901234567890123456789"
                    "012345678901234567890123456789012345678901234567890123456789"
                    "012345678901234567890123456789012345678901234567890123456789"
                    "012345678901234567890123456789012345678901234567890123456789"
                    "012345678901234567890123456789");
    ASSERT_TRUE(vm.diag.truncated);
    ASSERT_EQ(strlen(vm.diag.msg), SP_ERR_MSG_MAX - 1);
    sp_vm_destroy(&vm);
}

static void test_exit_code_mapping(void)
{
    /* table figée de docs/grammar.md §6 */
    ASSERT_STATUS(SP_ERR_NONE, 0);
    ASSERT_STATUS(SP_ERR_USAGE, 2);
    ASSERT_STATUS(SP_ERR_IO, 3);
    ASSERT_STATUS(SP_ERR_SYNTAX, 4);
    ASSERT_STATUS(SP_ERR_UNSUPPORTED, 5);
    ASSERT_STATUS(SP_ERR_RESOLVE, 6);
    ASSERT_STATUS(SP_ERR_TYPE, 7);
    ASSERT_STATUS(SP_ERR_NAME, 8);
    ASSERT_STATUS(SP_ERR_ARITY, 9);
    ASSERT_STATUS(SP_ERR_INDEX, 10);
    ASSERT_STATUS(SP_ERR_INTEGER_OVERFLOW, 11);
    ASSERT_STATUS(SP_ERR_DIVIDE_BY_ZERO, 12);
    ASSERT_STATUS(SP_ERR_PRECONDITION, 13);
    ASSERT_STATUS(SP_ERR_POSTCONDITION, 14);
    ASSERT_STATUS(SP_ERR_INVARIANT, 15);
    ASSERT_STATUS(SP_ERR_LIMIT, 16);
    ASSERT_STATUS(SP_ERR_OUT_OF_MEMORY, 17);
    ASSERT_STATUS(SP_ERR_INTERNAL, 18);

    ASSERT_STREQ(sp_error_name(SP_ERR_SYNTAX), "SP_ERR_SYNTAX");
    ASSERT_STREQ(sp_error_name((SpErrorCode)99), "SP_ERR_UNKNOWN");
}

/* Intégration CP-08 via vm.h : lecture + parse + resolve + exécution,
 * et refus d'un noeud programme incohérent. */
static void test_vm_run_integration(void)
{
    SpVm vm;
    SpVmOptions opts = {0};
    SpAst ast;
    SpNodeId program = SP_NODE_INVALID;
    SpProgram prog;

    opts.contracts = SP_CONTRACTS_ALL;
    opts.heap_bytes = 1u << 20;
    opts.max_call_depth = 8;
    opts.max_steps = 100000;
    opts.dump_ast = false;
    ASSERT_TRUE(sp_vm_init(&vm, &opts, "tests/golden/core_silent.rb"));
    ASSERT_TRUE(sp_vm_read_file(&vm, "tests/golden/core_silent.rb"));
    ASSERT_TRUE(sp_ast_init(&ast, &vm.arena));
    ASSERT_TRUE(sp_vm_parse(&vm, &ast, &program));
    ASSERT_TRUE(sp_vm_resolve(&vm, &ast, program, &prog));

    ASSERT_TRUE(sp_vm_run(&vm, &ast, program, &prog));
    ASSERT_TRUE(vm.diag.has_error == false);

    /* noeud programme incohérent : refus interne, sans exécution */
    ASSERT_TRUE(!sp_vm_run(&vm, &ast, SP_NODE_INVALID, &prog));
    ASSERT_STATUS(vm.diag.code, sp_exit_code(SP_ERR_INTERNAL));
    sp_vm_destroy(&vm);
}

int main(void)
{
    SP_TEST_BEGIN_RUN("vm_test");
    test_parse_size();
    test_vm_lifecycle();
    test_first_error_wins();
    test_vm_run_integration();
    test_exit_code_mapping();
    SP_TEST_END_RUN();
}
