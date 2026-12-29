/* mach.c — Mach-shaped port/message adapter (host in-process or POSIX shm).
 *
 * The default backend is an in-process static table (target/RV32 and host
 * reference builds use this). On POSIX hosts, setting NINA78_MACH_SHM to a
 * file path attaches a MAP_SHARED mapping of the same table guarded by an
 * atomic spinlock, so independent processes using the same path share port
 * names, bootstrap services and message queues. No malloc is used in either
 * mode (check-alloc); the mapping lives in that file. */
#include "mach.h"

#include <string.h>

#if !defined(SP_MACH_FREESTANDING) && \
    (defined(__APPLE__) || defined(__unix__) || defined(__linux__))
#define SP_MACH_POSIX 1
#include <fcntl.h>
#include <stdlib.h>
#include <sys/file.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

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

typedef struct SpMachShared {
    unsigned char lock;
    uint32_t magic;
    SpMachSpace space;
} SpMachShared;

#define SP_MACH_SHM_MAGIC 0x4E584D31u /* 'NXM1' */

static SpMachSpace g_local;
#ifdef SP_MACH_POSIX
static SpMachShared *g_shared;
static bool g_shm_checked;
#endif

static bool mach_port_valid(int32_t port)
{
    return port >= 0 && (uint32_t)port < SP_MACH_MAX_PORTS;
}

#ifdef SP_MACH_POSIX
static SpMachSpace *mach_space(void)
{
    if (!g_shm_checked) {
        const char *path;

        g_shm_checked = true;
        path = getenv("NINA78_MACH_SHM");
        if (path != NULL && path[0] != '\0') {
            int fd = open(path, O_CREAT | O_RDWR, 0600);

            if (fd >= 0) {
                if (flock(fd, LOCK_EX) == 0) {
                    struct stat st;
                    bool ready = false;

                    if (fstat(fd, &st) == 0 &&
                        (uint64_t)st.st_size ==
                            (uint64_t)sizeof(SpMachShared)) {
                        ready = true;
                    } else if (ftruncate(fd, (off_t)sizeof(SpMachShared)) == 0 &&
                               fstat(fd, &st) == 0 &&
                               (uint64_t)st.st_size ==
                                   (uint64_t)sizeof(SpMachShared)) {
                        ready = true;
                    }
                    if (ready) {
                        void *p = mmap(NULL, sizeof(SpMachShared),
                                       PROT_READ | PROT_WRITE, MAP_SHARED, fd,
                                       0);

                        if (p != MAP_FAILED) {
                            SpMachShared *sh = (SpMachShared *)p;

                            if (sh->magic != SP_MACH_SHM_MAGIC) {
                                memset(sh, 0, sizeof(*sh));
                                sh->magic = SP_MACH_SHM_MAGIC;
                            }
                            g_shared = sh;
                        }
                    }
                    flock(fd, LOCK_UN);
                }
                close(fd);
            }
        }
    }
    if (g_shared != NULL) {
        return &g_shared->space;
    }
    return &g_local;
}

static void mach_lock(SpMachSpace *m)
{
    if (g_shared != NULL && m == &g_shared->space) {
        while (__atomic_exchange_n(&g_shared->lock, 1, __ATOMIC_ACQUIRE) != 0) {
            /* spin */
        }
    }
}

static void mach_unlock(SpMachSpace *m)
{
    if (g_shared != NULL && m == &g_shared->space) {
        __atomic_store_n(&g_shared->lock, 0, __ATOMIC_RELEASE);
    }
}
#else
static SpMachSpace *mach_space(void)
{
    return &g_local;
}

static void mach_lock(SpMachSpace *m)
{
    (void)m;
}

static void mach_unlock(SpMachSpace *m)
{
    (void)m;
}
#endif

static int32_t port_allocate_locked(SpMachSpace *m)
{
    uint32_t i;

    for (i = 0; i < SP_MACH_MAX_PORTS; i++) {
        SpMachPort *p = &m->ports[i];

        if (!p->recv && p->send_refs == 0 && p->count == 0) {
            memset(p, 0, sizeof(*p));
            p->recv = true;
            return (int32_t)i;
        }
    }
    return SP_MACH_PORT_NAME_INVALID;
}

void sp_mach_reset(void)
{
    SpMachSpace *m = mach_space();

    mach_lock(m);
    memset(m, 0, sizeof(*m));
    mach_unlock(m);
}

int32_t sp_mach_port_allocate(void)
{
    SpMachSpace *m = mach_space();
    int32_t r;

    mach_lock(m);
    r = port_allocate_locked(m);
    mach_unlock(m);
    return r;
}

static bool port_destroy_locked(SpMachSpace *m, int32_t port)
{
    SpMachPort *p;
    uint32_t i;

    if (!mach_port_valid(port)) {
        return false;
    }
    p = &m->ports[port];
    if (!p->recv || p->send_refs > 0) {
        return false; /* outstanding send rights must be deallocated first */
    }
    while (p->count > 0) {
        uint16_t slot = p->queue[p->head];

        m->messages[slot].used = false;
        m->messages[slot].len = 0;
        p->head = (p->head + 1u) % SP_MACH_MSG_QUEUE;
        p->count--;
    }
    p->head = 0;
    p->tail = 0;
    p->recv = false;
    for (i = 0; i < SP_MACH_MAX_SERVICES; i++) {
        if (m->services[i].used && m->services[i].port == port) {
            m->services[i].used = false;
            m->services[i].len = 0;
            m->services[i].port = SP_MACH_PORT_NAME_INVALID;
        }
    }
    return true;
}

bool sp_mach_port_destroy(int32_t port)
{
    SpMachSpace *m = mach_space();
    bool ok;

    mach_lock(m);
    ok = port_destroy_locked(m, port);
    mach_unlock(m);
    return ok;
}

static bool bootstrap_register_locked(SpMachSpace *m, const char *name,
                                      size_t len, int32_t port)
{
    uint32_t i;

    if (name == NULL || len == 0 || len >= SP_MACH_SERVICE_NAME_MAX ||
        !mach_port_valid(port) || !m->ports[port].recv) {
        return false;
    }
    if (memchr(name, '\0', len) != NULL) {
        return false;
    }
    for (i = 0; i < SP_MACH_MAX_SERVICES; i++) {
        SpMachService *s = &m->services[i];

        if (s->used && s->len == len && memcmp(s->name, name, len) == 0) {
            return false; /* duplicate service name */
        }
    }
    for (i = 0; i < SP_MACH_MAX_SERVICES; i++) {
        SpMachService *s = &m->services[i];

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

bool sp_mach_bootstrap_register(const char *name, size_t len, int32_t port)
{
    SpMachSpace *m = mach_space();
    bool ok;

    mach_lock(m);
    ok = bootstrap_register_locked(m, name, len, port);
    mach_unlock(m);
    return ok;
}

static int32_t bootstrap_lookup_locked(SpMachSpace *m, const char *name,
                                       size_t len)
{
    uint32_t i;

    if (name == NULL || len == 0) {
        return SP_MACH_PORT_NAME_INVALID;
    }
    for (i = 0; i < SP_MACH_MAX_SERVICES; i++) {
        SpMachService *s = &m->services[i];

        if (s->used && s->len == len && memcmp(s->name, name, len) == 0) {
            if (!mach_port_valid(s->port) || !m->ports[s->port].recv) {
                return SP_MACH_PORT_NAME_INVALID;
            }
            if (m->ports[s->port].send_refs == UINT32_MAX) {
                return SP_MACH_PORT_NAME_INVALID;
            }
            m->ports[s->port].send_refs++;
            return s->port;
        }
    }
    return SP_MACH_PORT_NAME_INVALID;
}

int32_t sp_mach_bootstrap_lookup(const char *name, size_t len)
{
    SpMachSpace *m = mach_space();
    int32_t r;

    mach_lock(m);
    r = bootstrap_lookup_locked(m, name, len);
    mach_unlock(m);
    return r;
}

bool sp_mach_port_deallocate(int32_t port)
{
    SpMachSpace *m = mach_space();
    bool ok = false;

    if (mach_port_valid(port)) {
        mach_lock(m);
        if (m->ports[port].recv && m->ports[port].send_refs > 0) {
            m->ports[port].send_refs--;
            ok = true;
        }
        mach_unlock(m);
    }
    return ok;
}

static bool msg_send_locked(SpMachSpace *m, int32_t port,
                            const uint8_t *data, size_t len)
{
    SpMachPort *p;
    uint32_t i;
    uint16_t slot = UINT16_MAX;

    if (!mach_port_valid(port)) {
        return false;
    }
    p = &m->ports[port];
    if (!p->recv || p->count >= SP_MACH_MSG_QUEUE ||
        len > SP_MACH_MSG_MAX_BYTES || (len > 0 && data == NULL)) {
        return false;
    }
    for (i = 0; i < SP_MACH_MSG_POOL; i++) {
        if (!m->messages[i].used) {
            slot = (uint16_t)i;
            break;
        }
    }
    if (slot == UINT16_MAX) {
        return false;
    }
    m->messages[slot].used = true;
    m->messages[slot].len = (uint32_t)len;
    if (len > 0) {
        memcpy(m->messages[slot].data, data, len);
    }
    p->queue[p->tail] = slot;
    p->tail = (p->tail + 1u) % SP_MACH_MSG_QUEUE;
    p->count++;
    return true;
}

bool sp_mach_msg_send(int32_t port, const uint8_t *data, size_t len)
{
    SpMachSpace *m = mach_space();
    bool ok;

    mach_lock(m);
    ok = msg_send_locked(m, port, data, len);
    mach_unlock(m);
    return ok;
}

static bool msg_receive_locked(SpMachSpace *m, int32_t port, uint8_t *out,
                               size_t cap, size_t *out_len)
{
    SpMachPort *p;
    SpMachMessage *msg;
    uint16_t slot;

    if (!mach_port_valid(port) || out_len == NULL) {
        return false;
    }
    p = &m->ports[port];
    if (!p->recv || p->count == 0) {
        return false;
    }
    slot = p->queue[p->head];
    msg = &m->messages[slot];
    if (msg->len > cap || (msg->len > 0 && out == NULL)) {
        return false;
    }
    if (msg->len > 0) {
        memcpy(out, msg->data, msg->len);
    }
    *out_len = msg->len;
    msg->used = false;
    msg->len = 0;
    p->head = (p->head + 1u) % SP_MACH_MSG_QUEUE;
    p->count--;
    return true;
}

bool sp_mach_msg_receive(int32_t port, uint8_t *out, size_t cap,
                         size_t *out_len)
{
    SpMachSpace *m = mach_space();
    bool ok;

    mach_lock(m);
    ok = msg_receive_locked(m, port, out, cap, out_len);
    mach_unlock(m);
    return ok;
}

uint32_t sp_mach_port_pending(int32_t port)
{
    SpMachSpace *m = mach_space();
    uint32_t n = 0;

    if (mach_port_valid(port)) {
        mach_lock(m);
        if (m->ports[port].recv) {
            n = m->ports[port].count;
        }
        mach_unlock(m);
    }
    return n;
}
