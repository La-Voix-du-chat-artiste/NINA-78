# NINA/OS Stage 2 coding plan — timer, uptime, sleep, and UART input

**Status:** proposed plan; no implementation is claimed.
**Source:** [`ARISE_OF_NiNoX.md`](../ARISE_OF_NiNoX.md) §8, Stage 2.
**Prerequisite:** Stage 1 scheduler and interrupt foundation.
**Depends on:** [`NINAOS_STAGE1_CODING_PLAN.md`](NINAOS_STAGE1_CODING_PLAN.md).
**Target:** the timer and UART peripherals identified by the Gate 0 manifest.

## 1. Objective

Add a hardware-backed time source and a bounded UART receive path. Provide
`uptime_ms()`, a yielding `sleep_ms()`, and a serial input queue without
unbounded allocation or blocking the entire scheduler.

UART input is a serial console input path, not a USB/HID keyboard driver.

## 2. Proposed new paths

```text
ninaos/
  include/ninaos/
    time.h              uptime, sleep, and timer interface
    uart.h              UART transmit/receive interface
    queue.h             fixed-capacity byte queue
  src/
    time.c              monotonic time and sleep policy
    timer.c             hardware alarm/SYSTICK-equivalent driver
    uart.c              UART RX interrupt and transmit integration
    queue.c             fixed-storage ring buffer
  tests/
    time_model.c        fake-clock and overflow tests
    queue_test.c        bound, wraparound, and overflow tests
    uart_model.c        fake RX interrupt tests
```

## 3. Implementation tasks

### 3.1 Timer and monotonic time

- Configure the target timer/alarm using the documented clock and IRQ.
- Maintain a monotonic tick counter with a documented width and overflow
  policy. Never silently wrap into a backward-moving uptime.
- Implement `uptime_ms()` with checked conversion from timer ticks to
  milliseconds, including the target's 32/64-bit arithmetic requirements.
- Implement `sleep_ms()` as a scheduler yield/wait operation, not an
  uninterruptible busy loop.
- Define behavior for zero duration, duration beyond the supported range,
  timer failure, and sleep requested from interrupt context.

### 3.2 UART receive queue

- Initialize UART RX and its interrupt using the Stage 0 board definitions.
- Use a fixed-capacity ring buffer with explicit head, tail, count, and
  capacity invariants.
- Define the overflow policy before implementation. The proposed default is
  to preserve already queued bytes, drop the new byte, and increment an
  overflow counter; any alternative must be reviewed and tested.
- Handle UART framing errors, overruns, and interrupt storms without
  unbounded allocation or recursive interrupts.
- Provide a bounded read API for the Stage 3 shell and a transmit API that
  shares the existing UART driver where practical.

### 3.3 Scheduler integration

- Connect timer events to the Stage 1 scheduler hook.
- Ensure RX and timer handlers follow the interrupt-context rules from
  Stage 1.
- Make sleep/wait states visible in the task snapshot used by `ps`.
- Document how a task resumes after its requested delay or input becomes
  available.

## 4. Test plan

### 4.1 Host model tests

- Fake timer ticks produce monotonic uptime and correct millisecond conversion.
- Counter wrap and oversized sleep requests follow the documented policy.
- Queue wraparound preserves byte order and never exceeds capacity.
- Queue-full behavior follows the selected overflow policy.
- Fake RX interrupts deliver bytes in order and handle errors without memory
  corruption.
- Sleep/yield transitions are visible to the scheduler model.

### 4.2 Target checks

- Uptime advances and can be read over UART.
- A sleeping task yields and resumes after the requested interval.
- Serial input is queued and can be read by a test task.
- Sustained input beyond queue capacity triggers the documented overflow
  behavior without a crash or unbounded memory use.
- Timer and UART interrupts coexist with scheduler operation.

## 5. Acceptance criteria

- [ ] Hardware timer/alarm is configured for the exact target.
- [ ] `uptime_ms()` is monotonic and has tested overflow behavior.
- [ ] `sleep_ms()` yields rather than blocking all tasks.
- [ ] UART RX uses a fixed bounded queue with tested overflow handling.
- [ ] Timer and UART interrupts work with the Stage 1 scheduler.
- [ ] No dynamic allocation is required for the queue or timekeeping state.

## 6. Out of scope

- Line editing, command parsing, or a complete shell.
- USB/HID keyboard support.
- NINA-78 bytecode execution or display output.
- Preemptive scheduling or hosted actor mailboxes.

## 7. Handoff to Stage 3

Provide the time API, UART read/write API, queue overflow semantics, task wait
states, and target test results. Stage 3 must consume these interfaces and must
not introduce a second unbounded input buffer.

## 8. Tab5 research update

- The official pin map lists UART0 RXD0=GPIO38/TXD0=GPIO37 and PC_RX=GPIO7/PC_TX=GPIO6.
  Choose the actual console route and document its clock and baud before enabling
  the RX interrupt.
- The target is 32-bit RISC-V; keep checked tick-to-millisecond conversion and
  do not assume rv64 arithmetic or a particular timer peripheral without the
  revision-matched hardware manifest.

**Revised Stage 2 exit:** console pinout and timer clock must be confirmed, and
UART overflow/timeout behavior must be tested on the selected route.

**DbC contracts (specification predicates):** `require stage1_interfaces_valid: scheduler_tick_valid && interrupt_rules_valid && console_pinout_confirmed && timer_clock_confirmed; ensure time_complete: uptime_monotonic && sleep_yields_and_resumes && invalid_duration_and_timer_failure_explicit; ensure input_complete: uart_queue_bounded && bytes_ordered && overflow_counted; invariant queue_state: 0 < capacity && count <= capacity && head < capacity && tail < capacity && no_dynamic_allocation && interrupt_handlers_follow_stage1_rules`.
