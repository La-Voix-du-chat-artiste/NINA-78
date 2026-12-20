# NBC2 target-interchange format (reduced host model)

## Status and compatibility

`NBC2` is the versioned format implemented by `src/nbc.c` and `src/vm.c` for
this reference model. It is **not** the repository's hosted `NBC1` format and
does not silently convert hosted `.nbc` files. A host compiler backend must be
added before target programs can be produced. The ABI value is a model identifier
until Gate 0 supplies the real target ABI.

All integer fields are unsigned little-endian unless explicitly described as
signed. No native C struct, host pointer, `size_t`, or `FILE *` is serialized.

## Header (32 bytes)

| Offset | Size | Meaning |
|---:|---:|---|
| 0 | 4 | ASCII `NBC2` |
| 4 | 2 | format version, exactly `2` |
| 6 | 2 | header size, exactly `32` |
| 8 | 4 | ABI identifier; model value `0x314f494e` (`NIO1` little-endian) |
| 12 | 4 | flags, exactly `0` |
| 16 | 4 | code word count, `1..512` |
| 20 | 4 | integer pool count, `0..64` |
| 24 | 4 | string pool count, `0..32` |
| 28 | 4 | local slot count, `0..16` |

The integer pool follows the header. Each entry is a signed 64-bit integer in
little-endian two's-complement form. The string pool follows the integers. Each
string is a `u32` byte length followed by that many bytes; lengths are limited to
128 bytes. Zero padding to a four-byte boundary is required before the code
array, and padding bytes must be zero. The code array contains little-endian
`u32` words. The file must end immediately after the code array: truncation and
trailing data are rejected.

## Reduced instruction manifest

| Opcode | Operands | Operation |
|---|---:|---|
| `PUSH_INT` | 1 pool index | Push an integer |
| `PUSH_NIL` | 0 | Push nil |
| `PUSH_TRUE` / `PUSH_FALSE` | 0 | Push a boolean |
| `PUSH_STR` | 1 pool index | Push a string reference |
| `LOAD_LOCAL` / `STORE_LOCAL` | 1 slot | Load/store a local value |
| `ADD` / `SUB` / `MUL` / `DIV` | 0 | Checked signed 64-bit integer arithmetic |
| `LT` / `EQ` | 0 | Comparison; integer/boolean ordering and value equality |
| `JMP` / `JMP_IF_FALSE` | 1 signed relative word delta | Jump relative to the next instruction |
| `PRINT` | 0 | Pop and emit a value through the VM output callback |
| `HALT` | 0 | Stop successfully; must be the final instruction |

The validator checks every pool index, local slot, operand count, code bound,
and jump target. Jump targets must be instruction boundaries. The VM additionally
checks stack underflow/overflow, step limits, value tags, division by zero,
and signed arithmetic overflow. The current reduced manifest does not emit or
execute calls; `NINAOS_VM_MAX_CALL_DEPTH` is reserved for a later feature
manifest. Local slots start as `nil`, matching the hosted NINA-78 environment;
loading a slot before storing it therefore produces `nil`.

The complete file is capped at 4096 bytes (`NINAOS_NBC2_MAX_FILE_SIZE`). The
per-pool maxima are cumulative
limits, not a promise that every combination of maximum-sized pools fits in
that file. Equality is total across value tags (different tags are unequal);
ordering still requires compatible operand types. A null output callback
discards printed values. Runtime errors are terminal: the VM must be
reinitialized before another run, so a failed instruction cannot be retried
with already-popped operands or repeated output side effects.

## Validation and failure policy

`nbc2_validate()` validates into a temporary image and assigns its output only
on success. `vm_init()` validates again before initializing a VM. Invalid magic,
version, ABI, flags, counts, lengths, padding, offsets, opcodes, jumps, truncated
input, and trailing data return an error without executing instructions. Runtime
failures return `NinaOsStatus`; they do not silently truncate a value or continue
with a partially initialized VM.

Host tests in `tests/test_ninaos.c` cover a valid jumping program, truncated and
corrupt images, wrong version/ABI, trailing data, invalid jumps and pool indices,
unknown opcodes, excessive counts, and runtime stack underflow.
