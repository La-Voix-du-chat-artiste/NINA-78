/* mach.c — in-process Mach-shaped port/message adapter (host subset). */
#include "mach.h"

#include <string.h>

typedef struct SpMachPort {
    bool recv; /* receive right active */
    uint32_t send_refs;
    uint16_t queue[SP_MACH_MSG_QUEUE];
    uint32_t head;
    uint32_t tail;
    uint32_t count;
} SpMachPort;

typedef struct SpMachMessage {
    bool used;
    uint32_t len;
    uint8_t data[SP_MACH_MSG_MAX_BYTES];
} SpMachMessage;

typedef struct SpMachService {
    bool used;
    int32_t port;
    uint32_t len;
    char name[SP_MACH_SERVICE_NAME_MAX];
} SpMachService;

typedef struct SpMachSpace {
    SpMachPort ports[SP_MACH_MAX_PORTS];
    SpMachMessage messages[SP_MACH_MSG_POOL];
    SpMachService services[SP_MACH_MAX_SERVICES];
} SpMachSpace;

static SpMachSpace g_mach;

static bool mach_port_valid(int32_t port)
{
    return port >= 0 && (uint32_t)port < SP_MACH_MAX_PORTS;
}

void sp_mach_reset(void)
{
    memset(&g_mach, 0, sizeof(g_mach));
}

int32_t sp_mach_port_allocate(void)
{
    uint32_t i;

    for (i = 0; i < SP_MACH_MAX_PORTS; i++) {
        if (!g_mach.ports[i].recv && g_mach.ports[i].send_refs == 0 &&
            g_mach.ports[i].count == 0) {
            memset(&g_mach.ports[i], 0, sizeof(g_mach.ports[i]));
            g_mach.ports[i].recv = true;
            return (int32_t)i;
        }
    }
    return SP_MACH_PORT_NAME_INVALID;
}

bool sp_mach_port_destroy(int32_t port)
{
    SpMachPort *p;
    uint32_t i;

    if (!mach_port_valid(port)) {
        return false;
    }
    p = &g_mach.ports[port];
    if (!p->recv || p->send_refs > 0) {
        return false; /* outstanding send rights must be deallocated first */
    }
    while (p->count > 0) {
        uint16_t slot = p->queue[p->head];

        g_mach.messages[slot].used = false;
        g_mach.messages[slot].len = 0;
        p->head = (p->head + 1u) % SP_MACH_MSG_QUEUE;
        p->count--;
    }
    p->head = 0;
    p->tail = 0;
    p->recv = false;
    for (i = 0; i < SP_MACH_MAX_SERVICES; i++) {
        if (g_mach.services[i].used && g_mach.services[i].port == port) {
            g_mach.services[i].used = false;
            g_mach.services[i].len = 0;
            g_mach.services[i].port = SP_MACH_PORT_NAME_INVALID;
        }
    }
    return true;
}

bool sp_mach_bootstrap_register(const char *name, size_t len, int32_t port)
{
    uint32_t i;

    if (name == NULL || len == 0 || len >= SP_MACH_SERVICE_NAME_MAX ||
        !mach_port_valid(port) || !g_mach.ports[port].recv) {
        return false;
    }
    if (memchr(name, '\0', len) != NULL) {
        return false;
    }
    for (i = 0; i < SP_MACH_MAX_SERVICES; i++) {
        SpMachService *s = &g_mach.services[i];

        if (s->used && s->len == len && memcmp(s->name, name, len) == 0) {
            return false; /* duplicate service name */
        }
    }
    for (i = 0; i < SP_MACH_MAX_SERVICES; i++) {
        SpMachService *s = &g_mach.services[i];

        if (!s->used) {
            memcpy(s->name, name, len);
            s->name[len] = '\0';
            s->len = (uint32_t)len;
            s->port = port;
            s->used = true;
            return true;
        }
    }
    return false;
}

int32_t sp_mach_bootstrap_lookup(const char *name, size_t len)
{
    uint32_t i;

    if (name == NULL || len == 0) {
        return SP_MACH_PORT_NAME_INVALID;
    }
    for (i = 0; i < SP_MACH_MAX_SERVICES; i++) {
        SpMachService *s = &g_mach.services[i];

        if (s->used && s->len == len && memcmp(s->name, name, len) == 0) {
            if (!mach_port_valid(s->port) || !g_mach.ports[s->port].recv) {
                return SP_MACH_PORT_NAME_INVALID;
            }
            if (g_mach.ports[s->port].send_refs == UINT32_MAX) {
                return SP_MACH_PORT_NAME_INVALID;
            }
            g_mach.ports[s->port].send_refs++;
            return s->port;
        }
    }
    return SP_MACH_PORT_NAME_INVALID;
}

bool sp_mach_port_deallocate(int32_t port)
{
    if (!mach_port_valid(port)) {
        return false;
    }
    if (!g_mach.ports[port].recv || g_mach.ports[port].send_refs == 0) {
        return false;
    }
    g_mach.ports[port].send_refs--;
    return true;
}

bool sp_mach_msg_send(int32_t port, const uint8_t *data, size_t len)
{
    SpMachPort *p;
    uint32_t i;
    uint16_t slot = UINT16_MAX;

    if (!mach_port_valid(port)) {
        return false;
    }
    p = &g_mach.ports[port];
    if (!p->recv || p->count >= SP_MACH_MSG_QUEUE ||
        len > SP_MACH_MSG_MAX_BYTES || (len > 0 && data == NULL)) {
        return false;
    }
    for (i = 0; i < SP_MACH_MSG_POOL; i++) {
        if (!g_mach.messages[i].used) {
            slot = (uint16_t)i;
            break;
        }
    }
    if (slot == UINT16_MAX) {
        return false;
    }
    g_mach.messages[slot].used = true;
    g_mach.messages[slot].len = (uint32_t)len;
    if (len > 0) {
        memcpy(g_mach.messages[slot].data, data, len);
    }
    p->queue[p->tail] = slot;
    p->tail = (p->tail + 1u) % SP_MACH_MSG_QUEUE;
    p->count++;
    return true;
}

bool sp_mach_msg_receive(int32_t port, uint8_t *out, size_t cap,
                         size_t *out_len)
{
    SpMachPort *p;
    SpMachMessage *m;
    uint16_t slot;

    if (!mach_port_valid(port) || out_len == NULL) {
        return false;
    }
    p = &g_mach.ports[port];
    if (!p->recv || p->count == 0) {
        return false;
    }
    slot = p->queue[p->head];
    m = &g_mach.messages[slot];
    if (m->len > cap || (m->len > 0 && out == NULL)) {
        return false;
    }
    if (m->len > 0) {
        memcpy(out, m->data, m->len);
    }
    *out_len = m->len;
    m->used = false;
    m->len = 0;
    p->head = (p->head + 1u) % SP_MACH_MSG_QUEUE;
    p->count--;
    return true;
}

uint32_t sp_mach_port_pending(int32_t port)
{
    if (!mach_port_valid(port) || !g_mach.ports[port].recv) {
        return 0;
    }
    return g_mach.ports[port].count;
}
