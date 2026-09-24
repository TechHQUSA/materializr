# Sketch: a line-to-line distance dimension must not rotate the line

**Bug (user report, 2026-09-24):** "fix dimensioning, it should not change the angle of a line if
it's line to line."

**Root cause (read, not assumed):**
- Picking two lines that are parallel within 1 degree resolves to a `DistancePointLine` (DPL)
  between ONE endpoint of the second line (B) and the first line (A)
  (`SketchTool::resolveDimension`, `src/modeling/SketchTool.cpp:4315-4371`).
- The solver's DPL correction moves only that point (`SketchSolver.cpp` ~940). That was the
  right call for a point-to-line dimension (`0de3814`: don't drag the reference edge).
- For a line-to-line dimension, "the point" is one end of B. Driving the distance moves that
  end alone, so B pivots about its other end and its angle changes.

Non-parallel pairs give an Angle dimension (matching Fusion/Onshape); that branch is not
touched.

## Semantics

A line-to-line distance dimension holds **both** endpoints of line B at the signed distance
`value` from line A's carrier, on the side recorded at placement. In other words, B lies
parallel to A at that distance. This is the standard CAD reading (a line-line distance implies
parallelism).
- For lines that are already parallel (the normal case: rectangles, polygons, snapped lines),
  driving the value translates B without rotating it.
- A pair picked within the 1-degree tolerance but not exactly parallel is straightened onto
  parallel (at most 1 degree) the first time the dimension drives. Reference dimensions (the
  default when placed) never move anything.

Why both endpoints rather than "translate B by the point's correction": a translation-only
correction has no fixed point when B's measured endpoint is pinned (Fixed, or coincident with
pinned geometry). Each pass re-applies the same correction, and the other endpoint drifts
without bound for the whole iteration budget. Driving each endpoint to its own target is
bounded: it converges when B is free and settles (reported unsatisfied) when it can't.

## Changes

### Data
- `Constraint` (`src/modeling/SketchConstraints.h`) gains
  ```cpp
  // DistancePointLine only: set when the dimension was placed between two
  // LINES, to the line the measured point (entityA) is an end of. Both ends
  // of that line are then held at `value` from entityB's carrier, so the
  // line keeps its angle (it lies parallel at that distance) instead of
  // pivoting about its far end. -1 = point-to-line (only the point moves),
  // and every constraint written before this existed.
  int rigidLineId = -1;
  ```
- `PendingDimension` (`SketchTool.h:28`) gains `int rigidLineId = -1;`. `resolveDimension`'s
  line-line parallel branch sets it to `b.id` (the line owning `candIds[bestPt]`). Every other
  branch leaves -1.

### Solver (`src/modeling/SketchSolver.cpp`)
A private static helper `rigidDplEnds(const Constraint&, const Sketch&, int& other)` returns
true (and the id of B's other endpoint) when all of these hold:
- `rigidLineId >= 0`,
- that line exists,
- `entityA` is one of its endpoints,
- the line is not `entityB`.

Otherwise it returns false, and the constraint is treated exactly as today's DPL.
- **DOF:** a rigid DPL counts **2** equations (distance + parallelism), unless parallelism is
  already implied by other driving constraints. In that case it counts 1:
  - A and B both carry `Horizontal`, or both `Vertical`, or
  - a driving `Parallel` between them exists.

  The counter has no general redundancy detection. Without this rule, dimensioning a rectangle's
  opposite edges would count the parallelism twice.
- **computeError:**
  - Driving rigid DPL: the larger-magnitude of the two residuals. Each is
    `side * signedDist(pt) - value`, for `entityA` and for the other endpoint, using the
    recorded side (`orientX`) for both.
  - Reference, or non-rigid: today's `entityA` residual. So a reference label still
    re-measures the anchored endpoint, and `refreshReferenceValues` is unchanged.
- **applyCorrection:** rigid, move `entityA` by `n * (side*value - s_A)` and the other endpoint
  by `n * (side*value - s_other)`, each to its own target. Non-rigid: unchanged.
- The orientation seeding (first solve) is unchanged: it records the side from `entityA`, and
  the other endpoint uses the same side.

### Tool / app
- New `static Constraint SketchTool::constraintFromPending(const PendingDimension&)`. It returns
  a `Constraint` with the type, entities, `value = measured` and `rigidLineId` set, and
  `isDriving = false`. `applyPendingDimension`'s new-constraint path (~6470) uses it and then
  sets the label offsets, replacing the hand-copied fields. This makes the provenance plumbing
  testable.
- New `static bool SketchTool::sameLineLineDimension(const Sketch&, const Constraint& c,
  const PendingDimension& pd)`. It replaces the `isMirroredDPL` lambda (`Application.cpp:6391`):
  - When both `c` and `pd` carry `rigidLineId >= 0`: the unordered pair
    `{c.entityB, c.rigidLineId}` equals `{pd.entityB, pd.rigidLineId}`. No endpoint-membership
    guessing, so a point-to-line dimension that happens to sit on a line's corner is not
    mistaken for a line-to-line one.
  - When NEITHER carries it (two constraints written before the field existed): the existing
    membership + `linesParallelWithinDimTol` logic.
  - When exactly one carries it: not the same dimension. The unknown side's provenance can't be
    proven, and a point-to-line DPL sitting on a line's corner is exactly the case the old
    membership test confused.
- In the replace branch (~6436), set `c.rigidLineId = pd.rigidLineId`, so a dimension re-picked
  as line-to-line takes the new intent.
- New `static int SketchTool::equivalentGapDistance(const Sketch&, const PendingDimension& pd)`.
  For a line-line `pd` (`rigidLineId >= 0`), it returns the id of an existing DRIVING `Distance`
  constraint when:
  - one of its points is an endpoint of line `pd.entityB` and the other an endpoint of line
    `pd.rigidLineId`, and
  - its segment is perpendicular to line `pd.entityB` within `kDimParallelTolRad`.

  That is a rectangle's own width/height (`Sketch::addRectangle` adds driving `Distance`
  constraints) or a user point-point dim measuring the same gap. Otherwise it returns -1.
  It is only consulted through the selection helper below, and only when no existing
  dimension already matches (a gap can carry both an old line-line DPL and a perpendicular
  point-point `Distance`; converting the `Distance` first would leave two rigid DPLs fighting).
  On a Convert result the matching `Distance` is **converted in place** (same id, so there's
  still exactly one driving constraint on that gap):
  - `type = DistancePointLine`, `entityA = pd.entityA`, `entityB = pd.entityB`,
    `rigidLineId = pd.rigidLineId`;
  - `orientX = orientY = 0` (re-seeded on the next solve);
  - the label offset is set from the placed position, as for a new dimension;
  - `value` and `isDriving` keep the constraint's existing values, and `prefillValue` is that
    value.

  Why convert rather than reuse the `Distance` as-is: a point-to-point `Distance` moves both
  of its points, so editing it would grow a rectangle about its middle, and between two FREE
  lines it would rotate both. Both are what this fix is removing. DOF: the converted rigid DPL
  between two Horizontal (or Vertical) edges counts 1, the same as the `Distance` it replaces,
  so the count doesn't change.
- New selection helper, the one place the ordering lives:
  ```cpp
  struct LineLineTarget { enum Kind { None, Reuse, Convert } kind = None; int id = -1; };
  static LineLineTarget SketchTool::lineLineDimensionTarget(const Sketch&, const PendingDimension&);
  ```
  - For `pd.rigidLineId < 0`: returns None.
  - Otherwise, first any existing DPL `c` with `matchesPendingDpl(sk, c, pd)` gives Reuse(c.id);
  - otherwise `equivalentGapDistance` gives Convert(id);
  - otherwise None.

  `matchesPendingDpl` (also static, also used by the dedupe loop for the DPL type, so the loop
  and the helper can't disagree) is: same `entityA` and `entityB`, or `sameLineLineDimension`.

  Identical ids match regardless of provenance, by design. Same point and same line is the
  same measurement, not an inferred identity, and the existing dedupe policy is to replace
  rather than stack (the re-pick takes over the constraint and adopts its intent, as a swapped
  Angle or Distance adopts the new order). Refusing the match would create a second driving
  constraint on the same point and line, and the two would fight as soon as their values
  differ. The mixed-provenance refusal in `sameLineLineDimension` is for the MIRRORED case,
  where identity itself was being guessed from endpoint membership.

  `applyPendingDimension`:
  - for a line-line `pd`, calls the helper first. On Convert it converts via
    `convertToLineLineDimension` and marks it replaced;
  - on Reuse or None it falls through to the existing dedupe loop, which, using the same
    predicate, finds the Reuse constraint, or creates a new one.
- `dimensionEqualPair` (`Application_Viewport.cpp:229`), DPL case: when `rigidLineId >= 0`,
  return `{entityB, rigidLineId}`. Otherwise keep the existing owner scan.
- "Make equal" (`Application_Viewport.cpp:3378`) converts a dimension to `Equal`; it also sets
  `cn.rigidLineId = -1`. The field has no meaning outside DPL, and every reader checks the type
  first (the solver helper and the pruning rule below).
- Constraint fingerprint (`Application.cpp` ~6576): mix in `rigidLineId`.

### Lifecycle
- `Sketch::pruneOrphanPoints` (`Sketch.cpp:861`): also drop a **DistancePointLine** whose
  `rigidLineId >= 0` names a line that no longer exists (other types ignore the field). A line-to-line dimension whose line was
  trimmed or deleted has lost its meaning; it is dropped like any constraint with a dangling
  entity.
- `CombineSketchesOp::mergeInto` (`CombineSketchesOp.cpp:59-66`): remap `rigidLineId` through
  `id` (every line is copied, so it always maps; a defensive miss sets it to -1).
- Serialization: append a 12th field to all three writers (`ProjectIO.cpp:362` project save,
  `ProjectIO.cpp:1703` `writeSketchBody`, `SketchEditOp.cpp:293` snapshot writer). The single
  reader (`parseSketchBodyImpl`, after the orientation fields, ~779):
  `int rl = -1; c.rigidLineId = (s >> rl) ? rl : -1;`. Legacy shorter lines have the stream
  already failed, so -1 stands. Older builds ignore trailing tokens (the stated append-only
  contract), so they load such a dimension as point-to-line.
- `SketchEditOp` change detection (`SketchEditOp.cpp:~116`): add
  `|| bMatch->rigidLineId != cAfter[i].rigidLineId`, so a provenance-only change still counts
  as an edit (history step and description).

## Tests (`tests/test_sketch_dimension.cpp` unless noted)

`DimFixture(deg)` builds line AB (0,0)-(10,0) and line CD from (0,5) at `deg` off horizontal.

1. **Resolve:** `ParallelLinesGiveDistance_NonParallelGiveAngle` adds
   `EXPECT_EQ(rp.rigidLineId, par.lnCD)`. `PointLineEitherOrderIsDistancePointLine` adds
   `EXPECT_EQ(r.rigidLineId, -1)`.
2. **`constraintFromPending`** carries type, entities, value and `rigidLineId`, with
   `isDriving` false.
3. **`LineLineDistanceTranslatesAParallelLine`:** `DimFixture(0.0f)`. Resolve AB then CD,
   `constraintFromPending`, `isDriving = true`, value = measured + 4. Solve. Expect:
   - both C and D moved by the same vector (1e-3);
   - CD's angle unchanged (1e-4 rad) and length unchanged (1e-3);
   - AB untouched;
   - `solve` returns true.
4. **`LineLineDistanceStraightensANearlyParallelLine`:** `DimFixture(0.5f)`, the same flow.
   Expect CD parallel to AB (1e-4 rad), both endpoints at the target distance (1e-3), and
   AB untouched.
5. **`LineLineDistanceWithAPinnedEndpointStaysBounded`:** as test 3, plus a `Fixed` constraint
   on the measured endpoint. Expect `solve` false (over-constrained) and the other endpoint
   within `|delta| + 1e-3` of where it started. Under a translation-only correction it would
   drift about 500 x delta.
6. **`LineLineDistanceMovesACoincidentNeighbour`:** CD's measured endpoint is coincident with the
   end of a third free line. Expect it to solve, CD parallel, and the coincident partner to
   follow.
7. **`PointLineDistanceStillMovesOnlyThePoint`:** point C with line AB (`rigidLineId` -1),
   driving a new value. D is unchanged.
8. **`ReferenceLineLineDimensionMeasuresTheAnchor`:** a non-driving rigid DPL; after an
   unrelated move of D, the value reads C's distance, and nothing moves.
9. **DOF** (in `tests/test_sketch_dof.cpp`, following its pattern): a rigid DPL between two
   free lines costs 2 DOF; between two `Horizontal` lines it costs 1.
10. **`equivalentGapDistance`:**
    - `addRectangle(...)` with a pick of the bottom and top edges returns the height
      `Distance` id;
    - two free parallel lines with no connecting `Distance` return -1;
    - a non-perpendicular point-point `Distance` between them returns -1.

    Plus a solve test, `ConvertedRectangleHeightMovesOnlyTheTopEdge`:
    - apply the conversion the way `applyPendingDimension` does (extracted as
      `static void SketchTool::convertToLineLineDimension(Constraint&, const PendingDimension&)`,
      used by the app);
    - drive a new value and solve;
    - expect the bottom edge (the reference) unchanged, the top edge translated, and still one
      driving constraint on the gap, with the constraint count unchanged.

    And a free-line solve test, `ConvertedConnectorDistanceKeepsFreeLinesParallel`: two free
    parallel lines with a perpendicular point-point `Distance` between their left ends, the
    line-line pick converts it, driving a new value keeps both lines' angles.
10b. **`lineLineDimensionTarget`:**
    - a gap with BOTH an existing rigid DPL and a perpendicular `Distance`: Reuse of the DPL,
      and the `Distance` is untouched;
    - only the `Distance`: Convert of it;
    - neither: None;
    - a point-to-line `pd` (-1): None even when a convertible `Distance` exists;
    - an existing point-to-line DPL with exactly the ids a line-line pick resolves to: Reuse of
      it. The replace branch then carries the pick's `rigidLineId` (asserted through
      `constraintFromPending`-equivalent adoption: after applying the target the reused
      constraint's `rigidLineId` equals `pd.rigidLineId`). This pins the deliberate
      same-ids-same-dimension rule above.
11. **`sameLineLineDimension`:**
    - the same two lines picked in reverse order (both carrying the field) is the same;
    - a new point-to-line DPL (-1) on a line's corner vs a reversed line-line pick (set) is NOT
      the same;
    - two legacy DPLs (both -1) still match through the old parallel rule.
12. **Pruning:** `removeElement(lnCD)` then `pruneOrphanPoints()` drops the rigid DPL. The same
    with a point-to-line DPL whose line survives keeps it.
13. **Serialization:**
    - `ProjectIO::writeSketchBody` / `parseSketchBody` round trip preserves `rigidLineId`;
    - a hand-written legacy 11-field K line parses with -1;
    - `ProjectIO::save` / `load` of a document with the sketch preserves it (existing pattern at
      ~line 411);
    - a `SketchEditOp` built over before/after snapshots holding a rigid DPL: its
      `serializeWithDocument` output's CONSTRAINT line carries the field, and the after-snapshot
      block parses back with it.
14. **Combine**, through the public path (`mergeInto` is private): a `Document` with two
    sketches, the second holding a rigid DPL. `CombineSketchesOp op; op.setTarget(idA, skA);
    op.addOther(idB, skB, "B", true); op.execute(doc)`. In the merged sketch, the DPL's
    `entityA`/`entityB`/`rigidLineId` name the copied point and lines (matched by
    coordinates).
15. **Make equal** is app code; its one-line field reset is covered by the pruning rule only
    consulting DPL (test 12 adds: an `Equal` constraint with a stale `rigidLineId` is not
    pruned).

## Verification

- Build and run `test_sketch_dimension`, `test_sketch_dim_adjust`, `test_sketch_dof`, and the
  rest of the sketch suites.
- Mutation checks, each with a full rebuild of the touched object (rm the `.o`, save the build
  log, `make` must exit 0, grep for the object), exact `--gtest_filter`, read the failure, and
  restore from a backup:

  | mutant | edit | must fail |
  |---|---|---|
  | M1 | solver ignores `rigidLineId` (point only) | test 3 (CD rotates) |
  | M2 | rigid correction translates both ends by the point's correction instead of each to its target | test 5 (drift) |
  | M3 | `resolveDimension` leaves -1 | test 1 |
  | M4 | reader skips the field | test 13 |
  | M5 | prune ignores `rigidLineId` | test 12 |
  | M6 | `equivalentGapDistance` always -1 | test 10 |
  | M7 | DOF counts 1 always | test 9 |
  | M8 | `sameLineLineDimension` uses only the legacy rule | test 11, the corner case |
  | M10 | `lineLineDimensionTarget` checks `equivalentGapDistance` before existing DPLs | test 10b, the both-present case |
  | M9 | `convertToLineLineDimension` leaves `type = Distance` | `ConvertedRectangleHeightMovesOnlyTheTopEdge` (bottom edge moves) |

- Full build (the app target, for the `Application*.cpp` edits) and full `ctest`.
- Gates: `no_em_dashes`, `no_double_build`, and `units_audit` plus
  `git diff --exit-code docs/units-audit*` (regenerate if line shifts moved rows).
- New code grepped for `\bfar\b|\bnear\b`, and `M_PI` in core files (MSVC, per project memory).
- No `Co-Authored-By: Claude` trailer; branch `fix/dimension-line-line-angle`.

## Risks

- **Straightening:** a line-line pair within 1 degree gets straightened by up to 1 degree when
  first driven. Intended (the dimension implies parallel) and documented above.
- **`equivalentGapDistance` behavior change:** dimensioning a rectangle's opposite edges now
  edits its size constraint instead of adding a second driving dimension. Today that second
  dimension fights the size constraint as soon as a value is typed.
- **DOF rule:** it only recognises H/H, V/V and an explicit Parallel as implied parallelism.
  Other implied cases (e.g. both lines tied through a chain of perpendiculars) over-count by
  one, like any redundant constraint today.

## Out of scope

- The Angle branch for non-parallel pairs.
- General redundancy detection in the DOF counter.

## Addendum (found while implementing test 14): Combine Sketches corrupts geometry

`CombineSketchesOp::mergeInto` (`src/modeling/CombineSketchesOp.cpp:24-46`) builds its
src-to-dst id map as `id[p.id] = p.id = next++;`. That applies to points, lines, circles, arcs
and splines. Since C++17 an assignment's right operand is sequenced before its left, so
`p.id` is already the NEW id when `id[p.id]` is evaluated. The map ends up keyed by dst ids,
and every lookup by a src id misses, or hits an unrelated entry.
- **Measured:** combining a one-line target (ids 1-3) with the `DimFixture` sketch put the
  merged copy of line AB on the target's own points, (50,50)-(60,50), and line CD on AB's
  points.
- **Reach:** any two sketches overlap in ids, since each numbers from 1. So Combine has been
  miswiring the absorbed sketch's lines/circles/arcs/splines, and dropping or misattaching
  its constraints.

The polygon loop already does it right (`int old = g.id; g.id = next++; ... id[old] = g.id;`).

**Fix:** use the same capture-then-assign form in the five loops.

**Test:** the test 14 fixture already catches it. Add
`CombineKeepsTheAbsorbedSketchsGeometry`: a target with overlapping ids, plus a source with a
line (carrying a Horizontal), a circle (Radius), an arc (Radius) and a spline. After `execute`:
- the absorbed line's endpoints, the circle's centre, the arc's centre/start/end, and the
  spline's control points sit at the source's coordinates (the point map);
- each of those constraints survives and its `entityA` names the merged line/circle/arc at
  those coordinates (the element maps).

Splines carry no constraint here; their element id is not observed. Coverage claimed: points,
lines, circles, arcs.

**Mutants:**
- M11: restore the one-liner for lines. The Horizontal is dropped or misattached, and the new
  test fails (test 14's rigid DPL fails too).
- M12: restore it for circles. The circle's Radius fails.
