#include "test.h"

#include "mach.h"

#include <string.h>

int sp_test_failures = 0;

static void test_ports_and_bootstrap(void)
{
    int32_t p0, p1, p2;
    int32_t dead = SP_MACH_PORT_NAME_INVALID;

    sp_mach_reset();
    p0 = sp_mach_port_allocate();
    p1 = sp_mach_port_allocate();
    ASSERT_EQ(p0, 0);
    ASSERT_EQ(p1, 1);
    ASSERT_TRUE(p0 != p1);

    ASSERT_TRUE(sp_mach_bootstrap_register("nexs31.desktop", 14, p0));
    ASSERT_FALSE(sp_mach_bootstrap_register("nexs31.desktop", 14, p1));
    ASSERT_TRUE(sp_mach_bootstrap_register("other", 5, p1));
    ASSERT_FALSE(sp_mach_bootstrap_register("", 0, p0));
    ASSERT_FALSE(sp_mach_bootstrap_register("x", 1, 99));
    ASSERT_FALSE(sp_mach_bootstrap_register("nul", 4, p0));
    {
        const char name[] = { 'a', '\0', 'b' };
        ASSERT_FALSE(sp_mach_bootstrap_register(name, 3, p0));
    }
    {
        char longname[SP_MACH_SERVICE_NAME_MAX + 1];
        memset(longname, 'x', sizeof(longname));
        ASSERT_FALSE(sp_mach_bootstrap_register(longname,
                                                SP_MACH_SERVICE_NAME_MAX, p0));
    }

    ASSERT_EQ(sp_mach_bootstrap_lookup("missing", 7), dead);
    ASSERT_EQ(sp_mach_bootstrap_lookup("nexs31.desktop", 14), p0);
    ASSERT_EQ(sp_mach_port_pending(p0), 0);

    /* Destroy is refused while a send right is held. */
    ASSERT_FALSE(sp_mach_port_destroy(p0));
    ASSERT_TRUE(sp_mach_port_deallocate(p0));
    ASSERT_FALSE(sp_mach_port_deallocate(p0));
    ASSERT_TRUE(sp_mach_port_destroy(p0));
    ASSERT_FALSE(sp_mach_port_destroy(p0));
    ASSERT_FALSE(sp_mach_port_deallocate(p0));
    ASSERT_EQ(sp_mach_bootstrap_lookup("nexs31.desktop", 14), dead);

    /* Port name recycling after destroy with no stale send rights. */
    p2 = sp_mach_port_allocate();
    ASSERT_EQ(p2, p0);
    /* Destroy removed the old registration, so the name is free again. */
    ASSERT_TRUE(sp_mach_bootstrap_register("nexs31.desktop", 14, p2));
    ASSERT_EQ(sp_mach_bootstrap_lookup("nexs31.desktop", 14), p2);
}

static void test_messages_fifo_and_limits(void)
{
    int32_t port;
    uint8_t out[SP_MACH_MSG_MAX_BYTES];
    size_t n = 0;
    uint32_t i;
    uint8_t big[SP_MACH_MSG_MAX_BYTES + 1];

    sp_mach_reset();
    port = sp_mach_port_allocate();
    ASSERT_EQ(port, 0);

    ASSERT_TRUE(sp_mach_msg_send(port, (const uint8_t *)"one", 3));
    ASSERT_TRUE(sp_mach_msg_send(port, (const uint8_t *)"two", 3));
    ASSERT_EQ(sp_mach_port_pending(port), 2);

    /* Too-small receive buffer leaves the message queued. */
    ASSERT_FALSE(sp_mach_msg_receive(port, out, 2, &n));
    ASSERT_EQ(sp_mach_port_pending(port), 2);
    ASSERT_TRUE(sp_mach_msg_receive(port, out, sizeof(out), &n));
    ASSERT_EQ(n, 3);
    ASSERT_TRUE(memcmp(out, "one", 3) == 0);
    ASSERT_TRUE(sp_mach_msg_receive(port, out, sizeof(out), &n));
    ASSERT_EQ(n, 3);
    ASSERT_TRUE(memcmp(out, "two", 3) == 0);
    ASSERT_FALSE(sp_mach_msg_receive(port, out, sizeof(out), &n));
    ASSERT_EQ(n, 3);
    ASSERT_EQ(sp_mach_port_pending(port), 0);

    /* Zero-length message is legal. */
    ASSERT_TRUE(sp_mach_msg_send(port, NULL, 0));
    ASSERT_TRUE(sp_mach_msg_receive(port, out, sizeof(out), &n));
    ASSERT_EQ(n, 0);

    /* Oversize payload rejected, port stays usable. */
    memset(big, 0x5a, sizeof(big));
    ASSERT_FALSE(sp_mach_msg_send(port, big, sizeof(big)));
    ASSERT_TRUE(sp_mach_msg_send(port, big, SP_MACH_MSG_MAX_BYTES));
    ASSERT_TRUE(sp_mach_msg_receive(port, out, sizeof(out), &n));
    ASSERT_EQ(n, SP_MACH_MSG_MAX_BYTES);
    ASSERT_EQ(out[0], 0x5a);
    ASSERT_EQ(out[SP_MACH_MSG_MAX_BYTES - 1], 0x5a);

    /* Per-port queue limit (32), FIFO order preserved. */
    for (i = 0; i < SP_MACH_MSG_QUEUE; i++) {
        uint8_t b = (uint8_t)i;
        ASSERT_TRUE(sp_mach_msg_send(port, &b, 1));
    }
    ASSERT_EQ(sp_mach_port_pending(port), SP_MACH_MSG_QUEUE);
    ASSERT_FALSE(sp_mach_msg_send(port, (const uint8_t *)"x", 1));
    for (i = 0; i < SP_MACH_MSG_QUEUE; i++) {
        ASSERT_TRUE(sp_mach_msg_receive(port, out, sizeof(out), &n));
        ASSERT_EQ(n, 1);
        ASSERT_EQ(out[0], i);
    }
    ASSERT_TRUE(sp_mach_msg_send(port, (const uint8_t *)"x", 1));
    ASSERT_TRUE(sp_mach_msg_receive(port, out, sizeof(out), &n));

    /* Dead port: send/receive/pending behave as empty. */
    ASSERT_TRUE(sp_mach_msg_send(port, (const uint8_t *)"z", 1));
    ASSERT_TRUE(sp_mach_port_destroy(port));
    ASSERT_FALSE(sp_mach_msg_send(port, (const uint8_t *)"z", 1));
    ASSERT_FALSE(sp_mach_msg_receive(port, out, sizeof(out), &n));
    ASSERT_EQ(sp_mach_port_pending(port), 0);
    ASSERT_FALSE(sp_mach_msg_send(-1, (const uint8_t *)"z", 1));
    ASSERT_FALSE(sp_mach_msg_send(SP_MACH_MAX_PORTS,
                                  (const uint8_t *)"z", 1));
}

static void test_pool_exhaustion_and_reset(void)
{
    int32_t server, client, i;
    uint8_t out[SP_MACH_MSG_MAX_BYTES];
    size_t n = 0;
    uint32_t sent = 0;

    sp_mach_reset();
    server = sp_mach_port_allocate();
    client = sp_mach_port_allocate();
    ASSERT_EQ(server, 0);
    ASSERT_EQ(client, 1);
    ASSERT_TRUE(sp_mach_bootstrap_register("svc", 3, server));
    ASSERT_EQ(sp_mach_bootstrap_lookup("svc", 3), server);

    /* Global message pool (64) exhausted across ports. */
    while (sp_mach_msg_send(server, (const uint8_t *)"m", 1) &&
           sp_mach_msg_send(client, (const uint8_t *)"m", 1)) {
        sent += 2;
        if (sent > SP_MACH_MSG_POOL + 2) {
            break;
        }
    }
    ASSERT_TRUE(sent <= SP_MACH_MSG_POOL);
    ASSERT_FALSE(sp_mach_msg_send(server, (const uint8_t *)"m", 1));
    while (sp_mach_msg_receive(server, out, sizeof(out), &n)) {
        ASSERT_EQ(n, 1);
    }
    while (sp_mach_msg_receive(client, out, sizeof(out), &n)) {
        ASSERT_EQ(n, 1);
    }
    ASSERT_TRUE(sp_mach_msg_send(server, (const uint8_t *)"ok", 2));

    /* Max port table is 16 names. */
    sp_mach_reset();
    for (i = 0; i < (int32_t)SP_MACH_MAX_PORTS; i++) {
        ASSERT_EQ(sp_mach_port_allocate(), i);
    }
    ASSERT_EQ(sp_mach_port_allocate(), SP_MACH_PORT_NAME_INVALID);
    for (i = 0; i < (int32_t)SP_MACH_MAX_PORTS; i++) {
        ASSERT_TRUE(sp_mach_port_destroy(i));
    }
    ASSERT_EQ(sp_mach_port_allocate(), 0);
}

int main(void)
{
    SP_TEST_BEGIN_RUN("mach");
    test_ports_and_bootstrap();
    test_messages_fifo_and_limits();
    test_pool_exhaustion_and_reset();
    SP_TEST_END_RUN();
}
