/* diag_test.c — tests unitaires CP-03 : première erreur gagnante,
 * troncature sûre, formes d'impression, mapping codes de sortie.
 */
#include "test.h"

#include <stdio.h>

#include "diag.h"
#include "vm.h"

int sp_test_failures = 0;

static void test_first_wins(void)
{
    SpDiag d;

    memset(&d, 0, sizeof(d));
    sp_diag_set(&d, SP_ERR_SYNTAX, 3, 7, "truc inattendu");
    ASSERT_TRUE(d.has_error);
    ASSERT_EQ(d.code, SP_ERR_SYNTAX);
    ASSERT_EQ(d.line, 3);
    ASSERT_EQ(d.col, 7);
    ASSERT_STREQ(d.msg, "truc inattendu");
    ASSERT_FALSE(d.truncated);

    /* les appels suivants sont ignorés, y compris avec fmt NULL */
    sp_diag_set(&d, SP_ERR_TYPE, 9, 9, "jamais retenu");
    sp_diag_set(&d, SP_ERR_TYPE, 9, 9, NULL);
    ASSERT_EQ(d.code, SP_ERR_SYNTAX);
    ASSERT_STREQ(d.msg, "truc inattendu");

    /* d == NULL : no-op sûr */
    sp_diag_set(NULL, SP_ERR_TYPE, 1, 1, "boom");

    /* fmt == NULL sur erreur fraîche : message générique */
    memset(&d, 0, sizeof(d));
    sp_diag_set(&d, SP_ERR_INTERNAL, 0, 0, NULL);
    ASSERT_STREQ(d.msg, "(no message)");
}

static void test_truncation(void)
{
    SpDiag d;
    char big[512];
    size_t i;

    for (i = 0; i < sizeof(big) - 1; i++) {
        big[i] = 'x';
    }
    big[sizeof(big) - 1] = '\0';

    memset(&d, 0, sizeof(d));
    sp_diag_set(&d, SP_ERR_LIMIT, 1, 1, "%s", big);
    ASSERT_TRUE(d.truncated);
    ASSERT_EQ(strlen(d.msg), SP_ERR_MSG_MAX - 1);
    ASSERT_TRUE(d.msg[SP_ERR_MSG_MAX - 2] == '.');
    ASSERT_TRUE(d.msg[SP_ERR_MSG_MAX - 3] == '.');
    ASSERT_TRUE(d.msg[SP_ERR_MSG_MAX - 4] == '.');

    /* l'impression n'ajoute rien : la ligne reste bornée par le message */
    {
        FILE *out = tmpfile();
        char line[1024];

        ASSERT_TRUE(out != NULL);
        sp_diag_print(out, "f.rb", &d);
        rewind(out);
        ASSERT_TRUE(fgets(line, sizeof(line), out) != NULL);
        ASSERT_TRUE(strlen(line) < SP_ERR_MSG_MAX + 32);
        ASSERT_TRUE(strstr(line, "...\n") != NULL);
        ASSERT_TRUE(strstr(line, "(tronque)") == NULL);
        fclose(out);
    }

    /* message exactement à la limite : pas de troncature */
    memset(&d, 0, sizeof(d));
    {
        char exact[SP_ERR_MSG_MAX];
        memset(exact, 'a', sizeof(exact) - 1);
        exact[sizeof(exact) - 1] = '\0';
        sp_diag_set(&d, SP_ERR_LIMIT, 1, 1, "%s", exact);
        ASSERT_FALSE(d.truncated);
        ASSERT_EQ(strlen(d.msg), SP_ERR_MSG_MAX - 1);
    }
}

static void test_exit_codes(void)
{
    ASSERT_STATUS(SP_ERR_NONE, 0);
    ASSERT_STATUS(SP_ERR_USAGE, 2);
    ASSERT_STATUS(SP_ERR_IO, 3);
    ASSERT_STATUS(SP_ERR_SYNTAX, 4);
    ASSERT_STATUS(SP_ERR_UNSUPPORTED, 5);
    ASSERT_STATUS(SP_ERR_LIMIT, 16);
    ASSERT_STATUS(SP_ERR_OUT_OF_MEMORY, 17);
    ASSERT_STATUS(SP_ERR_INTERNAL, 18);
    ASSERT_STREQ(sp_error_name(SP_ERR_SYNTAX), "SP_ERR_SYNTAX");
    ASSERT_STREQ(sp_error_name(SP_ERR_OUT_OF_MEMORY), "SP_ERR_OUT_OF_MEMORY");
    ASSERT_STREQ(sp_error_name((SpErrorCode)99), "SP_ERR_UNKNOWN");
}

static void test_print_forms(void)
{
    SpDiag d;
    FILE *out = tmpfile();

    if (out == NULL) {
        printf("ECHEC %s:%d : tmpfile() a echoue\n", __FILE__, __LINE__);
        sp_test_failures++;
        return;
    }

    /* avec position */
    memset(&d, 0, sizeof(d));
    sp_diag_set(&d, SP_ERR_SYNTAX, 4, 12, "caractere inattendu");
    rewind(out);
    sp_diag_print(out, "script.rb", &d);
    {
        char buf[256];
        rewind(out);
        ASSERT_TRUE(fgets(buf, sizeof(buf), out) != NULL);
        ASSERT_STREQ(buf,
                     "script.rb:4:12: SP_ERR_SYNTAX: caractere inattendu\n");
    }

    /* sans position (line == 0) */
    memset(&d, 0, sizeof(d));
    sp_diag_set(&d, SP_ERR_LIMIT, 0, 0, "source trop grand");
    rewind(out);
    sp_diag_print(out, "script.rb", &d);
    {
        char buf[256];
        rewind(out);
        ASSERT_TRUE(fgets(buf, sizeof(buf), out) != NULL);
        ASSERT_STREQ(buf, "script.rb: SP_ERR_LIMIT: source trop grand\n");
    }

    /* chemin NULL -> (unknown) */
    memset(&d, 0, sizeof(d));
    sp_diag_set(&d, SP_ERR_OUT_OF_MEMORY, 0, 0, "boom");
    rewind(out);
    sp_diag_print(out, NULL, &d);
    {
        char buf[256];
        rewind(out);
        ASSERT_TRUE(fgets(buf, sizeof(buf), out) != NULL);
        ASSERT_STREQ(buf, "(unknown): SP_ERR_OUT_OF_MEMORY: boom\n");
    }

    /* pas d'erreur -> aucune impression (taille du fichier inchangée) */
    memset(&d, 0, sizeof(d));
    fseek(out, 0, SEEK_END);
    {
        long before = ftell(out);

        sp_diag_print(out, "script.rb", &d);
        ASSERT_EQ(ftell(out), before);
    }

    /* erreur enregistrée via la VM, puis impression avant destroy */
    {
        SpVm vm;

        ASSERT_TRUE(sp_vm_init(&vm, NULL, "script.rb"));
        sp_vm_set_error(&vm, SP_ERR_LIMIT, 2, 1, "profondeur");
        ASSERT_FALSE(sp_vm_ok(&vm));
        rewind(out);
        sp_diag_print(out, vm.source_path, &vm.diag);
        {
            char buf[256];
            rewind(out);
            ASSERT_TRUE(fgets(buf, sizeof(buf), out) != NULL);
            ASSERT_STREQ(buf, "script.rb:2:1: SP_ERR_LIMIT: profondeur\n");
        }
        sp_vm_destroy(&vm);
        sp_vm_destroy(&vm);
    }

    fclose(out);
}

int main(void)
{
    SP_TEST_BEGIN_RUN("diag_test");
    test_first_wins();
    test_truncation();
    test_exit_codes();
    test_print_forms();
    SP_TEST_END_RUN();
}
