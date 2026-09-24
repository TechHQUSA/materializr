# Plan: improve Lathe (sketch revolve): live preview, sketch-line axis, flip
_Round 5 (MAX_ROUNDS): every Codex finding accepted; the last one is applied below (see the .PLAN-REVIEW-LOG.md)_

Branch: `feature/lathe-preview-sketch-axis`, from upstream/main.

## Goal
Make the sketch Lathe (the `RevolveOp` popup) work the way Fusion and Onshape
users expect:
- see the swept shape before Apply,
- spin around a line drawn in the sketch (the usual centre line),
- choose which way a partial sweep goes,
- get told when it cannot be built.

Today the preview exists only for Rotate Body. The axis can only be a
construction axis or a world axis. The sweep sense is fixed. A stale
construction axis silently falls back to +Z, and a failed revolve only
prints to stderr.

**Not duplicated.** The user's `2026-09-20-revolve-sketch-ai-tool.md` covers
the AI `revolve_sketch` tool, `RevolveOp::execute` validation, region
selection and the sketch-edit cascade. None of that is changed here, and
`execute`'s accept/reject behaviour stays byte-for-byte the same. That plan
leaves "revolve around a sketch line" and "symmetric" out of its own scope.
This plan takes the sketch line and leaves symmetric out too, because it
needs a serialized field, and that plan warns about `serializeParams`'
`char buf[256]`.

## Approach
1. **Modeling helpers** in `RevolveOp.h/.cpp`, reused by preview, Apply,
   reload and tests:
   - `static TopoDS_Shape RevolveOp::revolveProfile(const TopoDS_Shape& profile, const gp_Ax1& axis, double angleDeg)`:
     - It is exactly today's kernel call: the full branch when
       `|angle - 360| < 1e-6`, otherwise the partial branch, then
       `Build` and `IsDone`. It returns null on failure or exception.
     - `execute` calls it in place of its inline copy (a single source by
       construction).
   - `static TopoDS_Face RevolveOp::largestRevolveProfile(const Sketch&)` is
     the largest-outer-bbox region rule. It is now duplicated in
     `applyRevolve` and `rebuildProfileFromSketch`; both call it instead.
   - `enum class LatheAxisSource { World, Construction, SketchLine }` and
     `struct LatheAxisChoice { LatheAxisSource source = World; int worldIdx = 2; int axisId = -1; int sketchLineId = -1; bool flip = false; }`.
     There is an explicit source, not a priority rule.
   - `bool resolveLatheAxis(const Document&, const Sketch* sketch, const LatheAxisChoice&, gp_Ax1& out)`
     acts on `source`:
     - `SketchLine` maps the line's endpoints through the sketch plane with
       `ElSLib::Value`, origin at the start point, direction start to end.
       It fails for an unknown id, a missing sketch or endpoint, or a length
       under 1e-6 mm.
     - `Construction` uses the axis's own origin and direction. A stale or
       missing id **fails**; it no longer falls back to +Z.
     - `World` maps index 0/1/2 to world X / Z / Y. This is today's mapping,
       so user Y is world Z and user Z is world Y.
     - `flip` negates the direction.

     With `flip` off, the sense is identical to today's popup and to the
     user's plan's R1-2 convention (the raw mapped direction, no negation).
   - `int defaultLatheAxisLine(const Sketch&)` returns the first
     construction line in sketch order, or -1.
2. **Popup** (`renderRevolvePopup`, Lathe branch only; Rotate Body is
   untouched apart from its start angle staying 0):
   - `beginRevolve` starts Lathe at **360°** (Rotate Body keeps 0°).
     - A construction axis captured from the selection sets
       `source = Construction`, as today.
     - **Only when no axis was captured** and the sketch has a
       construction line does it set `source = SketchLine` with
       `defaultLatheAxisLine(sketch)`.
     - Otherwise it keeps `World`.
   - The axis combo gains a "Sketch lines" section for the source sketch,
     construction lines first ("Line N (construction)"). The three sources
     are mutually exclusive through `LatheAxisChoice`. When the chosen line
     is not construction, a hint says that a line through the profile splits
     it, and that making it construction avoids this.
   - A "Flip direction" checkbox appears for angles under 360.
   - Typed and slider angles are validated. Outside (0, 360], the preview
     is cleared and Apply is disabled, with the message "Angle must be
     between 0 and 360°".
   - **Apply is enabled only when** the profile resolved, the axis
     resolved, the angle is valid, a boolean mode has a target body, **and
     the current preview built a non-null solid with volume above 1e-9**.
     The preview is a UI preflight; `RevolveOp::execute` stays unchanged for
     compatibility. Each failed condition shows its own message line in the
     popup.
3. **Live preview of the sweep tool** (not the boolean result, and labelled
   so):
   - It uses its **own** renderer slot, `kLathePreviewId = -7778`, so the
     Push/Pull and Extrude ghost at `-7777` is never touched. Meshing and
     colour are the same as the iop ghost, and Cut mode gets the subtract
     tint.
   - The profile is resolved once in `beginRevolve` via
     `largestRevolveProfile` and cached.
   - The rebuild condition is: the signature changed (axis choice fields,
     angle quantised to 0.05°, and mode), **or** the slot is missing
     (`findSlotByBody(kLathePreviewId) < 0`) while a preview is expected.
     The second case covers a full `rebuildMeshes()` retiring all slots.
   - Coalescing and latency:
     - While the angle slider or input is active, rebuild at most every
       60 ms, and always on release.
     - **Adaptive fallback:** if any one rebuild (revolve plus mesh) takes
       over 50 ms, later rebuilds for this popup session happen only on
       release and on non-slider changes. A drag can then freeze a frame at
       most once, at release.
     - The time is measured with `steady_clock` and logged under
       `--verbose`.
   - Validity: a null result, or one with volume at or below 1e-9, clears
     the ghost, shows "Can't build this sweep: the axis may cross the
     profile or lie across the sketch plane.", and disables Apply (step 2).
   - **Lifecycle:** one `cancelRevolve()` restores the Rotate Body live
     state (as Cancel does today), removes `kLathePreviewId`, and clears the
     cache, signature and `m_revolveActive`.
     - Apply, Cancel and Esc go through it (Apply after its commit).
     - It is added to `cancelAllInteractivePreviews()`, which the save,
       load and session-switch paths and some tool-begin paths call. The
       guard below covers the begins that do not. Background
       autosave opts out via `captureProjectHistory(false)`, so a timer
       never closes the popup.
     - `beginRevolve` calls `cancelAllInteractivePreviews()` first, so
       Lathe never runs beside Extrude or Push/Pull.
     - `beginRevolve` refuses while in sketch mode, with the toast "Finish
       the sketch first", because the guard below would close it at once
       and the cached profile would go stale mid-edit.
   - **Other tools opening mid-Lathe.** Some legacy begins (`beginPattern`,
     `beginThread`, `beginConstructionAxis`, Loft, Patch, context-menu
     begins, ...) do not call the cancel-all. Two layers handle this:
     1. **One authoritative predicate**,
        `bool Application::otherToolActive() const`. It covers every current
        interactive state in `Application.h`:
        - `anyIopActive()`, and `m_extrudeCtl`, `m_ppCtl` and `m_edgeCtl`
          active
        - `m_patternActive`, `m_threadActive`, `m_loftActive`,
          `m_bfillActive`, `m_patchActive`
        - `m_meshTraceSetupActive`, `m_planeOpActive`, `m_axisOpActive`
        - `m_primitivePopupActive`, `m_stlDialogActive`,
          `m_unfoldDialogActive`
        - `m_alignActive`, `m_rotPlaneActive`
        - `m_sketchPatternActive`
        - NOT the multi-transform and sketch-move panels (implementation
          finding, deviating from Codex round 5). Both open from the
          selection alone: two or more bodies with the rotate gizmo, or one
          sketch with its gizmo armed. That is exactly a Rotate Body or
          Lathe selection, so they would close the popup on its first frame.
          Instead both panels **hide while `m_revolveActive`**, which still
          prevents a second transform or a sketch move beside the popup.
        - `m_inSketchMode`

        It deliberately excludes Revolve itself, so it is not
        `anyInteractivePreviewActive()`. It carries a comment requiring any
        new interactive state to be added. `renderRevolvePopup` runs it
        first every frame; when it is true, it calls `cancelRevolve()` and
        returns. Whatever path opened the other tool, Lathe closes within
        one frame, before its Apply can run.
     2. **Central dispatch:** in the requested-interactive-op switch
        (`Application.cpp` ~8164), any pending op other than `None` or
        `Revolve` calls `cancelRevolve()` first when Lathe is active. So a
        future tool dispatched there is covered even before it registers
        in the predicate.
   - **History lock.** `m_revolveActive` joins `anyInteractivePreviewActive()`.
     That locks the History panel (all layouts), touch undo/redo taps and
     the dirty-save guard, and it shows the touch confirm/cancel corner.
     Ctrl+Z's own guard list also gains `m_revolveActive`.
     `confirmActiveAction()` and `cancelActiveAction()` gain explicit Revolve
     branches:
     - confirm runs the popup's Apply path when it is enabled (Rotate Body
       or Lathe), via a shared `commitRevolve()`.
     - cancel runs `cancelRevolve()`.
4. **Failure feedback.** If `pushOperation` returns false, the toast says
   "Lathe could not be built with this axis and profile." It is generic and
   honest: the user's plan explicitly avoids reading `lastError()` after a
   failed push, so no future dependency is claimed. Resolver failures show
   their message in the popup (step 2), and nothing is pushed.
5. **Tests**: new `tests/test_lathe.cpp`, registered in `tests/CMakeLists.txt`.
   - **Kernel.** A 10 x 5 rectangle at radius 20..30, height 5:
     - At 360° about Z, the volume is the Pappus value `2*pi*25*50`.
     - At 90°, the volume is a quarter.
     - The full-sweep threshold is tested on both sides. `360 - 5e-7` takes
       the full branch (4 faces, no caps). `360 - 5e-6` takes the partial
       branch (6 faces).
   - **Op parity.** `RevolveOp` in NewBody mode, with the same inputs, adds
     a body whose volume equals `revolveProfile`'s.
   - **Resolver:**
     - World indices 0/1/2 give directions (1,0,0) / (0,0,1) / (0,1,0);
       this is the user Y/Z swap.
     - A construction axis gives its own origin and direction. A deleted
       axis id returns false.
     - A sketch line on a tilted plane (normal (0,1,1), origin (5,5,5)):
       the origin is the mapped start point, and the direction is parallel
       to the mapped end minus start. An unknown or zero-length line returns
       false.
     - Sketch-line priority beats a set `axisId`.
     - `flip` negates.
     - Sweep sense, stated explicitly: a profile on +X swept 90° about world
       index 2 (world +Y). A right-hand rotation about +Y carries +X toward
       -Z, so the unflipped bbox has `zMax <= 1e-6` and the flipped bbox has
       `zMin >= -1e-6`. Both are asserted.
   - **Default line:** -1 when there is no construction line; the first
     construction line otherwise, even when a normal line comes first.
   - **End to end:** a sketch on the XZ plane with a rectangle whose left
     edge lies on a construction line at x = 0. Resolving that line and
     running `RevolveOp` gives the Pappus volume.
   - **Replay** through the real reload path:
     - Execute a flipped sketch-line-axis `RevolveOp` (90°) in a document.
     - Take its `serializeParams()`.
     - Create a fresh op with `OperationFactory` by `typeId` "revolve", then
       `deserializeParams`.
     - Call `rehydrateFromReload(ReloadState{...}, doc2)` with a
       ReloadState built the way `test_full_replay` / ProjectIO build it,
       including the created-body id, on a second document holding the same
       sketch. Then `execute`.

     The body id, volume and z-sign must match the original. If building a
     ReloadState by hand proves impractical, the test instead saves and
     loads a project with ProjectIO the way `test_full_replay` does. That
     suite is unsandboxed and writes to /tmp.
   - Undo removes the body; redo restores the same volume.
6. **Mutation checks.** Each must turn a named test red:
   - the threshold constant (each direction)
   - the world-index swap
   - the stale-axis fallback restored
   - the sketch-line endpoint order
   - flip not applied
   - default-line flag ignored
   - `largestRevolveProfile` picking the first region instead of the largest
     (needs a two-region sketch in the end-to-end test)
7. **Commands.**
   - `cmake --build build -j8`, then `build/tests/test_lathe`.
   - Full `ctest`, unsandboxed.
   - Gates: em-dash (plus untracked files), double-build, the units audit,
     and the i18n regeneration with a key-parity count that must not drop.
8. **Not headless**, verified by reading: the popup, the ghost lifecycle,
   coalescing, the toast. The final report gives the user a manual
   checklist:
   - each axis source
   - flip
   - Cut tint
   - an invalid angle
   - a stale axis
   - Cancel / Esc / Apply
   - switching tools mid-Lathe
   - switching to pattern / thread / axis / extrude mid-Lathe closes it
   - History panel locked while open
   - touch corner confirm/cancel
   - a slider drag on a large profile (for example, a text-glyph sketch).
     Pass means no visible stall during the drag, apart from at most one at
     release after the adaptive switch.

## Key decisions & tradeoffs
- **No `RevolveOp` format change.** Flip and sketch-line axes are stored as
  the resolved world axis, which the op already serialises. A line moved
  later does not move the revolve, which matches construction axes today
  (no cascade; the user's plan owns that).
- **The ghost is the sweep tool**, like Push/Pull's. Per-frame booleans are
  too slow, and the popup says so ("Preview shows the swept shape").
- **Default axis = first construction line**, which fits Fusion's
  centre-line habit. The flag becomes settable with the construction-toggle
  branch; before that, the default never fires, which is harmless.
- **Stale construction axes now refuse** instead of silently using +Z. This
  is a UI-only behaviour change and intended.

## Risks / open questions
- A non-construction sketch line through the profile splits the region. The
  hint in step 2 covers it, and the fix ships in the construction branch.
- Preview latency on dense profiles is bounded by coalescing and measured.

## Out of scope
- Symmetric or two-sided sweeps, the sketch-edit cascade, region picking,
  `RevolveOp::execute` validation, the AI tool, and Rotate Body changes.
