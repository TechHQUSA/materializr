# Plan: sketch construction-geometry toggle
_Round 2: revised after Codex rounds 1-2 (see the .PLAN-REVIEW-LOG.md)_

## Goal
Let the user turn selected sketch lines, circles, arcs and splines into
construction geometry and back. Construction geometry stays in the solver as a
reference, but it never forms profiles, regions or dividers. It must look
different: orange and dashed, as in Fusion 360.

The `isConstruction` flag already exists on every element. `ProjectIO` persists
it (both writers and the reader), and so does `SketchEditOp`. DXF and SVG
export honour it, and so do the wire and region builders, but for splines
only. Nothing ever sets the flag to true. The builders do NOT exclude
construction lines, circles or arcs, from either `buildWires` or the region
divider pass, so a flag set today would change nothing.

## Approach
1. **Model API** (`Sketch.h/.cpp`). Element ids come from one shared counter
   (`m_nextId`), so a single id finds the element in any list.
   - `bool Sketch::isConstructionElement(int id) const` looks up the line,
     circle, arc or spline with that id.
   - `bool Sketch::setConstruction(int id, bool on)` returns true when the
     flag actually changed.
   - `int Sketch::toggleConstruction(const std::set<int>& lines, const std::set<int>& circles, const std::set<int>& arcs, const std::set<int>& splines)`
     **flips every listed element independently**, as Fusion does. Pressing
     it twice restores any mixed selection exactly. Unknown ids are ignored.
     The return value counts the elements whose flag changed (polygon
     metadata is not counted).
   - After the flips, only polygons whose `lineIds` include a changed line
     are resynced: `isConstruction = !lineIds.empty() && every id is a live
     construction line`.
2. **Profile exclusion** (`Sketch.cpp`):
   - `buildWires`:
     - Construction lines are left out of the crossing table (`ok[i] = false`)
       and out of the line-edge loop.
     - Construction circles are skipped, both the full-circle wire and the
       split arcs.
     - Construction arcs are skipped.
   - `buildRegionsUncached`: the divider pass skips construction lines and
     arcs. Splines are already skipped.
   - **Construction-only points must not split real geometry.** Build
     `std::unordered_set<int> refOnly`: points referenced by construction
     elements minus points referenced by any normal element. Polygons count
     as elements: the centre and vertex points of a polygon whose (resynced)
     flag is set count as construction references; otherwise they count as
     normal ones. Standalone
     points keep today's behaviour. The split-candidate scans skip these ids:
     line `onseg`, circle `onPerim`, arc `onarc`, and the spline split loop
     over `coord`. They stay in `coord` so lookups keep working.
3. **Cache and undo keys**:
   - `Sketch::geometryHash`: mix the arc and spline flags. Points, lines and
     circles are already mixed.
   - `SketchRenderer::contentSignature`: mix the line, circle, arc and spline
     flags.
   - The `recordSketchMutation` signature lambda moves verbatim into a
     header-only `src/modeling/SketchEditSignature.h`
     (`inline std::size_t sketchEditSignature(const Sketch&)`), gains every
     element's flag, and gets a unit test. `Application` calls it instead.
4. **Copy paths keep the flag.** Each path reads
   `const bool wasC = src.isConstruction;` BEFORE its `add*`, because `add*`
   can reallocate the vector being iterated and leave `src` dangling. After
   the `add*` it calls `setConstruction(newId, wasC)`. The paths are:
   - mirror (`SketchTool::commitMirror`: lines, circles, arcs, splines)
   - sketch pattern (`Application::updateSketchPattern`: lines, circles,
     arcs)
   - in-sketch duplicate (`Application.cpp` ~2592)
   - copy/paste sketch into a new sketch (`Application.cpp` ~3238)

   `CombineSketchesOp` copies whole structs, so the flag already survives
   there. **Offset results are always normal geometry.** Offsetting a
   construction line is how you get a real edge at a fixed gap. This is
   documented in a comment at the offset commit.
5. **Undo text** (`SketchEditOp::description`): when the constraint diff finds
   nothing, geometry ids are unchanged, and some flag differs, the result is
   "Construction on" (every changed element turned on), "Construction off",
   or "Toggle construction" (mixed).
6. **Input**:
   - `Application::toggleSketchConstruction()` wraps the toggle in
     `recordSketchMutation`. When the count is greater than 0 it publishes
     `SketchEditedEvent{m_activeSketchId}`, so bodies built from the sketch
     re-derive through `cascadeFromSketchEdit`, then calls `markDirty()`.
     When the count is 0 it shows a toast saying nothing was selected.
   - **X** in sketch mode calls it when `!io.KeyCtrl && !io.WantTextInput`.
     No single-letter sketch shortcut exists today.
   - The sketch context menu gets "Toggle Construction" (shortcut hint "X")
     above "Add Constraint", shown when any line, circle, arc or spline is
     selected. The header count adds splines to the curve count. **Touch:** a
     long-press in Select mode already opens this same popup (the
     `allowLongPress` path to `m_sketchCtxMenuPending`), so no separate touch
     button is needed.
   - `SketchTool::selectAll` also selects splines, so Ctrl+A then X covers
     them. Splines already box-select.
7. **Rendering** (`SketchRenderer.cpp`): each of the four draw passes splits
   into normal and construction vertex lists.
   - Normal geometry keeps cobalt.
   - Construction geometry is drawn in orange `(1.0, 0.55, 0.1)` at
     `m_lineWidth * 0.8`, dashed.
   - Dashing is done by a pure header-only helper in
     `src/viewport/SketchDash.h`:
     `void appendDashed(const std::vector<glm::vec2>& poly, float dash, std::vector<glm::vec2>& outSegs)`.
     It walks arc length and emits on and off runs of `dash`, with the phase
     carried across polyline corners and reset for each element.
   - Per element, `dash = min(globalDash, elementLen / 5)`, floored at
     `1e-4`. `globalDash` is the sketch's `getWorldBounds` diagonal / 120.
     The cap stops a distant outlier from making a short element look solid.
   - The selection overlay is unchanged: selected geometry is drawn yellow
     and solid.
8. **Tests**: new `tests/test_sketch_construction.cpp`, registered in
   `tests/CMakeLists.txt`.
   - **Toggle.** A mixed selection flips independently, and a second toggle
     restores it. The count is right. Unknown ids are ignored. The polygon
     flag follows its lines, and an unrelated polygon is untouched.
     `setConstruction` returns false when nothing changes.
   - **Regions.**
     - A rectangle with a construction diagonal gives 1 region (2 when the
       diagonal is normal).
     - A rectangle with all four sides construction gives 0 regions and 0
       wires.
     - A construction circle alone gives 0 regions.
     - A construction circle crossing a real rectangle gives 1 region.
     - A D shape whose arc is construction gives 0 regions.
   - **Points.** A construction line with both endpoints on a real circle's
     rim leaves that circle as ONE wire with ONE edge (without `refOnly`, the
     circle splits into 2 arcs). A construction line ending mid-way on a real
     rectangle side leaves the rectangle's wire at 4 edges.
   - **Cache.** On the same object, toggling an arc and then a closed
     spline each change `buildRegions()` (a stale cache would return the old
     count).
   - **Polygon centre.** A construction polygon whose centre point lies on a
     real line does not split that line: the wire still has 4 edges.
   - **Signature.** `sketchEditSignature` changes when a line, circle, arc or
     spline flag flips, and stays equal for an identical copy.
   - **Copy.** Mirroring through `SketchTool` (`beginMirror`/`commitMirror`,
     headless) keeps the flag for each supported type: line, circle, arc,
     spline. Mix construction and normal geometry, and use enough elements to
     force reallocation. The other three copy paths live in `Application`,
     which is not headless: each is a one-line `wasC` capture plus a
     `setConstruction` call, verified by reading.
   - **Persistence.** A `ProjectIO::writeSketchBody` then `parseSketchBody`
     round trip keeps every flag.
   - **Undo text.** A `SketchEditOp` built from a before and after pair
     describes the change as "Construction on", "Construction off" or
     "Toggle construction".
   - **Dash helper.**
     - A 10 mm line with dash 1 gives 5 segments totalling 5 mm.
     - A corner carries the phase over.
     - A zero-length input gives nothing.
     - A short element next to a large-bounds outlier still yields ≥ 2
       dashes, via the per-element cap exposed as
       `dashFor(globalDash, len)` in the same header.
9. **Mutation checks.** Each mutant must turn a named test red:
   - remove each exclusion, one at a time: line edge, crossing table, circle,
     arc, divider line, divider arc, and the `refOnly` skip on circles and on
     lines
   - drop the arc flag, then the spline flag, from `geometryHash`
   - drop the polygon term from `refOnly`
   - drop a flag from `sketchEditSignature`
   - make the toggle uniform instead of independent
   - drop the polygon resync
   - drop the flag copy in the tested copy path
   - drop the per-element dash cap
10. **Commands and expected results.**
    - Configure and build:
      `cmake -S . -B build -DCMAKE_BUILD_TYPE=Release && cmake --build build -j8`
      must exit 0.
    - Run the new test:
      `build/tests/test_sketch_construction`
      All tests must pass.
    - Run the full suite, unsandboxed:
      `cd build && ctest --output-on-failure`
      Every test must pass, with exactly one more executable than the
      baseline.
    - Repo gates must exit 0:
      - `python3 tools/no_em_dashes.py`, plus a direct scan of untracked
        files
      - `python3 tools/no_double_build.py`
      - `python3 tools/units_audit.py && git diff --exit-code docs/units-audit.md docs/units-audit-allow.txt`
        (regenerate the audit docs; only line shifts may differ)
    - Mutation procedure, for each mutant:
      1. Back up the file.
      2. Apply the edit.
      3. `rm` the object under
         `build/tests/CMakeFiles/materializr_core.dir/__/src/...cpp.o`.
      4. Rebuild with `make` and grep the log for that object.
      5. Run `build/tests/test_sketch_construction --gtest_filter=<named test>`
         and confirm it fails for the expected reason.
      6. Restore from the backup and verify the file matches the backup.
11. **Not headless-testable**, verified by reading and listed in the commit:
    - the renderer signature and draw split
    - the X key routing
    - the context-menu item
    - the `SketchEditedEvent` publish

## Key decisions & tradeoffs
- **Independent flip.** This matches Fusion and makes the operation truly
  reversible for mixed selections.
- **Points are not toggled.** A point flag has no visible or profile meaning.
- **Construction geometry stays selectable, snappable, constrainable and
  trimmable.** Snap and inference code is untouched.
- **Dash length is in sketch units, not pixels.** The static cache path has no
  viewport size. Dashes grow as you zoom in, as Onshape's do.
- **Offset output is normal**, deliberately.
- **Spline click-selection is left alone.** `handleSelectTool` never
  hit-tests splines, but that is a pre-existing gap, not part of this
  feature. Box-select and Ctrl+A reach splines. It is flagged as a separate
  task.
- **No toolbar icon.** The key and the context menu (mouse and touch) are
  enough for now.

## Risks / open questions
- Checked: trim does not call `buildWires`. The callers are the region and
  profile consumers: Push/Pull, extrude, loft, sweep, face ops,
  `ProjectSketchOp`, and the region fill renderer.
- Revolve and sweep axis pickers might want construction lines as axes. That
  belongs to the separate revolve work.
- `refOnly` changes split behaviour only for points owned exclusively by
  construction geometry. A point shared by a construction line and a real
  line is a real junction and still splits.

## Out of scope
- A construction drawing mode (draw directly as construction).
- Revolve axis selection from construction lines.
- A toolbar icon.
- Spline click-selection.
