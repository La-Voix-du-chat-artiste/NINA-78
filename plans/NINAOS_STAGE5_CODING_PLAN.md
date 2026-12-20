# NINA/OS Stage 5 coding plan — privilege rings, PMP, and ecall gate

**Status:** proposed plan; no implementation is claimed.
**Source:** [`ARISE_OF_NiNoX.md`](../ARISE_OF_NiNoX.md) §8, Stage 5.
**Prerequisite:** Stage 3 shell/VM and a reviewed target memory map. Stage 4
buffer rules are also required if the display is present.
**Depends on:** [`NINAOS_STAGE3_CODING_PLAN.md`](NINAOS_STAGE3_CODING_PLAN.md).
**Target:** the exact ISA privilege model and PMP capabilities; unsupported
hardware is a documented blocker, not a reason to claim success.

## 1. Objective

Define kernel and unprivileged execution rings, enforce memory rules with the
target's available PMP/regions where supported, and mediate unprivileged
requests through a validated `ecall` dispatch table. Prohibited operations
must fail closed in negative tests.

NINA-78 DbC remains a runtime assertion mechanism, not a substitute for
hardware-enforced privilege separation.

## 2. Proposed new paths

```text
ninaos/
  include/ninaos/
    privilege.h         rings, capabilities, and memory policy
    syscall.h           ecall ABI and dispatch interface
    pmp.h               target PMP region configuration
  src/
    pmp.c               hardware-specific PMP setup
    syscall.c           validated ecall entry and dispatch
    privilege.c         capability and object-lifetime checks
    user_shell.c        unprivileged NINA-78 shell entry point
  linker/
    tab5.ld             kernel/user memory regions
  tests/
    syscall_test.c      host dispatch and permission tests
    pmp_model.c         fake-region configuration tests
```

## 3. Implementation tasks

### 3.1 Threat model and memory policy

- Define the assets to protect: kernel code, metadata, stacks, task table,
  driver state, and shared buffers.
- Define kernel/user address ranges, permissions, and ownership for each
  region in the linker map.
- Identify DMA and other bus masters separately from CPU PMP coverage.
- Document cache aliases and shared-buffer synchronization requirements.
- If the target lacks the required PMP/privilege support, stop and record the
  blocker rather than asserting a two-ring OS.

### 3.2 PMP and trap integration

- Configure only the regions supported by the exact hardware.
- Make kernel code read-only and mark non-executable data where the target
  supports it.
- Install the trap/ecall entry without weakening existing Stage 1 trap behavior.
- Preserve a controlled kernel panic/diagnostic path for invalid traps.
- Test region boundaries, overlap, and privilege transitions.

### 3.3 Ecall ABI and dispatch

- Specify a fixed-width, target-ABI-independent call numbering and argument
  encoding.
- Never trust an unprivileged pointer or length. Use validated copy-in/copy-out
  ranges and checked arithmetic.
- Implement a dispatch table with per-call permission/capability checks.
- Define return values, error codes, object lifetimes, and cancellation behavior.
- Route `peek`/`poke`, reboot, and other sensitive operations through explicit
  privileged handlers or deny them to the unprivileged ring.
- Keep the Stage 3 C bootstrap shell's temporary privilege assumption clearly
  separated from the new unprivileged path.

### 3.4 Unprivileged shell and shared resources

- Run the NINA-78 shell in the less-privileged ring after the VM subset is
  stable.
- Expose only approved builtins through the ecall gate.
- Define ownership and cache/DMA protocols for UART, framebuffer, and any
  shared queue.
- Ensure a failed ecall cannot leave a partially modified kernel object.
- Document the distinction between DbC checks and security enforcement in the
  interface documentation.

## 4. Test plan

### 4.1 Host model tests

- Every dispatch entry has an explicit permission policy.
- Invalid call numbers, argument ranges, lengths, and object lifetimes fail
  closed.
- Valid allowed calls succeed and invalid calls do not invoke handlers.
- PMP region model tests cover overlap, boundary, and unsupported-configuration
  cases.

### 4.2 Target negative tests

- An unprivileged attempt to write kernel code/metadata is blocked.
- Invalid ecall arguments and prohibited `peek`/`poke` requests fail cleanly.
- Valid allowed calls still work after negative tests.
- DMA/shared-buffer tests verify the documented ownership and cache protocol.
- Trap and reset paths remain recoverable and diagnosable.

## 5. Acceptance criteria

- [ ] Kernel/user rings and memory regions are explicitly specified.
- [ ] PMP configuration is hardware-validated, or the unsupported-hardware
  blocker is recorded and Stage 5 is not marked complete.
- [ ] The ecall ABI validates all arguments and permissions.
- [ ] Negative target tests prove prohibited accesses fail closed.
- [ ] DMA/cache boundaries are documented and tested where applicable.
- [ ] DbC is documented as distinct from security enforcement.

## 6. Out of scope

- Secure boot, image signatures, anti-rollback, and a complete security audit.
- A full filesystem or network attack-surface hardening program.
- Preemptive scheduling or hosted actor isolation.
- A claim that PMP alone protects every bus master.

## 7. Handoff to Stage 6

Provide the privilege/memory map, ecall ABI, negative-test results, and any
hardware limitations. Stage 6 must preserve these boundaries while adding
boot-image validation and rollback; CRC/A-B alone is not authentication.

## 8. Tab5 research update

- TRM v1.0 documents HP machine/user modes, up to 32 PMP entries, 128-byte
  granularity, OFF/TOR/NAPOT modes, and separate APM/DMA controls. The older
  datasheet lists 16 regions, so the exact chip revision must determine the
  available policy.
- PMP does not protect every DMA master or cache alias. Review APM/DMA ranges and
  shared-buffer ownership before claiming a two-ring OS.

**Revised Stage 5 exit:** revision-matched PMP capabilities, APM/DMA policy, and
negative hardware tests are required; host policy tests alone are insufficient.

**DbC contracts (specification predicates):** `require hardening_prerequisites: pmp_privilege_support_confirmed && memory_map_reviewed && buffer_rules_valid && pmp_revision_capabilities_confirmed && dma_apm_policy_reviewed; ensure stage5_complete: ecall_arguments_and_permissions_validated && prohibited_operations_fail_closed && allowed_calls_still_work && negative_tests_pass; invariant isolation: kernel_code_and_metadata_unwritable_from_user_ring && dma_cache_boundaries_documented && invalid_traps_fail_closed && dbc_not_treated_as_security`.
