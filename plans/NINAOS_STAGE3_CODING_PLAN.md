# NINA/OS Stage 3 coding plan — target bytecode, reduced VM, and shell

**Status:** proposed plan; no implementation is claimed.
**Source:** [`ARISE_OF_NiNoX.md`](../ARISE_OF_NiNoX.md) §8, Stage 3.
**Prerequisite:** Stages 0–2, including scheduler, time, and UART input.
**Depends on:** [`NINAOS_STAGE2_CODING_PLAN.md`](NINAOS_STAGE2_CODING_PLAN.md).
**Target:** the exact target ABI and a documented target bytecode format.

## 1. Objective

Add a target-safe bytecode loader and a reduced NINA-78 VM, execute a small
NINA-78 program, and provide a serial shell with explicitly scoped commands.
The stage must prove both language execution and malformed-input handling.

The current host `.nbc` format is not automatically target-ready. This plan
requires a format audit and a versioned target interchange format before target
loading is accepted.

## 2. Proposed new paths

```text
ninaos/
  docs/
    TARGET_BYTECODE.md  target format, ABI, limits, and validation rules
  include/ninaos/
    nbc.h               fixed-width target format declarations
    vm.h                reduced VM interface and limits
    shell.h             serial shell interface
  src/
    nbc_loader.c        bounded target loader and validation
    vm.c                reduced target VM
    values.c            target value representation and checked operations
    shell.c             C bootstrap shell and command dispatch
  tools/
    nbc_validate.c      host-side target-format validator
  tests/
    nbc_loader_test.c   malformed/truncated/offset/jump tests
    vm_golden_test.c    supported-subset semantic tests
    shell_test.c        command and error-path tests
  examples/
    hello.nina          small target test program
```

The host compiler remains in the existing NINA-78 tree. The target loader must
not use hosted `FILE *`, host pointers, or native struct dumps.

## 3. Implementation tasks

### 3.1 Target bytecode format

- Audit `src/codegen.h` and `src/bcfile.c` for endianness, alignment, counts,
  lengths, native arrays, and unsupported host features.
- Introduce a versioned target format, proposed as `NBC2`, or document a
  formally validated conversion from the host format. Do not silently reuse
  `NBC1` as though it were target-safe.
- Specify magic, version, target ABI identifier, endianness, alignment,
  fixed-width fields, string/name encoding, and maximum file/count sizes.
- Specify validation of every offset, method range, block range, relative jump,
  stack depth, and call depth.
- Define truncation and trailing-data policy and reject invalid input before
  executing any instruction.
- Add a host-side validator shared by compiler tests and target-loader tests.

### 3.2 Reduced target VM

- Define the initial opcode/feature manifest; do not infer support from the
  hosted VM's full dependency set.
- Start with literals, locals, arithmetic/comparisons, control flow, calls, and
  the small builtin set required by the test program and shell.
- Define the target value representation, including word-size, alignment,
  `int64_t`, and `double` behavior for the confirmed ISA/ABI.
- Use bounded value stacks and explicit call frames with checked limits.
- Route allocation through a target arena/platform interface with a fixed
  budget and explicit out-of-memory behavior.
- Exclude hosted files, sockets, processes, graphs, properties, and native
  backends from the initial target image.
- Keep contracts and actors out of the first VM unless their target semantics
  and memory cost are separately approved.

### 3.3 Loader and execution path

- Load bytecode from a bounded flash/UART buffer into target-owned storage.
- Validate the complete image before transferring control to the VM.
- Provide explicit errors for bad magic/version, truncation, invalid offsets,
  invalid jumps, excessive counts, and unsupported opcodes.
- Ensure loader failure cannot leave a partially initialized VM running.
- Execute the small `hello.nina` test program and compare its observable output
  with the hosted supported-subset result.

### 3.4 C bootstrap shell

- Implement bounded line input on top of the Stage 2 UART queue.
- Implement `help`, `ps`, `peek`, `poke`, `reboot`, and a `mount` stub.
- `ps` reads the Stage 1 task snapshot; it does not invent actor information.
- `peek`/`poke` are restricted to the privileged C kernel command table at
  this stage. No unprivileged NINA-78 shell security claim is made before
  Stage 5.
- `reboot` calls the platform reset hook and has a documented failure path.
- `mount` returns an explicit unsupported/stub result; it must not report a
  successful filesystem.
- Only after the VM path is stable, migrate selected shell commands to
  NINA-78 and compile them through the reviewed target-format toolchain.

## 4. Test plan

### 4.1 Format and loader tests

- Valid target image loads and executes.
- Truncated, corrupt, wrong-version, wrong-endian, oversized, and trailing-data
  images are rejected according to the specification.
- Invalid method/block ranges, offsets, opcodes, and relative jumps are
  rejected without execution.
- Count/length arithmetic overflow and allocation failure are handled cleanly.

### 4.2 VM and shell tests

- Golden tests cover every opcode/builtin in the initial feature manifest.
- Unsupported hosted features produce explicit errors.
- Stack/call-depth limits and out-of-memory paths fail without memory errors.
- Shell tests cover `help`, `ps`, invalid addresses, `peek`/`poke` privilege,
  `reboot`, and the `mount` stub.
- A NINA-78 test program runs on the target and produces the expected output.

### 4.3 Target checks

- Flash/load a known-good image and observe the program output.
- Load a known-bad image and verify a controlled error, not a crash.
- Exercise shell input overflow and UART/timer concurrency.
- Record target image, bytecode, and RAM size reports for Stage 4 and Stage 6.

## 5. Acceptance criteria

- [ ] A versioned target-safe bytecode format is specified and validated.
- [ ] The reduced VM executes a NINA-78 `.nbc` test program on the target.
- [ ] Malformed bytecode is rejected without a crash or partial execution.
- [ ] The C shell supports the documented commands and explicit error paths.
- [ ] `peek`/`poke` are privileged in the bootstrap shell; no Stage 5 security
  claim is made prematurely.
- [ ] `mount` remains an explicit stub and hosted runtime features are absent.
- [ ] Target image and memory measurements are saved for later stages.

## 6. Out of scope

- Full NINA-78 compatibility, hosted actors, contracts, GC, or all builtins.
- MIPI-DSI/display rendering.
- PMP, ecall, unprivileged shell enforcement, secure boot, and A/B updates.
- A general-purpose filesystem or `mount` implementation.

## 7. Handoff to Stages 4–6

Provide the target format specification, loader/VM feature manifest, shell
interface, golden tests, and measured image/RAM report. Stage 4 consumes the
shell output path; Stage 5 replaces the bootstrap privilege assumption with an
enforced gate; Stage 6 uses the measured image for A/B layout.

## 8. Tab5 research update

- ESP-IDF's Tab5 reference uses the `riscv32-esp-elf-` prefix and the demo
  recommends ESP-IDF v5.5.7. The exact target ABI and `-march`/`-mabi` flags are
  still required before assigning an NBC2 ABI identifier.
- The ESP32-P4 TRM documents external flash/RAM address windows, but the actual
  Tab5 mapping and linker reservations must be measured and reviewed. `NBC2`
  remains a host reference format until a host emitter and target loader pass
  the format gate.

**Revised Stage 3 exit:** target ABI, memory map, host `NBC2` emitter, and target
loader validation are explicit prerequisites; hosted `NBC1` is not target-ready.

**DbC contracts (specification predicates):** `require stages0_2_valid: scheduler_time_uart_valid && target_format_specified && host_validator_available && target_abi_and_memory_map_confirmed; ensure stage3_complete: valid_image_executes && malformed_image_rejected_without_crash_or_partial_execution && shell_commands_valid && peek_poke_privileged && mount_is_explicit_stub && measurements_saved; invariant vm_state: bounded_stacks_and_frames && checked_offsets_jumps_and_allocations && no_host_pointers_or_native_struct_dumps && allocation_budget_enforced`.
