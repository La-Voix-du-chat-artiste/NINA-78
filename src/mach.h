/* mach.h — in-process Mach-shaped port/message adapter (host subset).
 *
 * A tiny subset of the Mach IPC model: receive-right port names (integers),
 * bootstrap service registration/lookup producing send rights, and FIFO
 * inline byte messages up to SP_MACH_MSG_MAX_BYTES. The transport is the
 * single-process native adapter used by NeXS31 before any cross-process or
 * RV32 implementation: no malloc, no threads, fixed static pools, so all
 * storage obeys the arena-only allocation rule (see Makefile check-alloc).
 */
#ifndef SP_MACH_H
#define SP_MACH_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define SP_MACH_MAX_PORTS 16
#define SP_MACH_PORT_NAME_INVALID ((int32_t)-1)
#define SP_MACH_MSG_MAX_BYTES 1024u
#define SP_MACH_MSG_POOL 64u
#define SP_MACH_MSG_QUEUE 32u
#define SP_MACH_MAX_SERVICES 16u
#define SP_MACH_SERVICE_NAME_MAX 48u

/* Reset the adapter (unit tests / fresh VM). */
void sp_mach_reset(void);

/* Allocate a receive-right port name (0..SP_MACH_MAX_PORTS-1) or
 * SP_MACH_PORT_NAME_INVALID when the port table is exhausted. */
int32_t sp_mach_port_allocate(void);

/* Destroy a receive right: queued messages are dropped and service names
 * pointing at the port are removed. Fails while send rights acquired by
 * lookup are still held (deallocate them first), so port names can be
 * safely recycled without reviving stale send rights. */
bool sp_mach_port_destroy(int32_t port);

/* Register a port under a bootstrap service name (len 1..47, no NUL,
 * no duplicate). */
bool sp_mach_bootstrap_register(const char *name, size_t len, int32_t port);

/* Look up a service name and acquire a send right on its port. Returns
 * SP_MACH_PORT_NAME_INVALID when the name is unknown or its port is dead. */
int32_t sp_mach_bootstrap_lookup(const char *name, size_t len);

/* Drop one send right acquired by lookup; false when none is held. */
bool sp_mach_port_deallocate(int32_t port);

/* Enqueue a copy of the payload (len <= SP_MACH_MSG_MAX_BYTES) on a live
 * port. False on dead port, oversize message, per-port queue full or
 * global message pool exhausted. */
bool sp_mach_msg_send(int32_t port, const uint8_t *data, size_t len);

/* Dequeue the oldest message into out (cap >= message length). False when
 * the port is dead, empty, or cap is too small (message stays queued). */
bool sp_mach_msg_receive(int32_t port, uint8_t *out, size_t cap,
                         size_t *out_len);

/* Number of queued messages on a live port (0 for dead/unknown ports). */
uint32_t sp_mach_port_pending(int32_t port);

#endif /* SP_MACH_H */
