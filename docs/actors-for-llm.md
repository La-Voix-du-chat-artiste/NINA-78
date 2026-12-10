# Memo for LLM coders: when to reach for an Actor in NINA-78

Audience: an LLM (or human) about to implement a feature in NINA-78.
Rule of thumb, drawn from measured experience (DEVLOG CP-64 addendum 3):

> **If the feature is a repeated read → modify → write cycle on shared
> state (files, stores, sockets), put each round in an Actor.**
> The actor *is* the garbage collector for that round.

## Why (figures from the Property benchmark, macOS arm64)

100 rounds of "read 100k-key store from disk → update 1k keys → write
back", one process:

| pattern | wall clock | peak RSS | outcome |
|---|---:|---:|---|
| CRuby 4.0.10 PStore (Marshal) | 5 619 ms | 55 MB | ok (GC frees) |
| NINA in-process (monotone arena) | OOM at ~20 rounds | 338 MB and climbing | `SP_ERR_OUT_OF_MEMORY` at the 256 MB cap |
| **NINA `Property.update` (one actor per round)** | **1 391 ms** | **86 MB flat** | ok, 100/100 rounds |

The monotone arena never frees inside one VM — every `Property.new`
decode of a 100k file adds ~15 MB that stays forever. An actor's arena
is destroyed when the actor terminates (`sp_actor_destroy` →
`sp_vm_destroy`), so memory is reclaimed **per unit of work**, not per
process. Actor spawn+drain overhead is noise: 14.8 ms/round with actor
vs 14.9 ms/round in-process.

## How

```ruby
Property.update("data.prp") { |file|
  p = Property.new(file)          # loads in the ACTOR's arena
  p.transaction { |t| t["k"] = v } # one save at commit
}                                 # actor dies -> arena freed
```

Same shape for any actor-sized unit of work: `actor_spawn("Class",
"run")` + `actor_send(h, msg)` + `actor_drain()`, or `array.each { |x|
... }` which spawns one actor per element (100k actors ≈ 65–98 ms,
~290 B marginal each).

## Rules that keep it safe

- **Never share a mutable pointer between actors.** Messages are
  deep-copied between arenas; `Graph`/`Property`/objects are
  `SP_COPY_UNSUPPORTED` across arenas — pass an id/path, rebuild inside
  the actor (that is exactly what `Property.update` does with the path).
- **One owner per file.** Two actors writing the same Property file is
  a race by design (crash-safe via tmp+rename, not lock-free).
- **Batch writes inside the actor.** `p["k"] = v` auto-saves every time
  (O(n²) encodes in a loop); wrap the loop in `p.transaction { |t| ... }`.
- **Blocks are pure scopes**: they see only their parameters and their
  own locals, not the caller's variables. Pass what you need as the
  message.
- Bytecode mode: attached blocks are AST-only (LIM-047) except
  `Array#each`/`Hash#each`; `Property.update` is AST-only (LIM-065).

## When NOT to use an actor

- Pure in-memory computation with no per-round state: the supervisor
  arena is fine and faster (no spawn/drain).
- Tiny messages at very high frequency: `--threads=N` is
  mutex-bound on tiny messages (318 ms vs 74 ms for 100k actors).
