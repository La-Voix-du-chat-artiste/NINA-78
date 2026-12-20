# NINA/OS Stage 1 coding plan — vectors and cooperative kernel skeleton

**Status:** proposed plan; no implementation is claimed.
**Source:** [`ARISE_OF_NiNoX.md`](../ARISE_OF_NiNoX.md) §8, Stage 1.
**Prerequisite:** Stage 0 and its Gate 0 hardware manifest.
**Depends on:** [`NINAOS_STAGE0_CODING_PLAN.md`](NINAOS_STAGE0_CODING_PLAN.md).
**Target:** the exact ISA/ABI and boot route recorded in Stage 0.

## 1. Objective

Install a target vector table and a periodic interrupt path, then add a small
cooperative round-robin scheduler with explicit task contexts and owned task
stacks. The result must run without a host operating system.

This stage does not implement preemptive scheduling, hosted actors, NINA-78
bytecode execution, or a full operating-system service layer.

## 2. Proposed new paths

```text
ninaos/
  include/ninaos/
    task.h              task state, context, and stack ownership
    scheduler.h         scheduler API and task identifiers
    trap.h              vector/trap interface
  src/
    trap.c              vector installation and periodic interrupt hook
    scheduler.c         round-robin selection and yield
    task.c              fixed task table and stack management
  start/
    vectors.S           target-specific vector table
  tests/
    scheduler_model.c   host-side deterministic scheduler tests
    trap_model.c        fake interrupt/yield tests
```

The vector assembly and trap encoding must be selected from the actual ISA;
the paths are organizational proposals, not target-specific source claims.

## 3. Implementation tasks

### 3.1 Vector and interrupt foundation

- Install the vector table at the address required by the target.
- Define the periodic interrupt source and its priority/masking rules.
- Keep the interrupt handler short: record the event and request scheduler
  work rather than calling arbitrary task code in interrupt context.
- Define behavior for unexpected traps and nested interrupts.
- Document which operations are legal in interrupt context.

### 3.2 Task representation

- Use a fixed-capacity task table with stable task IDs.
- Give each task an explicit state, entry function/context, stack pointer, and
  stack ownership.
- Align stacks to the target ABI and reserve guard space where supported.
- Define task creation limits and failure behavior without dynamic allocation.
- Provide an idle task so the scheduler always has a runnable context.

### 3.3 Cooperative scheduler

- Implement deterministic round-robin selection over runnable tasks.
- Add explicit `yield` points and define whether a task may be removed while
  running.
- Define interrupt masking/unmasking around scheduler-state transitions.
- Ensure a blocking operation cannot accidentally bypass the scheduler; later
  stages must provide nonblocking or yielding driver APIs.
- Keep the scheduler independent of the hosted `src/scheduler.c` actor
  implementation.

### 3.4 Observability

- Expose a minimal task snapshot for `ps` in Stage 3: ID, state, and scheduling
  position.
- Add a periodic tick counter or test hook so the periodic interrupt can be
  observed without a display.
- Record scheduler invariants and forbidden state transitions in comments or
  interface documentation.

## 4. Test plan

### 4.1 Host model tests

- Two tasks alternate in the expected deterministic order.
- A task that yields is selected again only after the other runnable task.
- A blocked or terminated task is skipped without invalid memory access.
- Task creation beyond the fixed limit fails cleanly.
- Stack alignment and ownership are checked by the model.
- Yield and interrupt-mask transitions preserve scheduler invariants.

### 4.2 Target checks

- The periodic interrupt is observed without a host OS.
- Two target tasks alternate and their snapshots are distinguishable.
- An unexpected trap follows the documented failure path.
- Interrupt masking does not corrupt the runnable queue.
- Reboot/reset returns to the documented initial state.

## 5. Acceptance criteria

- [ ] Vector table and periodic interrupt are installed for the exact target.
- [ ] Two tasks alternate deterministically in round-robin order.
- [ ] Each task has an explicit owned stack and valid state.
- [ ] Yield and interrupt masking rules are implemented and tested.
- [ ] No hosted actor scheduler or OS thread is required.
- [ ] Stage 0 UART can be used to observe the test result.

## 6. Out of scope

- Preemptive timeslicing or priority scheduling.
- Hosted actors, mailboxes, deep copy, supervision, and GC.
- NINA-78 bytecode, shell commands, display, PMP, and A/B boot.

## 7. Handoff to Stage 2

Provide the task/scheduler API, tick hook, task snapshot format, and documented
interrupt/yield rules. Stage 2 must implement time and input on top of these
interfaces without changing scheduler semantics unexpectedly.

## 8. Tab5 research update

- The HP core is documented as 32-bit RISC-V (RV32IMAFC/Zc or RV32IMAFCX by
  document revision); the LP core is RV32IMAC. Do not reuse rv64gc vector or
  trap assumptions.
- Use the exact HP-core CLIC/CLINT and trap rules from the revision-matched
  Espressif reference. The periodic timer source and vector installation remain
  target-specific tasks.

**Revised Stage 1 exit:** the vector/trap report must be tied to the confirmed
ISA/ABI and board revision, in addition to the original scheduler tests.

**DbC contracts (specification predicates):** `require stage0_interfaces_valid: board_interfaces_valid && fixed_task_capacity_defined && isa_abi_report_valid; ensure stage1_complete: periodic_interrupt_observed && two_tasks_alternate_deterministically && unexpected_trap_path_controlled; invariant scheduler_state: task_ids_stable && stacks_owned && runnable_queue_consistent && interrupt_mask_transitions_atomic && no_hosted_actor_scheduler`.
