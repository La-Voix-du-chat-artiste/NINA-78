#define _POSIX_C_SOURCE 200809L
#include "test.h"

#include "mach.h"

#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

int sp_test_failures = 0;

static void sleep_ms(long ms)
{
    struct timespec ts;

    ts.tv_sec = ms / 1000;
    ts.tv_nsec = (ms % 1000) * 1000000L;
    nanosleep(&ts, NULL);
}

/* Child role: fresh process attaches the shared-memory file from
 * NINA78_MACH_SHM, looks up the service registered by the parent, sends
 * "ping" and waits for "pong" on its reply port. */
static int run_child(const char *path)
{
    uint8_t out[64];
    size_t n = 0;
    int32_t svc;
    int i;

    if (setenv("NINA78_MACH_SHM", path, 1) != 0) {
        return 1;
    }
    svc = sp_mach_bootstrap_lookup("ipc.test", 8);
    if (svc != 0) {
        return 1;
    }
    if (!sp_mach_msg_send(svc, (const uint8_t *)"ping", 4)) {
        return 1;
    }
    for (i = 0; i < 5000; i++) {
        if (sp_mach_msg_receive(1, out, sizeof(out), &n)) {
            if (n == 4 && memcmp(out, "pong", 4) == 0) {
                (void)sp_mach_port_deallocate(svc);
                return 0;
            }
            break;
        }
        sleep_ms(1);
    }
    return 1;
}

static void test_shared_memory_cross_process(const char *self)
{
    const char *path = "tmp/mach_ipc_test.shm";
    uint8_t out[64];
    size_t n = 0;
    int32_t server;
    int32_t reply;
    pid_t pid;
    int status = 0;
    int got = 0;
    int i;

    (void)mkdir("tmp", 0700);
    (void)unlink(path);
    ASSERT_EQ(setenv("NINA78_MACH_SHM", path, 1), 0);
    sp_mach_reset();
    server = sp_mach_port_allocate();
    reply = sp_mach_port_allocate();
    ASSERT_EQ(server, 0);
    ASSERT_EQ(reply, 1);
    ASSERT_TRUE(sp_mach_bootstrap_register("ipc.test", 8, server));

    pid = fork();
    ASSERT_TRUE(pid >= 0);
    if (pid == 0) {
        char *const child_argv[] = { (char *)self, (char *)"child",
                                     (char *)path, NULL };

        execv(self, child_argv);
        _exit(127);
    }

    for (i = 0; i < 5000; i++) {
        if (sp_mach_msg_receive(server, out, sizeof(out), &n)) {
            got = (n == 4 && memcmp(out, "ping", 4) == 0);
            break;
        }
        sleep_ms(1);
    }
    ASSERT_TRUE(got);
    ASSERT_TRUE(sp_mach_msg_send(reply, (const uint8_t *)"pong", 4));
    ASSERT_EQ(waitpid(pid, &status, 0), pid);
    ASSERT_TRUE(WIFEXITED(status));
    ASSERT_EQ(WEXITSTATUS(status), 0);
    ASSERT_TRUE(sp_mach_port_destroy(reply));
    ASSERT_TRUE(sp_mach_port_destroy(server));
    ASSERT_EQ(unsetenv("NINA78_MACH_SHM"), 0);
    (void)unlink(path);
}

int main(int argc, char **argv)
{
    if (argc >= 3 && strcmp(argv[1], "child") == 0) {
        return run_child(argv[2]);
    }
    SP_TEST_BEGIN_RUN("mach_ipc");
    test_shared_memory_cross_process(argv[0]);
    SP_TEST_END_RUN();
}
