# Plan Review Log: Patch deterministic support + honest reporting
Started 2026-09-24. MAX_ROUNDS=5. Model: gpt-5.6-sol (`~/.codex/config.toml` default).

## Round 1 - Codex

1. High: ties (within 1e-9) fall back to the first ancestor, preserving order dependence; the
   "only mirror-symmetric" claim is wrong. Fix: secondary order-independent key, or C0 and ask.
2. High: fallback contradicts the UI: an unevaluable candidate scores -1 so another wins, and an
   all-failed case takes the first ancestor, yet the dialog says "the flatter one was followed".
   Fix: an explicit resolution status; never call a fallback "flatter".
3. Medium: `MapShapesAndAncestors` can list one face twice for a seam edge, so a seam looks
   ambiguous. Fix: dedupe by `IsSame`.
4. High: `continuityAchieved()` checks only G1 when G2 was requested. Fix: order-aware check,
   show the curvature error for G2.
5. High: the dialog's `else if` hides the continuity miss whenever an edge is bare, so the
   motivating wedge still shows only the bare-edge line. Fix: render the two independently.
6. Medium: the new UI text still asserts a cause it didn't diagnose. Fix: state the miss, list
   causes as possible.
7. Medium: tests cover only the happy path (no tie, unevaluable normal, degenerate ring, seam
   dedupe, G2 reporting). Fix: add fixtures.
8. Medium: nine samples per edge weight short and long edges equally and double shared
   endpoints. Fix: arc-length sampling, dedupe endpoints, split-edge invariance test.

VERDICT: REVISE

### Claude's response

Measured first: on an hourglass rim (frustum wall + mirrored cone above, equal lean) the old
code domes up (centroid z 13.1) or down (6.9) by sewing order, confirming (1); the cone G2 fit
has g2 1.8e-3 against tolCurv 0.1, so an order-aware check does not change existing results.

Accepted:
1-2. Resolution status `None/Single/Explicit/Flatter/Unresolved`. A clear winner needs a
   1-degree angular margin; ties, unevaluable normals or no ring plane are Unresolved: C0,
   counted in a new `unresolvedEdgeCount()`, and the dialog asks for a pick. "Flatter" is
   reported only when the rule actually decided.
3. `TopExp::MapShapesAndUniqueAncestors` (OCCT's own dedupe).
4. `supportedContinuityMet()` is order-aware (G2 checks g1 and g2); `continuityAchieved()` =
   that plus no bare/unresolved edges; the dialog shows the curvature error for G2.
5. All dialog conditions render independently.
6. Wording now states the miss and lists causes as possible.
7. Added the hourglass tie test (both orders; an explicit pick still resolves it) and a G2
   tight-tolerance test, each with a mutant. Rejected the rest with reasons in the plan: no
   public-API ring through a seam exists, a degenerate ring can't bound a patch, and the
   1-degree margin makes split-edge invariance a non-issue for the ranking. The seam dedupe gets
   a recorded (expected surviving) mutant, M9, so its untested status is explicit.
8. Arc-length sampling with half-open runs per edge (no doubled endpoints); no split-edge test
   (see 7).

Also, found myself: no `M_PI` in core sources (breaks Windows CI per project memory), so a
literal is used. Adaptors are rebuilt per edge, not copied (OCCT 7.6+ made them transient).

## Round 2 - Codex

1. High: the last ladder rung (cold C0) can be reported as successful G1/G2, since it has no
   G1/G2 error to report. Fix: track the order the winning attempt used; add a regression test.
2. High: sampling is uniform in parameter, not arc length, and `max(2, ...)` over-weights tiny
   split edges. Fix: curvilinear sample positions from a global budget.
3. Medium: half-open runs assume consistent edge orientation, which the API does not promise.
   Fix: orientation-independent sampling or geometric endpoint dedupe.
4. Medium: the `continuityAchieved()` comment still says false means "only holds position".
   Fix: document it as whole-boundary achievement.
5. Low: mutant M5 as written would hit the tie guard, not "steepest wins". Fix: negate the
   score and keep the ranking.

VERDICT: REVISE

### Claude's response

Accepted all five.
1. Probed for a live case and found one: a box with top AND front removed (non-planar six-edge
   hole), Tangent requested, default solver: rungs 1-2 fail, the cold C0 rung wins, and today's
   code reports `continuityAchieved() == true` with g1 0. `Fit` now records its order;
   `supportedContinuityMet` is false unless the winning fit was at the requested order. New
   test `APositionOnlyFallbackIsNotReportedAsTangent` (fails before the fix) and mutant M10.
   This is a pre-existing bug in shipped code, not only in the plan.
2-3. `GCPnts_UniformAbscissa` at one global step (total/64) per edge, edges shorter than a step
   contribute their ends, and every point within 1e-7 of one already taken is dropped
   (orientation-independent; shared ends count once).
4. `continuityAchieved()` comment rewritten as whole-boundary, pointing at
   `supportedContinuityMet()`.
5. M5 now negates the angle.

## Round 3 - Codex

1. High: per-edge `GCPnts_UniformAbscissa` restarts on every edge and every sub-step edge adds
   both ends, so splitting still moves the plane. Fix: assemble the ring into a wire and sample
   one `BRepAdaptor_CompCurve` at a fixed count; Unresolved if it won't assemble.
2. High: a position-only fallback still shows zero tangency/curvature errors next to "the error
   is shown above". Fix: expose that continuity was not evaluated and say so.
3. Medium: the "midpoint" is the pcurve's parameter midpoint, not the arc-length one. Fix: find
   the half-length parameter with `GCPnts_AbscissaPoint`.
4. Low: the G2 test doesn't assert its premise (`g2Error() > tolCurv`, no bare/unresolved
   edges). Fix: assert it first.

VERDICT: REVISE

### Claude's response

Accepted all four.
1. `ringPlaneNormal` now builds one wire (`BRepBuilderAPI_MakeWire` from the unordered list),
   samples 64 arc-length-uniform points along `BRepAdaptor_CompCurve`; a ring that won't
   assemble returns no normal, so its ambiguous edges are Unresolved (ask, don't guess).
2. New `fellBackToPosition()`; on a fallback the dialog shows the gap only plus "No tangent
   surface was found; the hole is filled, held in position only.", never measured-looking
   zeros; the ladder-exit test asserts it.
3. `flatness` takes the half-length parameter on the 3D curve and requires SameParameter so the
   pcurve shares it; otherwise -1 (Unresolved).
4. The G2 test asserts its premise (`!fellBack`, `g1 < tolAng`, `g2 > tolCurv`, no bare or
   unresolved edges) with ASSERTs before the two flags.

## Round 4 - Codex

1. High: `MakeWire::Add(list)` can return a partial wire with `IsDone()` true; closure is not
   checked. Fix: require `WireDone`, a closed wire, and every input edge used.
2. Medium: "No tangent surface was found" is false when curvature was requested. Fix:
   continuity-neutral wording.
3. Medium: Position requests still show a meaningless tangency value. Fix: gap only for
   Position, +tangency for Tangent, all three for Curvature.
4. Low: `GCPnts_UniformAbscissa(cc, 64)` double-weights a closed wire's start point. Fix: take
   65 and drop the last, or weaken the invariance claim.

VERDICT: REVISE

### Claude's response

Accepted all four: `Error() == WireDone` plus an edge-count and `IsClosed` check (otherwise no
normal, so ambiguous edges are Unresolved); neutral fallback wording; per-continuity metric
lines; 65 samples with the duplicate end dropped, and the invariance claim narrowed to "sample
phase only".

## Round 5 - Codex (MAX_ROUNDS reached)

Medium: a requested-order fit whose every edge is bare or unresolved (the hourglass tie, an
all-unsupported ring) carries no G1/G2 constraint, yet `fellBackToPosition()` is false and the
dialog shows tangency `0.00 deg` beside "holds position only". Fix: count constrained edges;
treat continuity as measured only when that count is nonzero and there was no fallback.
All four round-4 findings otherwise resolved.

VERDICT: REVISE

### Claude's response

Accepted: `Fit::constrained` counts edges given a real G1/G2 constraint, and new
`continuityMeasured()` = requested > C0, the winning fit at that order, and `constrained > 0`.
The dialog shows only the gap unless continuity was measured. The hourglass and ladder-exit
tests assert `continuityMeasured()` false, and the G2 test asserts it true as a premise.

## Outcome

Loop capped at MAX_ROUNDS=5 without a final APPROVED. No disagreement remains: every finding
across the five rounds was accepted, and round 5's single finding was folded in without a sixth
review. Rounds 1-4 each ended with Codex confirming the previous round's points resolved. User
sign-off to implement: the 2026-09-24 /goal ("do your findings").

## Implementation

18/18 `test_patch`, full suite 123/123, app target builds. `docs/units-audit*` regenerated: pure
line shifts plus two new dialog rows covered by the existing `"Gap %.4f mm"` allowance.
Mutation checks (full rebuild of `PatchOp.cpp.o` each, restore compared against a backup):

| mutant | result | failing assertion |
|---|---|---|
| M4 first ancestor again | killed | "wall sewn first": `unresolved`/`ambiguous` counts, area |
| M5 steepest wins | killed | both orders dome (area 99.2) |
| M6 tie guard removed | killed | hourglass: `unresolved` 0, `ambiguous` 1 |
| M7 ambiguous not counted | killed | `ambiguous == 1` sees 0 in both orders |
| M8 G2 arm checks g1 only | killed | `supportedContinuityMet()` / `continuityAchieved()` true |
| M9 non-unique ancestors | survived (expected) | none: no public-API ring through a seam; documented as untested |
| M10 fit order not checked | killed | `fellBackToPosition()` false, `supportedContinuityMet()` true |
