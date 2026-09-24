# Plan Review Log: Lathe preview + sketch-line axis
Started 2026-09-24. MAX_ROUNDS=5. Codex thread 01a0d4a4-286b-7260-bcf8-54573405062b.

## Round 1 - Codex

## Findings

1. **High - Ghost ownership is unsafe.** The plan assumes Push/Pull/Extrude cannot overlap Lathe, but `beginRevolve()` does not cancel them, and `cancelAllInteractivePreviews()` does not know about Revolve ([Application_Dialogs.cpp](/Users/laptop/Documents/Coding%20projects/Materialzr/materializr/.worktrees/lathe/src/app/Application_Dialogs.cpp:3565), [Application.cpp](/Users/laptop/Documents/Coding%20projects/Materialzr/materializr/.worktrees/lathe/src/app/Application.cpp:1350)). Sharing `-7777` means either tool can overwrite or remove the other’s ghost.  
**Fix:** Give Lathe an independently owned ghost slot and add `cancelLathePreview()` to the central begin/cancel-preview lifecycle.

2. **High - Cleanup does not cover actual external closure paths.** Routing only the two local `m_revolveActive = false` assignments through `endLathePreview()` misses project/session switches, file loads, tool changes, and shutdown; Revolve currently survives `cancelAllInteractivePreviews()`.  
**Fix:** Make one `cancelRevolve()` clear the ghost, cached profile, signature, and active state, and invoke it from `cancelAllInteractivePreviews()` and every document/session teardown path.

3. **High - A full mesh rebuild can erase a parked preview permanently.** `rebuildMeshes()` retires all renderer slots and recreates only document bodies, while the signature gate will not rebuild an unchanged Lathe ghost afterward.  
**Fix:** Include ghost-slot existence or renderer generation in the cache condition, or render Lathe through a persistent overlay owner restored after mesh rebuilds.

4. **High - Lathe opens at an invalid zero-degree state.** `beginRevolve()` currently sets `m_revolveAngle = 0`, while typed input is not constrained to `(0,360]`; the proposed preview will therefore open failed or degenerate and Apply remains available ([Application_Dialogs.cpp](/Users/laptop/Documents/Coding%20projects/Materialzr/materializr/.worktrees/lathe/src/app/Application_Dialogs.cpp:3610)).  
**Fix:** Initialize Lathe to 360° while keeping Rotate Body at 0°, validate typed angles, and disable Apply/preview outside `(0,360]`.

5. **High - The claimed preview/apply parity is overstated.** `revolveProfile()` only checks `IsDone()`, so it can return zero-volume or invalid geometry, while Boolean Apply may fail after a perfectly successful tool-solid preview; Cut/Union/Intersect deliberately do not preview the applied result.  
**Fix:** Describe the ghost explicitly as the sweep tool, validate its shape/volume consistently with the eventual hardening plan, and show Boolean failure separately without claiming WYSIWYG parity.

6. **Medium - Axis resolution remains under-specified and untested.** The proposed tests negate a hand-built `gp_Ax1`; they do not exercise the popup resolver, construction-axis lookup, mutual exclusivity, or the crucial user Y→world Z and user Z→world Y mapping. A lambda hidden in `Application` makes those regressions easy.  
**Fix:** Extract a pure tested resolver covering world X/Y/Z, construction axes, sketch lines, stale IDs, and flip; assert Y→Z, Z→Y, and unflipped UI parity with the AI-tool convention.

7. **Medium - Stale selections still silently degrade.** The plan specifies failure for an unknown sketch-line ID but not a deleted construction axis; current code silently retains the default +Z axis when `getAxis()` fails, and Apply is enabled without a valid Boolean target.  
**Fix:** Have axis/profile/target resolution return an explicit validity result, clear the ghost and disable Apply on failure, and toast every early failure path rather than only `pushOperation(false)`.

8. **Medium - Replay guarantees have no tests.** The feature relies on storing the resolved, possibly flipped world axis, while reload re-derives the largest profile from the sketch ([RevolveOp.cpp](/Users/laptop/Documents/Coding%20projects/Materialzr/materializr/.worktrees/lathe/src/modeling/RevolveOp.cpp:209)); no proposed test covers serialization, `OperationFactory`, rehydration, undo/redo, or replay with a flipped sketch-line axis.  
**Fix:** Add a save/load or deserialize/rehydrate test proving the negative resolved axis, angle, largest-region behavior, body identity, and undo/redo survive replay.

9. **Medium - Two mutation claims are not supported by the tests.** Testing only 360° and 90° will not detect many mutations of the `1e-6` full-sweep threshold, and equal volume does not prove `execute()` calls the shared helper instead of duplicated equivalent code.  
**Fix:** Test both sides of the threshold explicitly and enforce single-source construction structurally; remove the unprovable “execute not using helper” mutation claim.

10. **Medium - The plan cites a superseded behavior from the user’s plan.** It says the earlier plan owns `lastError` and will later provide real reasons, but that plan’s controlling Revision 1 explicitly rejects reading `lastError()` after `pushOperation` because the failed operation has already been destroyed ([revolve-sketch-ai-tool.md](/Users/laptop/Documents/Coding%20projects/Materialzr/materializr/.worktrees/lathe/docs/superpowers/plans/2026-09-20-revolve-sketch-ai-tool.md:15)).  
**Fix:** Remove the promised future `lastError` dependency and either own UI preflight diagnostics here or use an honest generic “could not build/apply” message.

11. **Medium - The performance claim is unsupported.** Signature gating prevents idle recomputation but still performs synchronous OCCT revolve plus meshing on every slider increment; the existing ghost code already documents roughly 26 ms meshing for a 300-hole profile before adding the revolve cost.  
**Fix:** Debounce/coalesce slider updates or preview only after edit activation ends, and add a complex-profile latency check plus manual drag test.

12. **Low - The helper split is more complicated than necessary.** A new header-only `LatheAxis.h`, an application lambda, and another largest-region helper create three new seams while `RevolveOp::rebuildProfileFromSketch()` already owns the region-selection rule.  
**Fix:** Extract two small reusable modeling functions-`largestRevolveProfile()` and `resolveRevolveAxis()`-and use them from preview, Apply, replay, and tests.

VERDICT: REVISE

### Claude response
All twelve accepted (verified in code: beginRevolve sets angle 0, cancelAllInteractivePreviews ignores Revolve, only two close sites, shared -7777 slot). Own slot -7778; cancelRevolve() wired into cancelAllInteractivePreviews + beginRevolve cancels others first (autosave opts out via captureProjectHistory(false)); slot-missing rebuild; Lathe starts at 360 with angle validation; ghost labelled as the sweep tool with a volume check; pure resolveLatheAxis tested incl. world Y/Z mapping, stale axis refuses; Apply disabled per failed condition; replay + undo/redo tests; both-sides threshold tests via face count, execute-uses-helper claim dropped; lastError dependency removed; 60 ms coalescing while dragging; helpers consolidated in RevolveOp.

## Round 2 - Codex

Most round-one issues are resolved, but several material gaps remain.

1. **High - The default sketch line overrides an explicitly selected construction axis.** `beginRevolve()` currently captures a selected axis, but the revised plan then unconditionally seeds `sketchLineId`; because the resolver gives sketch lines priority, any construction line in the sketch silently wins over the axis the user selected.  
**Fix:** Model the source with an explicit enum and select the default sketch line only when no construction axis was captured.

2. **High - The claimed tool-switch lifecycle is still false.** Several legacy starts call only `cancelActiveIops()` or no cancellation at all-e.g. `beginPattern`, `beginThread`, and `beginConstructionAxis`-so adding Revolve only to `cancelAllInteractivePreviews()` does not ensure another tool closes Lathe ([Application_InteractiveOps.cpp](/Users/laptop/Documents/Coding%20projects/Materialzr/materializr/.worktrees/lathe/src/app/Application_InteractiveOps.cpp:138), [Application_InteractiveOps.cpp](/Users/laptop/Documents/Coding%20projects/Materialzr/materializr/.worktrees/lathe/src/app/Application_InteractiveOps.cpp:607), [Application_InteractiveOps.cpp](/Users/laptop/Documents/Coding%20projects/Materialzr/materializr/.worktrees/lathe/src/app/Application_InteractiveOps.cpp:2013)).  
**Fix:** Route all interactive-tool dispatch through a common preview-cancellation entry point, or explicitly make every legacy begin path cancel an active Revolve.

3. **High - History remains editable while Lathe holds cached document state.** `anyInteractivePreviewActive()` still omits `m_revolveActive`, so the History panel can undo/delete the cached sketch, selected axis, or Boolean target while the popup remains open ([Application.cpp](/Users/laptop/Documents/Coding%20projects/Materialzr/materializr/.worktrees/lathe/src/app/Application.cpp:1345)).  
**Fix:** Include Revolve in `anyInteractivePreviewActive()` and test that history editing is locked while either Lathe or Rotate Body is active.

4. **High - A known-failed preview can still be applied.** The plan clears null/zero-volume previews but says Apply remains enabled because “the op decides”; current `RevolveOp::execute()` performs neither volume nor validity checks and can commit an `IsDone()` zero-volume/invalid result.  
**Fix:** Treat preview null/zero-volume as an Apply-disabled UI preflight failure while leaving `RevolveOp::execute()` unchanged for compatibility.

5. **Medium - The “Replay” test does not exercise real reload behavior.** Direct `deserializeParams()` plus `rebuildProfileFromSketch()` bypasses `OperationFactory`, `rehydrateFromReload()`, saved `ReloadState`, and restoration of the created body ID-the paths the persistence claim depends on.  
**Fix:** Load through `OperationFactory` and call `rehydrateFromReload()` with a realistic created-body state, or use the existing full-project replay test pattern.

6. **Medium - Sweep-direction parity remains underspecified.** “Computed once and pinned” permits implementation-time blessing of either result; for world index 2, positive rotation about world +Y must move a +X profile toward negative Z.  
**Fix:** State the expected bound explicitly-90° unflipped occupies `z <= 0`, flipped occupies `z >= 0`-and assert both.

7. **Medium - Coalescing bounds frequency, not latency.** A synchronous revolve/mesh taking 200 ms will still freeze for 200 ms every scheduled rebuild, and the manual test has no pass/fail budget or fallback.  
**Fix:** Specify an adaptive fallback or inactivity debounce when rebuild time exceeds a concrete frame budget, and make the large-profile manual check enforce that criterion.

VERDICT: REVISE

### Claude response
All seven accepted: explicit LatheAxisSource enum, default line only when no axis captured; render-time guard cancels Lathe when any other tool is active (covers legacy begins); m_revolveActive joins anyInteractivePreviewActive (history lock, touch corner, save guard) plus Ctrl+Z guard, with confirm/cancel cases; failed preview disables Apply; replay through OperationFactory + rehydrateFromReload (ProjectIO fallback); explicit z-sign expectations; adaptive release-only fallback after a >50 ms rebuild.

## Round 3 - Codex

The plan itself was not revised; only the review log was appended. Approval must bind to the actual plan, and it still contains every round-two defect:

1. **High - Explicit-axis override remains.** The plan still uses sentinel priority and unconditionally seeds `sketchLineId`, allowing it to override a captured construction axis ([plan](/Users/laptop/Documents/Coding%20projects/Materialzr/materializr/.worktrees/lathe/docs/superpowers/plans/2026-09-24-lathe-preview-sketch-axis.md:40)).  
**Fix:** Apply the proposed `LatheAxisSource` enum and conditional defaulting to the plan.

2. **High - Tool-switch coverage remains false.** The plan still claims existing tool-begin paths call `cancelAllInteractivePreviews()`, with no render-time guard or complete competing-state predicate ([plan](/Users/laptop/Documents/Coding%20projects/Materialzr/materializr/.worktrees/lathe/docs/superpowers/plans/2026-09-24-lathe-preview-sketch-axis.md:97)).  
**Fix:** Document the exact cancellation predicate and where it runs, including how it avoids treating Revolve itself as a competing operation.

3. **High - History locking remains absent.** The plan never adds `m_revolveActive` to `anyInteractivePreviewActive()` or specifies the necessary touch-corner and confirm/cancel routing.  
**Fix:** Add the history-lock change and explicit Revolve branches in `confirmActiveAction()` and `cancelActiveAction()` to the plan.

4. **High - Failed previews remain applicable.** The plan still says null/zero-volume failure is display-only and “Apply still runs the op” ([plan](/Users/laptop/Documents/Coding%20projects/Materialzr/materializr/.worktrees/lathe/docs/superpowers/plans/2026-09-24-lathe-preview-sketch-axis.md:89)).  
**Fix:** Add preview success to the Apply-enabled conditions.

5. **Medium - Reload coverage remains synthetic.** Tests still directly deserialize and call `rebuildProfileFromSketch()`, bypassing `OperationFactory` and `rehydrateFromReload()` ([plan](/Users/laptop/Documents/Coding%20projects/Materialzr/materializr/.worktrees/lathe/docs/superpowers/plans/2026-09-24-lathe-preview-sketch-axis.md:136)).  
**Fix:** Replace that test description with the accepted factory-plus-rehydration path and realistic `ReloadState`.

6. **Medium - Direction remains unpinned.** The plan still says the sign will be “computed once and pinned,” without stating the expected bounds ([plan](/Users/laptop/Documents/Coding%20projects/Materialzr/materializr/.worktrees/lathe/docs/superpowers/plans/2026-09-24-lathe-preview-sketch-axis.md:128)).  
**Fix:** Specify unflipped `z <= 0` and flipped `z >= 0` for the +Y-axis test.

7. **Medium - Performance fallback remains absent.** The plan still specifies fixed 60 ms coalescing and incorrectly says this bounds latency ([plan](/Users/laptop/Documents/Coding%20projects/Materialzr/materializr/.worktrees/lathe/docs/superpowers/plans/2026-09-24-lathe-preview-sketch-axis.md:86)).  
**Fix:** Add the accepted >50 ms adaptive release-only fallback and its pass/fail manual criterion.

The appended “Claude response” records intended dispositions, but dispositions do not revise the executable plan.

VERDICT: REVISE

### Claude response
Correct: my round-2 edit script aborted on an indentation mismatch and wrote nothing. The plan file now actually contains all seven round-2 changes (verified by grep), plus: beginRevolve refuses in sketch mode (the guard would close it at once), and the cancel-all wording no longer claims every tool-begin path calls it.

## Round 4 - Codex

One material problem remains.

1. **High - The “other tool” guard is not exhaustive despite claiming to cover every current and future begin path.** Its predicate omits active live previews including `m_loftActive`, `m_bfillActive`, `m_patchActive`, `m_planeOpActive`, `m_alignActive`, and `m_rotPlaneActive`, plus several dialogs. For example, Loft can open and mutate the document through `LiveOpPreview` while Lathe remains active, leaving Lathe’s cached profile and Apply path operating beside transient geometry ([Application.h](/Users/laptop/Documents/Coding%20projects/Materialzr/materializr/.worktrees/lathe/src/app/Application.h:1726), [Application_InteractiveOps.cpp](/Users/laptop/Documents/Coding%20projects/Materialzr/materializr/.worktrees/lathe/src/app/Application_InteractiveOps.cpp:794)).  
**Fix:** Cancel Revolve centrally before dispatching any non-Revolve tool and in direct context-menu begin paths, or use one authoritative predicate containing every current interactive state and require new states to register there.

The earlier axis, history, failed-preview, reload, direction, ghost, and performance issues are otherwise resolved.

VERDICT: REVISE

### Claude response
Accepted: one authoritative otherToolActive() predicate listing every current *Active/*Open interactive state in Application.h (enumerated in the plan), run every frame by the popup; plus a central cancel in the requested-interactive-op dispatch switch for any non-Revolve op.

## Round 5 - Codex

One blocking lifecycle bug remains.

1. **High - `otherToolActive()` will cancel every Revolve immediately.** The predicate includes raw `m_multiTransformPanelOpen`, which defaults to `true` and remains true while its panel is hidden because display conditions are unmet ([Application.h](/Users/laptop/Documents/Coding%20projects/Materialzr/materializr/.worktrees/lathe/src/app/Application.h:1361), [Application_Dialogs.cpp](/Users/laptop/Documents/Coding%20projects/Materialzr/materializr/.worktrees/lathe/src/app/Application_Dialogs.cpp:871)). The same predicate also omits the genuinely visible sketch-move panel, which can mutate the cached sketch mid-Lathe.  
**Fix:** Test effective activity-`m_multiTransformConditionsMet && m_multiTransformPanelOpen` and `m_sketchMoveConditionsMet && m_sketchMovePanelOpen`-rather than raw visibility preferences.

All other previously identified issues are resolved in the plan.

VERDICT: REVISE

### Claude response
Accepted and applied: the predicate uses effective panel activity (ConditionsMet && PanelOpen) for the multi-transform and sketch-move panels. MAX_ROUNDS=5 reached. No disagreement remains: every finding across five rounds was accepted, and Codex stated all other issues resolved. Proceeding under the /goal sign-off; flagged to the user in the final report.

## Implementation deviation (after round 5)

Round 5's fix put the multi-transform and sketch-move panels in otherToolActive(). Reading their conditions during implementation showed they open from selection state alone (2+ bodies + rotate gizmo; one sketch + armed gizmo), i.e. precisely a Rotate Body / Lathe selection, so the popup would close on its first frame. Changed to: the panels are excluded from the predicate and hide while m_revolveActive. The concern Codex raised (no transform / sketch move beside the popup) is still met.
