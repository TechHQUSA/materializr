# Plan Review Log: sketch construction toggle
Started 2026-09-24. MAX_ROUNDS=5. Codex thread 01a0d475-f881-70a1-95b0-7ff52992bdf7.

## Round 1 - Codex

Material issues:

1. **High - linked bodies remain stale after toggling.** The plan only calls `markDirty()`, but profile-changing edits require `SketchEditedEvent`/`cascadeFromSketchEdit`; `markDirty()` does not rebuild extrudes or push/pulls.  
   **Fix:** After a successful toggle, publish `SketchEditedEvent{m_activeSketchId}` exactly as point-drag and Properties mutations do.

2. **High - splines are not normally selectable.** [SketchTool.cpp](/Users/laptop/Documents/Coding%20projects/Materialzr/materializr/.worktrees/construction/src/modeling/SketchTool.cpp:2290) omits splines from `selectAll()`, and `handleSelectTool()` only hit-tests points, lines, circles, and arcs; users can only obtain spline selection through box-select.  
   **Fix:** Add spline hit-testing/toggling to `handleSelectTool()`, include splines in `selectAll()`, and test click/Ctrl-click/select-all selection.

3. **High - copying construction geometry silently converts it back into profile geometry.** Duplicate, mirror, pattern, and offset paths call `addLine/addCircle/addArc/addSpline`, whose constructors force `isConstruction=false`; mirrored or patterned references can therefore unexpectedly create regions.  
   **Fix:** Preserve source flags in duplicate, mirror, and pattern operations, and explicitly define/test whether offset results inherit construction status.

4. **Medium - the “toggle” is not reversible for mixed selections.** `{on, off}` becomes `{on, on}`, then `{off, off}` rather than returning to `{on, off}`; this also contradicts the stated Fusion behavior and the claim that a second press reverses the first.  
   **Fix:** Flip every selected element independently, or rename the operation to “Set Construction/Normal” and expose the target state explicitly.

5. **Medium - global polygon synchronization creates unrelated mutations.** Even an all-unknown selection can rewrite polygon flags; `all_of` on an empty `lineIds` list also evaluates true, and missing line IDs have unspecified behavior. That violates “unknown ids are ignored” and makes the returned change count misleading.  
   **Fix:** Recompute only polygons containing changed line IDs, require a nonempty complete set of live lines, and specify whether polygon metadata changes count toward the result.

6. **Medium - “construction points cannot affect regions” is assumed, not established.** Keeping every defining point in `coord` lets construction-only endpoints and control points split normal lines, circles, arcs, and splines; coincident points with different IDs can introduce zero-length subedges and alter graph traversal.  
   **Fix:** Exclude points referenced exclusively by construction geometry from split candidates, or geometrically deduplicate split nodes and add coincident/T-junction regression tests.

7. **Medium - the feature has no bare-touch entry point.** `X` and a right-click popup do not make the toggle reliably reachable in the repository’s touch layouts, despite those layouts already needing viewport action buttons for keyboard-only operations.  
   **Fix:** Add the toggle to the touch selection action bar or another shared touch-accessible menu.

8. **Medium - global bounds can make “dashed” geometry appear solid.** One remote point or large element inflates `boundsDiagonal / 120`, so short construction elements can be shorter than a single dash.  
   **Fix:** Cap dash length per element to a fraction of that element’s arc length and test a short element beside a distant outlier.

9. **Medium - verification skips the most failure-prone integration paths.** The plan explicitly leaves renderer-cache and application-mutation signatures untested, and has no test for body cascade, shortcut routing, spline selection, copy preservation, or touch access.  
   **Fix:** Extract signatures into testable pure helpers and add focused tests for selection, cascade dispatch, flag-preserving copies, and renderer invalidation.

10. **Low - the context-menu header lies for spline-only selections.** It can report “0 points, 0 lines, 0 curves” while showing an enabled construction action.  
    **Fix:** Count splines as curves or report them separately.

VERDICT: REVISE

### Claude response
- 1 cascade: accepted, publish SketchEditedEvent.
- 2 spline selection: partly. selectAll gains splines; click hit-test is a pre-existing gap, out of scope (box-select + Ctrl+A reach splines).
- 3 copy paths: accepted for mirror, pattern, duplicate, sketch copy; offset output deliberately normal.
- 4 toggle semantics: accepted, independent flip.
- 5 polygon sync: accepted, only polygons touching changed lines, non-empty + all live.
- 6 construction-only points: accepted, refOnly skip in split scans + tests.
- 7 touch: rejected. Select-mode long-press already opens the SketchContextMenu popup (allowLongPress path).
- 8 dash cap: accepted, per-element cap.
- 9 tests: signature extracted to SketchEditSignature.h and tested; renderer/key/menu/event verified by reading (GL + Application not headless).
- 10 header count: accepted.

## Round 2 - Codex

Remaining material issues:

1. **High - the copy instructions risk iterator invalidation.** Mirror, pattern, and in-sketch copy iterate a live element vector, call `add*()` on that same vector, then would read `src.isConstruction`; reallocation invalidates the source reference.  
   **Fix:** Capture `const bool wasConstruction` before `add*()`, then apply it to the returned ID.

2. **Medium - spline region-cache coverage is still missing.** The plan adds spline flags to `geometryHash`, but only tests/mutates the arc flag; forgetting the spline mix would leave cached regions stale when toggling a closed spline.  
   **Fix:** Add a closed-spline same-object cache test and a mutant that removes the spline flag from `geometryHash`.

3. **Medium - `refOnly` ownership is underspecified for polygons.** A polygon center is referenced only by `SketchPolygon`, not its generated lines; when all polygon edges become construction, that center can remain a split candidate and still alter normal geometry.  
   **Fix:** Explicitly classify polygon center/vertex references using the derived polygon flag, then subtract every point referenced by normal geometry.

4. **Medium - copy verification is conditional and covers only one changed path.** “Test mirror, or pattern, or the smallest reachable path” can leave three modified paths unverified, precisely where source-reference invalidation and forgotten element types are likely.  
   **Fix:** Require deterministic tests for mirror, pattern, in-sketch copy, and whole-sketch copy for every geometry type each path supports.

5. **Low - the verification contract still lacks executable commands and expected totals.** The plan lists tests and manual mutants but not the actual build/CTest commands or how the mutation checks are performed.  
   **Fix:** Add exact configure/build/test commands, expected passing results, and either a mutation script or explicit manual mutation procedure.

VERDICT: REVISE

### Claude response
- 1 iterator invalidation: accepted, capture wasC before add*.
- 2 spline cache: accepted, closed-spline cache test + mutant.
- 3 polygon refOnly: accepted, polygon centre/vertices classified by resynced polygon flag, test + mutant.
- 4 copy tests: partly. Mirror is headless and tested for all four types with reallocation; pattern, in-sketch duplicate and sketch copy live in Application (not headless), one-line changes verified by reading.
- 5 commands: accepted, added exact build/test/gate/mutation procedure.

## Round 3 - Codex

No material blockers remain. The plan now covers profile exclusion, cache invalidation, undo, body cascade, copy semantics, iterator safety, touch access, rendering, and targeted verification.

Two non-blocking improvements:

- Derive polygon construction state from live `lineIds` inside `refOnly` rather than trusting a potentially inconsistent serialized polygon flag.
- Use `cmake --build build --target materializr_core` in mutation checks instead of generator-specific `make` and object-file paths.

VERDICT: APPROVED

### Claude response
APPROVED. Adopting both non-blocking notes: refOnly derives a polygon's construction state from its live lineIds (not the stored flag), and mutation rebuilds use `cmake --build build --target materializr_core`.
