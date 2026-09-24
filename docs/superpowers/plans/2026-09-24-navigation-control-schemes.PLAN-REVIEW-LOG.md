# Plan Review Log: navigation control schemes
Started 2026-09-24. MAX_ROUNDS=5. Codex thread 01a0d48e-3763-7283-a63a-71bc3a466356.

## Round 1 - Codex

The plan is not ready to implement. The preset research is mostly correct, but the binding model cannot represent Fusion fully, Blender zoom direction is wrong, and several viewport ownership paths will break custom bindings.

1. **High - Fusion 360 is incomplete and cannot be represented by `NavMod`.** Fusion’s default includes `Ctrl+Shift+Middle` drag zoom, but the table says no drag zoom and the single-valued modifier enum cannot express chords ([plan](/Users/laptop/Documents/Coding%20projects/Materialzr/materializr/.worktrees/nav-schemes/docs/superpowers/plans/2026-09-24-navigation-control-schemes.md:15), [Autodesk reference](https://help.autodesk.com/cloudhelp/ENU/Fusion-GetStarted/files/GUID-878489CD-3A23-4303-8450-C2F4F8E410B1.htm)).  
   **Fix:** Replace `NavMod` with a modifier bitmask and bind Fusion zoom to `Ctrl|Shift+Middle`.

2. **High - Blender drag zoom is reversed.** The proposed common implementation makes upward movement zoom in, while Blender’s default vertical interactive zoom moves up to zoom out; SolidWorks moves up to zoom in, so one global sign cannot match both ([plan](/Users/laptop/Documents/Coding%20projects/Materialzr/materializr/.worktrees/nav-schemes/docs/superpowers/plans/2026-09-24-navigation-control-schemes.md:84), [Blender navigation preferences](https://docs.blender.org/manual/en/5.0/editors/preferences/navigation.html), [SolidWorks Zoom In/Out](https://help.solidworks.com/2021/english/solidworks/sldworks/t_zoom_in_out.htm)).  
   **Fix:** Add a per-scheme drag-zoom direction field and test Blender down=in versus SolidWorks up=in.

3. **High - The specificity rule is ambiguous under multiple held modifiers.** `Shift+Ctrl+Middle` matches both Blender pan and zoom, contradicting the claim that ties only arise from duplicate bindings; arbitrary `Pan, Zoom, Orbit` priority also prevents Fusion’s two-modifier zoom ([plan](/Users/laptop/Documents/Coding%20projects/Materialzr/materializr/.worktrees/nav-schemes/docs/superpowers/plans/2026-09-24-navigation-control-schemes.md:27)).  
   **Fix:** Match modifier bitmasks by greatest specificity, then fall back to the zero-modifier binding; reject equal-specificity conflicts.

4. **High - `usesButton(Left)` is too coarse and breaks otherwise valid custom bindings.** A scheme containing only `Ctrl+Left` zoom would disable ordinary unmodified box-select, while `Alt+Left` navigation is always stolen by the existing Alt box-select path ([plan](/Users/laptop/Documents/Coding%20projects/Materialzr/materializr/.worktrees/nav-schemes/docs/superpowers/plans/2026-09-24-navigation-control-schemes.md:68), [viewport box selection](/Users/laptop/Documents/Coding%20projects/Materialzr/materializr/.worktrees/nav-schemes/src/app/Application_Viewport.cpp:5354)). Ctrl+Left also overlaps additive selection and gizmo guards throughout the same file.  
   **Fix:** Base ownership on `resolveNavDrag(Left, current modifiers)` and centralize press-frame arbitration, or prohibit unsupported Left+Ctrl/Alt custom bindings.

5. **High - The touch multi-select toggle will silently alter navigation.** `CtrlForce` mutates `io.KeyCtrl` before camera resolution, so enabling on-screen Multi-Select changes Blender MMB from orbit to zoom, SolidWorks MMB from orbit to pan, and Onshape RMB from orbit to pan ([viewport](/Users/laptop/Documents/Coding%20projects/Materialzr/materializr/.worktrees/nav-schemes/src/app/Application_Viewport.cpp:3526)).  
   **Fix:** Capture physical navigation modifiers before `CtrlForce`, and use a separate selection-only Ctrl value for picker/sketch logic.

6. **Medium - SolidWorks is Windows-correct but not cross-platform-correct.** SolidWorks uses Ctrl+MMB pan on Windows and Command+MMB on macOS; the model has no Super/Command modifier and its label would be wrong on Mac ([Autodesk’s platform-specific preset table](https://help.autodesk.com/cloudhelp/ENU/Fusion-GetStarted/files/GUID-878489CD-3A23-4303-8450-C2F4F8E410B1.htm), [SolidWorks mouse reference](https://help.solidworks.com/2025/english/SolidWorks/sldworks/r_Middle_Mouse_Button.htm)).  
   **Fix:** Add a platform shortcut modifier abstraction or platform-specific SolidWorks binding and label tests.

7. **High - Downgrade/re-upgrade migration can resurrect stale navigation.** The settings writer deliberately preserves unknown newer keys for older builds; an older build can then change `orbitButton`/`panButton` while preserving stale modifier keys, and the proposed `orbitMod` sentinel makes the next new build trust that stale scheme ([settings preservation](/Users/laptop/Documents/Coding%20projects/Materialzr/materializr/.worktrees/nav-schemes/src/io/Settings.cpp:379), [plan migration](/Users/laptop/Documents/Coding%20projects/Materialzr/materializr/.worktrees/nav-schemes/docs/superpowers/plans/2026-09-24-navigation-control-schemes.md:59)).  
   **Fix:** Persist shadow legacy-button values and remigrate when the live legacy pair differs, with an explicit new→old-edit→new regression test.

8. **Medium - Pan-anchor lifetime is tied to unrelated buttons.** Resetting only when no bound button is down leaves a stale pan reference if pan ends while an orbit or zoom button remains held ([plan](/Users/laptop/Documents/Coding%20projects/Materialzr/materializr/.worktrees/nav-schemes/docs/superpowers/plans/2026-09-24-navigation-control-schemes.md:86)).  
   **Fix:** Reset the pan anchor on transition from resolved `Pan` to non-`Pan`, tracking the active pan gesture/button.

9. **Medium - Touch help becomes false after choosing a desktop preset.** The current touch branch always advertises “1-finger drag” orbit, but the plan admits that non-Left schemes remove one-finger orbit without specifying an update to that branch.  
   **Fix:** Either lock touch mode to the Trackpad scheme or make the touch help explicitly report when one-finger orbit is unbound.

10. **Medium - Verification is insufficient for the riskiest behavior.** Pure resolver tests cannot catch selection-on-press, sketch placement, box-select, gizmo ownership, context-menu, or touch-toggle regressions, and the plan offers only code reading for viewport behavior ([plan](/Users/laptop/Documents/Coding%20projects/Materialzr/materializr/.worktrees/nav-schemes/docs/superpowers/plans/2026-09-24-navigation-control-schemes.md:147)).  
    **Fix:** Add a manual interaction matrix for every preset plus Ctrl multi-select, Alt box-select, active sketch tools, gizmos, context menus, touch Multi-Select, and Apply/Close cancellation.

11. **Low - The new test executable has no planned build-system registration.** `tests/CMakeLists.txt` explicitly declares each test target, but the plan never lists that file as a change ([tests CMake](/Users/laptop/Documents/Coding%20projects/Materialzr/materializr/.worktrees/nav-schemes/tests/CMakeLists.txt:846)).  
    **Fix:** Add `test_nav_scheme` to `tests/CMakeLists.txt` with `add_executable`, linking, and `add_test`.

The confirmed baseline bindings are otherwise accurate: Onshape uses RMB rotate and either MMB or Ctrl+RMB pan ([Onshape documentation](https://cad.onshape.com/help/Content/View/view_navigation_and_the_view_cube.htm)); Blender uses MMB orbit, Shift+MMB pan, and Ctrl+MMB zoom ([Blender manual](https://docs.blender.org/manual/en/5.0/editors/3dview/navigate/navigation.html)); SolidWorks’ Windows bindings match the table.

VERDICT: REVISE

### Claude response
- 1 Fusion chord: accepted, modifier bitmask + Fusion Ctrl+Shift+Middle zoom.
- 2 drag zoom direction: accepted. Blender verified from its manual (Vertical: moving up zooms out); per-scheme zoomUpZoomsIn + Invert drag zoom checkbox. SolidWorks/Fusion direction taken from the cited docs (not fetchable here).
- 3 specificity: accepted as exact-match rule for modified bindings, unmodified fallback.
- 4 Left ownership: accepted by prohibiting Ctrl/Alt on Left (sanitize + UI), which keeps every existing Left check valid.
- 5 CtrlForce: accepted, capture physical modifiers first.
- 6 SolidWorks on macOS: rejected. SolidWorks is Windows-only; Ctrl is what its users press, including under virtualisation.
- 7 downgrade migration: accepted, shadow legacy buttons + regression test.
- 8 pan anchor: accepted, reset per resolved action.
- 9 touch help: accepted.
- 10 verification: partly. No GUI launches (project rule); pure helpers are unit-tested and a manual matrix goes to the user.
- 11 CMake registration: accepted.

## Round 2 - Codex

The revision resolves most round-1 findings, but several material contradictions remain.

1. **High - Modifier persistence still clamps valid masks away.** The model defines Alt as `4` and permits bitmask chords, but settings still clamp modifiers to `0..3`; Alt and any Alt-containing chord will be corrupted ([plan](/Users/laptop/Documents/Coding%20projects/Materialzr/materializr/.worktrees/nav-schemes/docs/superpowers/plans/2026-09-24-navigation-control-schemes.md:15), [settings section](/Users/laptop/Documents/Coding%20projects/Materialzr/materializr/.worktrees/nav-schemes/docs/superpowers/plans/2026-09-24-navigation-control-schemes.md:70)).  
   **Fix:** Validate modifiers as a mask within `0..7`, rejecting unknown bits rather than numerically clamping.

2. **High - Drag-zoom direction is not persisted.** `zoomUpZoomsIn` affects preset equality and behavior, but it is absent from the declared CFG/JSON keys and round-trip tests; selecting or customizing Blender direction will be lost after restart ([model](/Users/laptop/Documents/Coding%20projects/Materialzr/materializr/.worktrees/nav-schemes/docs/superpowers/plans/2026-09-24-navigation-control-schemes.md:21), [settings keys](/Users/laptop/Documents/Coding%20projects/Materialzr/materializr/.worktrees/nav-schemes/docs/superpowers/plans/2026-09-24-navigation-control-schemes.md:70)).  
   **Fix:** Add a `zoomDragUpZoomsIn` key to both writers/readers and cover both direction values in CFG and JSON round trips.

3. **High - The `CtrlForce` fix is contradicted by the viewport instructions.** Step 4 captures `navShift/navCtrl/navAlt` before fake Ctrl, but Step 5 still directs `resolveNavDrag` to use `io.KeyShift/io.KeyCtrl/io.KeyAlt`, recreating the original touch Multi-Select bug ([capture](/Users/laptop/Documents/Coding%20projects/Materialzr/materializr/.worktrees/nav-schemes/docs/superpowers/plans/2026-09-24-navigation-control-schemes.md:89), [resolver call](/Users/laptop/Documents/Coding%20projects/Materialzr/materializr/.worktrees/nav-schemes/docs/superpowers/plans/2026-09-24-navigation-control-schemes.md:103)).  
   **Fix:** Explicitly call `resolveNavDrag` and all navigation-ownership helpers with the captured `nav*` values only.

4. **High - `sanitize` converts invalid bindings into dangerous valid ones.** Stripping Ctrl/Alt from `Ctrl+Left Zoom` produces plain `Left Zoom`, stealing selection entirely; stripping Ctrl from `Shift+Ctrl+Left` silently produces `Shift+Left` with different behavior ([plan](/Users/laptop/Documents/Coding%20projects/Materialzr/materializr/.worktrees/nav-schemes/docs/superpowers/plans/2026-09-24-navigation-control-schemes.md:26)).  
   **Fix:** Unbind invalid optional bindings and restore a safe preset/default for invalid required bindings; never rewrite a reserved chord into a less-modified chord.

5. **Medium - `usesButton(Left)` remains incorrect for Shift-only custom bindings.** The UI permits `Shift+Left`, but a scheme with only `Shift+Left Zoom` still makes plain Left look camera-owned and forces ordinary box-select onto Alt even though plain Left resolves to no camera action ([ownership rule](/Users/laptop/Documents/Coding%20projects/Materialzr/materializr/.worktrees/nav-schemes/docs/superpowers/plans/2026-09-24-navigation-control-schemes.md:95), [box-select rule](/Users/laptop/Documents/Coding%20projects/Materialzr/materializr/.worktrees/nav-schemes/docs/superpowers/plans/2026-09-24-navigation-control-schemes.md:99)).  
   **Fix:** Use resolution for the current chord-or distinguish unmodified-Left ownership from any Left binding-in box-select, help, and tool arbitration.

6. **Medium - The modifier UI is underspecified for the new bitmask.** “Modifier combo” does not say which chords are selectable; Fusion requires `Ctrl+Shift`, and a combo containing only the former enum choices cannot display or recreate that preset ([UI](/Users/laptop/Documents/Coding%20projects/Materialzr/materializr/.worktrees/nav-schemes/docs/superpowers/plans/2026-09-24-navigation-control-schemes.md:128)).  
   **Fix:** Enumerate the supported masks in the plan and tests, including `Ctrl+Shift`, with reserved Ctrl/Alt-containing choices omitted for Left.

7. **Medium - Blender’s documented Shift+Ctrl+MMB action is not orbit.** Blender uses that chord for Dolly View, but the revised test explicitly requires fallback to orbit ([plan](/Users/laptop/Documents/Coding%20projects/Materialzr/materializr/.worktrees/nav-schemes/docs/superpowers/plans/2026-09-24-navigation-control-schemes.md:151), [Blender navigation manual](https://docs.blender.org/manual/en/4.0/editors/3dview/navigate/navigation.html)).  
   **Fix:** Either add a second zoom/dolly binding for Blender or explicitly leave the chord unbound and document the unsupported native action; do not assert orbit as matching Blender.

VERDICT: REVISE

### Claude response
All seven accepted: masks validated as 0..7 through sanitize (no numeric clamp); zoomDragUpZoomsIn persisted and round-tripped; every nav decision uses the captured physical modifiers; sanitize unbinds invalid optional slots and resets the scheme for invalid required slots, never downgrading a chord; plainLeftIsCamera / leftChordIsCamera replace usesButton(Left); the modifier combo lists all 8 masks (Left rows: None/Shift); Blender Shift+Ctrl+Middle documented as unsupported (falls back to orbit like any unbound chord), not asserted as Blender behaviour.

## Round 3 - Codex

One material regression remains.

1. **High - `trackpadInput` no longer preserves its existing contract.** The plan changes it to only `m_nav.orbit == {Left, 0}` and omits the current `!materializr::touchMode()` guard ([plan](/Users/laptop/Documents/Coding%20projects/Materialzr/materializr/.worktrees/nav-schemes/docs/superpowers/plans/2026-09-24-navigation-control-schemes.md:116), [current code](/Users/laptop/Documents/Coding%20projects/Materialzr/materializr/.worktrees/nav-schemes/src/app/Application_Viewport.cpp:3983)). This would:

   - Enable click-move-click sticky editing for existing custom `orbit=Left, pan=Right` users, although it currently requires both orbit and pan on Left.
   - Enable sticky mode on touch devices, where the code explicitly warns that a tap would feed both sticky and direct drag, doubling movement.
   - Affect both Push/Pull and Extrude controllers.

   **Fix:** Preserve the exact semantic condition: both primary orbit and primary pan buttons are Left, and touch mode is off; add tests for Trackpad desktop=true, Trackpad touch=false, and legacy `orbit=Left/pan=Right`=false.

All seven round-2 findings are otherwise adequately resolved.

VERDICT: REVISE

### Claude response
Accepted: trackpadStickyDrag(scheme, touch) keeps the exact contract (orbit and pan buttons both Left, touch off), with the three tests requested.

## Round 4 - Codex

No remaining material plan defects found. The revised `trackpadStickyDrag` preserves both the two-Left-button requirement and touch exclusion, with appropriate regression tests. Prior preset, modifier, migration, ownership, persistence, and verification findings are adequately resolved.

Approval applies to plan SHA-256 `2538a019a6a0d9060180850c25afccb2406774b09511664467af0b8e47a64639`.

VERDICT: APPROVED

### Claude response
APPROVED after 4 rounds. Implementing.
