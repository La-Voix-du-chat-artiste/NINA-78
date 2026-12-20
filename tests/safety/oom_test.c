/* oom_test.c — sûreté CP-03 : épuisement propre de l'arène, lecture de
 * fichiers dégénérés, double destroy sous ASan/LSan.
 *
 * Aucun crash attendu : chaque échec est un retour NULL ou un SpDiag.
 * Les fixtures vivent dans TMPDIR sous des noms uniques (mkstemp) : le
 * test peut tourner en parallèle sans collision.
 */
#include "test.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "arena.h"
#include "vm.h"

int sp_test_failures = 0;

static void test_arena_oom(void)
{
    SpArena a;
    size_t allocated = 0;
    size_t i;

    /* budget minuscule : on alloue jusqu'à l'échec, proprement */
    ASSERT_TRUE(sp_arena_init(&a, 4096));
    for (i = 0; i < 100000; i++) {
        void *p = sp_arena_alloc(&a, 64);

        if (p == NULL) {
            break;
        }
        allocated += 64;
    }
    ASSERT_TRUE(i < 100000);          /* l'échec finit par arriver */
    ASSERT_TRUE(allocated <= 4096);   /* plafond respecté */
    ASSERT_TRUE(sp_arena_used_bytes(&a) <= 4096);
    sp_arena_destroy(&a);
    sp_arena_destroy(&a);

    /* très gros bloc unique vs budget : refus immédiat */
    ASSERT_TRUE(sp_arena_init(&a, 1024));
    ASSERT_TRUE(sp_arena_alloc(&a, (size_t)1 << 20) == NULL);
    ASSERT_EQ(sp_arena_used_bytes(&a), 0);
    sp_arena_destroy(&a);
}

/* Chemins temporaires uniques : nom absent au retour, à créer par
 * l'appelant (ou à laisser absent pour tester l'absence). */
static const char *temp_dir(void)
{
    const char *dir = getenv("TMPDIR");

    return (dir != NULL && dir[0] != '\0') ? dir : "/tmp";
}

static char *temp_path(const char *tag)
{
    size_t need = strlen(temp_dir()) + strlen(tag) + 32;
    char *path = malloc(need);
    int fd;

    ASSERT_TRUE(path != NULL);
    if (path == NULL) {
        return NULL;
    }
    snprintf(path, need, "%s/NINA-78-%s-XXXXXX", temp_dir(), tag);
    fd = mkstemp(path);
    ASSERT_TRUE(fd >= 0);
    if (fd < 0) {
        free(path);
        return NULL;
    }
    ASSERT_EQ(close(fd), 0);
    return path;
}

static void write_file(const char *path, const char *content, size_t len)
{
    FILE *f = fopen(path, "wb");

    ASSERT_TRUE(f != NULL);
    if (f == NULL) {
        return;
    }
    if (len > 0 && content != NULL) {
        ASSERT_EQ(fwrite(content, 1, len, f), len);
    }
    ASSERT_EQ(fclose(f), 0);
}

static void test_read_ok(void)
{
    SpVm vm;
    SpVmOptions opts = {0};
    char *path = temp_path("ok.rb");

    ASSERT_TRUE(path != NULL);
    write_file(path, "x = 1\nputs x\n", 11);

    opts.contracts = SP_CONTRACTS_ALL;
    opts.heap_bytes = 65536;
    opts.max_call_depth = 8;
    opts.max_steps = 0;
    opts.dump_ast = false;

    ASSERT_TRUE(sp_vm_init(&vm, &opts, path));
    ASSERT_TRUE(sp_vm_read_file(&vm, path));
    ASSERT_TRUE(sp_vm_ok(&vm));
    ASSERT_TRUE(vm.source != NULL);
    if (vm.source == NULL) {
        sp_vm_destroy(&vm);
        remove(path);
        free(path);
        return;
    }
    ASSERT_EQ(vm.source_len, 11);
    ASSERT_TRUE(memcmp(vm.source, "x = 1\nputs x\n", 11) == 0);
    ASSERT_EQ(vm.source[11], '\0'); /* buffer terminé, source_len fait foi */

    /* double lecture refusée explicitement (pas de fuite silencieuse) */
    ASSERT_FALSE(sp_vm_read_file(&vm, path));
    ASSERT_EQ(vm.diag.code, SP_ERR_INTERNAL);

    sp_vm_destroy(&vm);
    sp_vm_destroy(&vm); /* LSan doit rester silencieux */
    remove(path);
    free(path);
}

static void test_read_degenerate(void)
{
    SpVm vm;
    char *missing = temp_path("missing.rb");
    char *empty = temp_path("empty.rb");
    char *big = temp_path("big.rb");
    char *huge = temp_path("huge.rb");
    const char *dir = temp_dir();

    ASSERT_TRUE(missing != NULL);
    ASSERT_TRUE(empty != NULL);
    ASSERT_TRUE(big != NULL);
    ASSERT_TRUE(huge != NULL);

    /* fichier inexistant -> USAGE, diagnostic propre, pas de crash */
    remove(missing);
    ASSERT_TRUE(sp_vm_init(&vm, NULL, missing));
    ASSERT_FALSE(sp_vm_read_file(&vm, missing));
    ASSERT_TRUE(vm.diag.has_error);
    ASSERT_EQ(vm.diag.code, SP_ERR_USAGE);
    ASSERT_EQ(vm.diag.line, 0);
    sp_vm_destroy(&vm);

    /* fichier vide -> accepté, source_len == 0 */
    if (empty == NULL || access(empty, F_OK) != 0) {
        printf("ECHEC %s:%d : fixture vide absente\n", __FILE__, __LINE__);
        sp_test_failures++;
        return;
    }
    ASSERT_TRUE(sp_vm_init(&vm, NULL, empty));
    ASSERT_TRUE(sp_vm_read_file(&vm, empty));
    ASSERT_TRUE(vm.source == NULL);
    ASSERT_EQ(vm.source_len, 0);
    sp_vm_destroy(&vm);

    /* répertoire -> erreur contrôlée, pas de crash */
    ASSERT_TRUE(sp_vm_init(&vm, NULL, dir));
    ASSERT_FALSE(sp_vm_read_file(&vm, dir));
    ASSERT_TRUE(vm.diag.has_error);
    sp_vm_destroy(&vm);

    /* source au-delà de SP_MAX_SOURCE_BYTES -> SP_ERR_LIMIT */
    {
        FILE *f = fopen(huge, "wb");
        size_t chunk;
        char buf[65536];

        if (f == NULL) {
            printf("ECHEC %s:%d : creation fixture huge impossible\n",
                   __FILE__, __LINE__);
            sp_test_failures++;
            return;
        }
        memset(buf, 'z', sizeof(buf));
        for (chunk = 0; chunk <= SP_MAX_SOURCE_BYTES / sizeof(buf); chunk++) {
            ASSERT_EQ(fwrite(buf, 1, sizeof(buf), f), sizeof(buf));
        }
        ASSERT_EQ(fclose(f), 0);

        ASSERT_TRUE(sp_vm_init(&vm, NULL, huge));
        ASSERT_FALSE(sp_vm_read_file(&vm, huge));
        ASSERT_EQ(vm.diag.code, SP_ERR_LIMIT);
        sp_vm_destroy(&vm);
        remove(huge);
    }

    /* budget d'arène trop petit pour le fichier -> OOM, diagnostic */
    {
        SpVmOptions opts = {0};
        size_t sz = 4096;
        char *content = malloc(sz);

        ASSERT_TRUE(content != NULL);
        memset(content, 'y', sz);
        write_file(big, content, sz);
        free(content);
        opts.contracts = SP_CONTRACTS_ALL;
        opts.heap_bytes = 8; /* volontairement ridicule */
        opts.max_call_depth = 8;
        opts.max_steps = 0;
        opts.dump_ast = false;
        ASSERT_TRUE(sp_vm_init(&vm, &opts, big));
        ASSERT_FALSE(sp_vm_read_file(&vm, big));
        ASSERT_EQ(vm.diag.code, SP_ERR_OUT_OF_MEMORY);
        sp_vm_destroy(&vm);
    }

    /* path NULL : échec contrôlé */
    ASSERT_TRUE(sp_vm_init(&vm, NULL, NULL));
    ASSERT_FALSE(sp_vm_read_file(&vm, NULL));
    sp_vm_destroy(&vm);

    remove(empty);
    remove(big);
    free(missing);
    free(empty);
    free(big);
    free(huge);
}

static void test_hook_driven_oom(void)
{
    SpVm vm;
    char *path = temp_path("hook.rb");

    ASSERT_TRUE(path != NULL);
    write_file(path, "x = 1\n", 6);

    /* injection : la 1re allocation de la lecture échoue */
    ASSERT_TRUE(sp_vm_init(&vm, NULL, path));
    sp_arena_test_arm(1);
    ASSERT_FALSE(sp_vm_read_file(&vm, path));
    ASSERT_EQ(vm.diag.code, SP_ERR_OUT_OF_MEMORY);
    sp_vm_destroy(&vm);
    sp_vm_destroy(&vm);
    remove(path);
    free(path);
}

int main(void)
{
    SP_TEST_BEGIN_RUN("oom_test");
    test_arena_oom();
    test_read_ok();
    test_read_degenerate();
    test_hook_driven_oom();
    SP_TEST_END_RUN();
}
