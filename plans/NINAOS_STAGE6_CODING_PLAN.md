# NINA/OS Stage 6 coding plan — owned bootloader and A/B recovery

**Status:** proposed plan; no implementation is claimed.
**Source:** [`ARISE_OF_NiNoX.md`](../ARISE_OF_NiNoX.md) §8, Stage 6.
**Prerequisite:** Stage 3 measured target image and a project-owned bootloader
route. Stage 5 privilege boundaries must be preserved where applicable.
**Depends on:** [`NINAOS_STAGE3_CODING_PLAN.md`](NINAOS_STAGE3_CODING_PLAN.md),
the [`NINAOS_STAGE0_CODING_PLAN.md`](NINAOS_STAGE0_CODING_PLAN.md) boot-route
decision, and the Stage 5 boundaries where applicable.
**Target:** the exact flash geometry, erase/write alignment, and bootloader
flow from the hardware manifest.

## 1. Objective

Take ownership of the bootloader boundary and implement A/B image slots with
metadata, CRC, boot selection, and rollback. Prove recovery from valid,
corrupt, and interrupted-update cases without bricking the board.

CRC and A/B recovery provide integrity/error detection, not authentication.
Secure boot and anti-rollback are separate requirements.

## 2. Proposed new paths

```text
ninaos/
  boot/
    boot.c              owned bootloader entry and handoff
    ab.c                A/B selection and rollback state machine
    metadata.c          fixed-width on-flash metadata
    crc.c               image/metadata CRC implementation
    flash.c             aligned erase/write/read operations
  include/ninaos/
    ab.h                slot and metadata interface
  linker/
    tab5-boot.ld        bootloader and partition layout
  tools/
    ab_simulate.c       host-side state-machine tests
    make_ab_image.py    host image/metadata packaging helper
  tests/
    ab_recovery_test.c  corruption and interrupted-write tests
```

The exact filenames and host-tool language are proposals; the bootloader must
remain freestanding and must not depend on host tools at runtime.

## 3. Implementation tasks

### 3.1 Owned boot flow

- Replace or explicitly wrap the assisted boot route with a project-owned
  second-stage bootloader.
- Document reset, clock, cache, flash, and handoff responsibilities.
- Validate the selected image before jumping to it and define a safe failure
  path when no valid image exists.
- Preserve the Stage 0–5 memory and privilege layout during handoff.

### 3.2 Flash layout and slot sizing

- Measure the largest supported kernel/VM/shell image from Stage 3 and any
  later additions.
- Derive slot size from image size, metadata, alignment, and erase requirements.
- Check `2 * slot_size + metadata + filesystem <= flash_capacity` before
  committing the layout.
- Do not assume two 256 KB slots are sufficient.
- Reserve bootloader, metadata, fallback, and future filesystem regions
  explicitly.

### 3.3 Metadata and image format

- Define fixed-width, endian-stable metadata with magic, version, generation,
  slot state, image size, and CRC.
- Do not write native C structs or host pointers directly to flash.
- Define metadata alignment and CRC coverage, including a documented policy
  for metadata corruption.
- Package images with a host tool and validate them with the same rules used
  by the bootloader.

### 3.4 Atomic update and rollback state machine

- Define states such as empty, writing, valid, selected, and rolled back, with
  explicit legal transitions.
- Write/erase in the target's required alignment units and handle short
  writes/errors.
- Select a slot only after its image and metadata validate successfully.
- On boot failure or invalid metadata, select the other valid slot according to
  a documented generation/rollback policy.
- Handle power loss at every write/erase/state-transition boundary.
- Ensure a bad new image cannot cause an infinite boot loop without a recovery
  path.

### 3.5 Diagnostics and recovery

- Provide a minimal UART/LED diagnostic path available before the full kernel.
- Define no-valid-image, metadata-corrupt, and flash-error behavior.
- Document how to recover manually if both automatic slots fail.
- Record the final flash map and tested rollback policy.

## 4. Test plan

### 4.1 Host model tests

- Metadata encode/decode round trips and CRC corruption detection.
- Slot-size and flash-layout arithmetic, including overflow checks.
- State-machine tests for valid A, valid B, corrupt metadata, and invalid image.
- Simulated power loss at each write/erase/state-transition step.
- Generation/rollback selection follows the documented policy.

### 4.2 Target failure-injection tests

- Boot valid A and valid B images successfully.
- Inject a corrupt image and verify fallback to the other valid slot.
- Interrupt flash write/erase and verify recovery without a brick.
- Corrupt metadata and verify the documented safe behavior.
- Test no-valid-image and flash-error paths with UART/LED diagnostics.
- Recheck Stage 5 memory/privilege boundaries after boot handoff.

## 5. Acceptance criteria

- [ ] The bootloader boundary is project-owned and documented.
- [ ] A/B slot sizes are derived from measured images and flash capacity.
- [ ] Metadata is fixed-width, validated, and CRC-protected as specified.
- [ ] Valid A/B boot and rollback work on the target.
- [ ] Corrupt image, interrupted write, and no-valid-image tests recover as
  documented without bricking the board.
- [ ] CRC/A-B is not represented as secure boot or anti-rollback.

## 6. Out of scope

- Secure boot signatures, anti-rollback monotonic counters, and a complete
  security audit.
- A general-purpose filesystem or network update service.
- Full NINA-78 hosted runtime features in the bootloader.
- Unattended recovery from physically destroyed flash or unsupported hardware.

## 7. Final handoff

Provide the owned bootloader, flash/partition map, metadata format, A/B state
machine, host packaging tools, and target recovery-test report. Update the
NINA/OS discovery status only after all stage acceptance criteria and the
relevant regression tests are actually green.

## 8. Tab5 research update

- The product page documents 16 MB flash. The M5Stack demo defaults include QIO
  at 80 MHz and a 10 MB factory app partition; that factory layout is not an A/B
  layout and must not be copied as one.
- The ESP32-P4 default SPI Boot flow loads a second-stage bootloader from flash
  into L2MEM. Direct Boot has a documented magic value, but NINA/OS still needs
  its own owned bootloader, measured slot geometry, and recovery tests.

**Revised Stage 6 exit:** confirm actual flash alignment/mapping and boot route,
then derive A/B slots from the measured image. Do not assume two 256 KB slots or
treat CRC/A-B as authentication or anti-rollback.

**DbC contracts (specification predicates):** `require boot_prerequisites: owned_bootloader && measured_image_and_flash_geometry_valid && stage5_boundaries_preserved && flash_geometry_and_boot_route_confirmed; ensure stage6_complete: valid_a_b_boot && corrupt_or_interrupted_update_recovers_without_brick && no_valid_image_has_safe_path && privilege_boundaries_preserved; invariant ab_state: slot_layout_fits_flash && metadata_fixed_width_crc_validated && selected_image_valid && generation_rollback_policy_deterministic && crc_not_treated_as_authentication`.
