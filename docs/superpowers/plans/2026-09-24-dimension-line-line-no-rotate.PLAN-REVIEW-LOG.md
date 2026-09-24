# Plan Review Log: line-to-line dimension must not rotate the line
Started 2026-09-24. MAX_ROUNDS=5. Model: gpt-5.6-sol (`~/.codex/config.toml` default).

## Round 1 - Codex

Root cause confirmed correct. Findings:
1. High: translating B by the point's correction is a heuristic, not an invariant; with the
   measured endpoint Fixed, repeated translations drift the other endpoint without converging.
   Fix: solver-enforced semantics, and tests with fixed/coincident endpoints.
2. High: the rectangle rationale ignores `addRectangle`'s driving width/height `Distance`
   constraints; an opposite-edge DPL fights them. Fix: reuse/dedupe, and test with
   `addRectangle`.
3. Medium: `isMirroredDPL` guesses line-line provenance from endpoint membership. Fix: compare
   `{entityB, rigidLineId}` when both carry it.
4. Medium: `dimensionEqualPair` scans for the owning line, ambiguous at corners. Fix: use
   `rigidLineId` when set.
5. Medium: trim/delete leaves a stale `rigidLineId`, silently turning a line-line dim into
   point-line. Fix: include it in pruning; test.
6. Medium: the solver test hand-copies `rigidLineId`, so it won't catch the app not copying
   it. Fix: extract PendingDimension-to-Constraint into a tested helper.
7. Medium: the Combine remap is left untested. Fix: add a merge test.
8. Medium: serialization tests don't clearly exercise all three writers. Fix: project
   save/load and SketchEditOp too.
9. Low: SketchEditOp change detection ignores the new field. Fix: include it.

VERDICT: REVISE

### Claude's response

Accepted all nine.
1. Semantics changed to the standard CAD reading: both endpoints of B driven to the signed
   distance (B lies parallel at that distance), each to its own target, so there is no drift
   and it's solver-enforced; computeError uses the worse residual when driving; tests for a
   pinned endpoint (bounded) and a coincident neighbour. DOF counts 2 unless H/H, V/V or a
   Parallel already implies the parallelism (then 1), so rectangles don't flip to
   over-constrained.
2. New `equivalentGapDistance`: a line-line pick between a rectangle's opposite edges reuses
   the rectangle's own driving height/width `Distance` instead of adding a second one; tested
   with `addRectangle`.
3. New `sameLineLineDimension` replaces `isMirroredDPL`, comparing `{entityB, rigidLineId}`
   when both carry it, falling back to the old rule for legacy constraints; corner case tested.
4. `dimensionEqualPair` uses `rigidLineId` when set.
5. Pruning drops a DPL whose `rigidLineId` line is gone; tested.
6. `SketchTool::constraintFromPending` extracted and used by `applyPendingDimension`; tested.
7. `CombineSketchesOp::mergeInto` remap test added.
8. Tests for `writeSketchBody` round trip, legacy line, project save/load, and SketchEditOp
   `serializeWithDocument`.
9. SketchEditOp change detection includes `rigidLineId`.

## Round 2 - Codex

1. High: reusing a point-point `Distance` between free parallel lines brings the rotation back
   (it moves both connected ends). Fix: convert it in place into the rigid DPL, and add a solve
   test with free lines.
2. High: rectangle reuse moves both corners, contradicting "A is the reference"; provenance and
   label are lost. Fix: convert in place and recompute the label offset.
3. Medium: `sameLineLineDimension` still applies the legacy rule when only one side lacks the
   field. Fix: explicit pair when both have it, legacy only when neither, else no match.
4. Medium: "Make equal" converts a DPL to `Equal` without clearing `rigidLineId`, and pruning
   could then drop the Equal. Fix: clear it on conversion; prune only DPL.
5. Low: `CombineSketchesOp::mergeInto` is private. Fix: test through setTarget/addOther/execute.

VERDICT: REVISE

### Claude's response

Accepted all five. The equivalent `Distance` is converted in place (same id) into the rigid
DPL with the placed label offset, through a new tested `SketchTool::convertToLineLineDimension`;
DOF is unchanged because a rigid DPL between H/H or V/V edges counts 1. Solve tests: a converted
rectangle height moves only the top edge; a converted connector keeps free lines parallel.
`sameLineLineDimension` now matches one-known/one-unknown as different. "Make equal" clears the
field; pruning consults it only for DPL (tested). The Combine test goes through the public path.

## Round 3 - Codex

Core solver, lifecycle, serialization and conversion semantics now sound.
1. High: converting an equivalent `Distance` before DPL dedup can leave two rigid DPLs on one
   gap. Fix: reuse an existing matching DPL first; convert only when none exists.
2. Medium: helper tests bypass the ordering in `applyPendingDimension`. Fix: one tested
   selection helper covering the both-present case.

VERDICT: REVISE

### Claude's response

Accepted both. New `SketchTool::lineLineDimensionTarget` (None/Reuse/Convert) owns the
ordering: existing matching DPL first, via `matchesPendingDpl`, which the dedupe loop also
uses so the two can't disagree; then `equivalentGapDistance`. Test 10b covers the
both-present case (Reuse, Distance untouched), plus mutant M10 (swapped order).

## Round 4 - Codex

1. High: `matchesPendingDpl` matches identical ids before the mixed-provenance check, so a
   point-line DPL (C to A) and a line-line pick resolving to the same ids Reuse, and the
   replace path silently turns the point-line dim rigid. Fix: exactly-one-rigid never matches.
2. Medium: the corner test only covers reversed picks. Fix: add the same-order identical-id
   case asserting no Reuse.

VERDICT: REVISE

### Claude's response

Rejected (1) with reasoning, and accepted (2) as a test that pins the chosen behavior instead.
Identical ids are the same measurement (same point, same line), not a guessed identity; the
dedupe's existing policy is replace-don't-stack, and a re-pick adopts the new intent exactly as
the swapped Angle/Distance paths adopt the new order. Refusing the match would put two driving
constraints on the same point and line, which fight as soon as the values differ, a worse
outcome than adopting the latest pick. The mixed-provenance refusal stays where identity is
inferred: the mirrored case. The plan now states this rule explicitly, and test 10b adds the
identical-id case asserting Reuse and adoption of `rigidLineId`.

## Round 5 - Codex

The exact-ID provenance disagreement was the only remaining issue, and the rejection is
justified: an explicit line-line re-pick of the same point/line measurement can reasonably
adopt the new rigid intent while avoiding duplicate driving constraints; the new test pins it.
No other material defects remain.

VERDICT: APPROVED

## Outcome

Converged in 5 rounds. User sign-off: the 2026-09-24 /goal ("fix dimensioning, it should not
change the angle of a line if its line to line").

## Addendum review (after Round 5) - Codex

The addendum (pre-existing Combine Sketches id-map bug) was reviewed on its own. C++17
sequencing claim confirmed; the capture-then-assign fix is correct. One gap: the proposed test
proves the point map only, not the element maps. Fix: assert constraints referencing the
remapped elements, and assign mutants to the tests that observe them.

VERDICT: REVISE

### Claude's response

Accepted: the test now carries a Horizontal on the line and a Radius on the circle and the
arc, asserting each survives with `entityA` at the right merged element; M11 (lines) and M12
(circles) are aimed at it. Splines carry no constraint, so their element map is explicitly not
claimed. Test coverage only; no further round needed.

## Implementation

`test_sketch_dimension` 61/61, `test_sketch_dof` 7/7, `test_sketch_dim_adjust` 9/9; full
suite 123/123 with the app target built; units audit regenerated (pure line shifts).
Mutation checks, each with a full rebuild of the mutated object and restore from backup:

| mutant | killed | failing assertion |
|---|---|---|
| M1 solver ignores rigidLineId | yes | CD rotates: only C moved (dc.y 4, dd.y 0) |
| M2 translate both ends by the anchor's correction | yes | pinned-anchor case: free end flung 2000 (500 passes x 4) |
| M3 resolve leaves -1 | yes | `rp.rigidLineId` -1 |
| M4 reader skips the field | yes | round trip reads -1 |
| M5 prune ignores rigidLineId | yes | dimension kept after its line was removed |
| M6 equivalentGapDistance always -1 | yes | rectangle height not found |
| M7 DOF always 1 | yes | free lines 7 DOF instead of 6 |
| M8 legacy rule only | yes | corner point-line DPL taken for the reversed pick |
| M9 conversion keeps Distance type | yes | top edge stays at 6 |
| M10 convert before reuse | yes | Convert returned when a DPL already existed |
| M11 Combine line map one-liner | yes | the line's Horizontal lost |
| M12 Combine circle map one-liner | yes | the circle's Radius lost |

Deviation from the plan: test 10b's identical-id case asserts Reuse only; adopting
`pd.rigidLineId` happens in the app's replace branch (one line, not unit-testable in core).
