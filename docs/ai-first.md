# Note to AI coders — why NINA-78 is small on purpose

NINA-78 is **AI-coding first**: the sole developer is a model. The
language is deliberately tiny, and that is a feature, not a gap.

1. **Fewer keywords = fewer hallucinations.** Every construct that
   exists is implemented, tested (29 suites) and documented in
   `docs/grammar.md`. If you emit something outside the grammar, it
   fails loudly at parse time — it never silently does the wrong
   thing. There is no `for`, no `case`, no `rescue` to misremember.
2. **Verbosity costs tokens, not correctness.** Prefer `while`/`each`
   over `for`, `if/elsif` over `case`, actor-crash + supervisor restart
   over exception handling. Longer code, but wrong code is rare and
   obvious.
3. **Actors over threads**: no shared mutable memory, messages are
   deep-copied between private arenas — data races cannot exist.
4. **Contracts over tests**: `require`/`ensure`/`invariant` are
   executed in every method (Eiffel-style DbC).
5. **Arena + per-actor GC over a global GC**: one monotone arena per
   VM, plus per-actor young/old arenas and a conservative local
   mark-sweep (`--actor-gc-bytes`) — memory is bounded per actor,
   `make check-alloc` proves allocation stays in `arena.c`.
6. **Honesty over marketing**: known limits are in
   `docs/limitations.md`, open bugs in `docs/issues.md`. Read them
   before claiming a feature works.
