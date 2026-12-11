# Contracts, from an LLM coder's seat — what helped, what cost (CP-74/75 experience)

Audience: LLMs generating NINA-78 code. This is a subjective field
report, not a spec — the normative docs remain `docs/contracts.md` and
`docs/grammar.md`.

## TL;DR

Contracts helped most as a **static, resolve-time discipline on the LLM's
own output**, not as runtime guards during generation. Wrong contracts
fail loudly and early, by name, before any code runs. That is the
anti-hallucination mechanism that actually paid off. Writing contracts
on a still-fluid design was the chore part.

## What worked (aid)

1. **Purity rules are a type checker for contract expressions.** Only
   ivars, params, `result`, `old(...)` and a small whitelist
   (`length`/`size` without args) are allowed. When I generated
   `ensure staged: tracked?(path)` or a local in a clause, the resolver
   answered `SP_ERR_RESOLVE: identifiant ... interdit dans un contrat`
   immediately. One iteration to fix, no runtime debugging.
2. **Reserved-word collisions surface at parse/resolve.** `result`
   as a local name, labels on `ensure` — both refused with exact
   positions. The LLM learns the grammar from errors, not from reading
   docs.
3. **A failed `require` never runs the body** — the Eiffel promise
   held in practice (`examples/account.rb`: failed precondition, balance
   unchanged). When generating method bodies, I could rely on the
   precondition being checked before my code executes.
4. **Contracts as a design skeleton.** Writing the contract first
   (as in `DISCOVERY.md` §42 → `examples/ruckblick.nina`) forced the
   interface to be small and checkable before bodies existed — good
   when the design is settled.

## What cost (chore)

1. **Contracts on a moving design.** Two §42 contracts had to be
   adjusted once bodies existed (label syntax, `result` collision).
   If the shape is still fluid, write the body first, contract second.
2. **Contracts can't express much.** No method calls, no arrays, no
   `each` in clauses. `ensure pushed: remote_watermark >= ...` is not
   writable — the check has to live in the body. Don't fight the
   whitelist; put the check in code and keep the contract on ivars.
3. **Runtime contract cost is real but small** when declared
   (`--contracts=off` exists for benchmarks); the generation-time cost
   is the thinking, not the checking.

## Practical recipe for LLM coders

- Generate the **method signature + contract first**, body second,
  when the interface is stable; body first when exploring.
- Keep contracts on **ivars and params only**; move anything
  callable into the body.
- Expect the resolver to reject impure contracts — treat
  `SP_ERR_RESOLVE` on a clause as a grammar hint, not a bug in your
  logic.
- Use `invariant` for object-level state (`@staged_count >= 0`), and
  remember `old(...)`/`result` are `ensure`-only.
