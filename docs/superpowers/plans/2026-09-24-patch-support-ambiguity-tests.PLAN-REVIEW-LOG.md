# Plan Review Log: Patch support-ambiguity tests
Started 2026-09-24. MAX_ROUNDS=5. Model: gpt-5.6-sol (`~/.codex/config.toml` default).

## Round 1 - Codex

1. Material coverage gap: no test proves `supportFor` rejects an explicit face that does not
   carry the edge; changing line 171 to `if (!f.IsNull()) return f;` would pass every test.
   Fix: add an unrelated face to the explicit list and verify it is skipped.
2. Fixture validation can accept mismatched topology: `flangedRim()` accumulates `wall` and
   `flange` across every geometrically matching edge, so two unsewn coincident edges could
   populate both while `rim` belongs to only one. Fix: exactly one candidate edge with exactly
   two ancestors, classified from that same list.
3. Mutation restore via `git checkout --` silently discards any pre-existing change. Fix:
   clean-file precheck, restore from a backup, verify with `git diff --exit-code`.
4. Mutation execution underspecified (no object path, no commands, whole-binary run could
   credit an unrelated failure). Fix: name the object, rebuild `test_patch`, run each expected
   failure with an exact `--gtest_filter` and check the stated assertion.

VERDICT: REVISE

### Claude's response

Accepted all four.
1. Fixture now also returns `base` (the cone's bottom disc, same body, does not carry the rim).
   New test `AnExplicitSupportThatDoesNotCarryTheEdgeIsSkipped` passes `{base, flange}` and
   expects the flat flange result in both sewing orders; mutant M2 (Codex's exact edit) added.
   M2's concrete failure mode is not measured yet, so the plan says to record it and revise the
   test if it does not bite.
2. Fixture counts rim candidates, requires exactly one with exactly two ancestors, and sets a
   `valid` flag checked by the helper (also checks the three faces are distinct).
3. Mutation procedure: precheck, `cp` backup/restore, `git diff --exit-code` afterwards.
4. Object path, build and run commands spelled out; a table names each mutant, the exact test,
   and the predicted failing assertion; failures must be read, not just exit codes.

## Round 2 - Codex

1. The negative-support test can still be vacuous: `base` and `flange` are parallel planar
   faces, so an M2 mutant that uses `base` may produce the same flat cap. Fix: test
   `{base, wall}` and expect the domed wall result.
2. `make ... | grep 'PatchOp.cpp.o'` can report success while a later archive/link step
   failed, leaving the old executable. Fix: log the build, require `make` to exit 0, then grep.

VERDICT: REVISE

### Claude's response

Accepted both. The test now passes `{base, wall}` and asserts a domed cap; either way M2 goes
(base used, or rejected and the ladder falls back), the cap is flat and the area assertion
fails. The mutation build writes a full log, fails on a nonzero `make` exit, then checks the
object was rebuilt.

## Round 3 - Codex

No material defects remain. The revised negative-support test is geometrically
discriminating, and the mutation build now requires successful compilation plus confirmed
`PatchOp.cpp.o` rebuilding before execution.

VERDICT: APPROVED

## Outcome

Converged in 3 rounds. User signed off (2026-09-24, via /goal "do your findings").

## Implementation

All 15 `test_patch` cases pass; full suite 123/123. Mutation checks, each with a full rebuild
of `PatchOp.cpp.o` and restore from backup:

| mutant | killed | failing assertion (as predicted) |
|---|---|---|
| M1 explicit pick ignored | yes | flange pick under "wall sewn first" domed (area 99.2); wall pick under "flange sewn first" flat (28.3) |
| M2 no carries-edge check | yes | cap area 16.3 (a distorted fit against the base face, not a throw) in both orders |
| M3 ambiguous edge treated as bare | yes | `picked.unsupported` 1, `picked.achieved` false |
