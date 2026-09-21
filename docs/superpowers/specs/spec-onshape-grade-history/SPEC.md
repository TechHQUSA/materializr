---
id: SPEC-onshape-grade-history
companions:
  - acceptance-cases.md
  - brownfield.md
  - ../../../../_bmad-output/project-context.md
sources: []
---

> **Canonical contract.** This SPEC and the files in `companions:` are the complete, preservation-validated contract for what to build, test, and validate. Source documents listed in frontmatter are for traceability  -  consult them only if you need narrative rationale or prose color this contract intentionally omits.

# Onshape-grade parametric history for the Materializr fork

## Why

Vision plus pain. The fork's owner wants an Onshape-style build flow (labeled, editable history; go back to any sketch or extrude, change it, and everything downstream re-resolves) with Plasticity-style live edits, fast and simple on the surface with power underneath. The main use is FDM and resin printing, on macOS and Linux. Headless torture tests (2026-09-21) show Materializr's replay engine already handles most edits (width, hole, notch, chamfer-next-to-fillet, insert-between, suppress, delete, fillet radius) but fails two core cases with wrong geometry and no warning: an upstream pad-length edit does not carry a sketch drawn on that pad's face, and a large sketch edit after save/reload is silently ignored. Silent wrong geometry destroys trust in a parametric history, so it is the anchor every trade-off resolves against.

## Capabilities

- **CAP-1** Face-attached sketches
  - **intent:** A sketch drawn on a face stays on that face when an upstream step moves or reshapes it.
  - **success:** Acceptance case E2 (pad 10→20) yields one shell, pocket floor at z=T−5, volume 23671.416 mm³; growth of 2× or more (10→25) and a save/reload before the edit also pass; case H3 (boss inserted upstream) leaves the pocket on the original top face; a sketch on the pad's bottom face stays put; a chamfer or fillet on the pad's top rim stays on the top rim when the pad grows 2× or more (10→20, 10→25), checked by face position and not only by volume.

- **CAP-2** Reload-stable edits
  - **intent:** Any edit made after saving and reloading a project replays exactly like the same edit made in-session.
  - **success:** Acceptance case H1 yields volume 17710.044 mm³ for width 40→60 and for 40→80 with matching fillet and pocket faces, equal to a fresh build; case H1c (shrinking 40→30 and 40→20 after reload) yields 8710.044 and 5710.044 mm³; no edit size or direction changes the outcome versus in-session.

- **CAP-3** No silent wrong geometry
  - **intent:** When a replayed step cannot honor its recorded intent, or produces a degraded result (for example a pocket that cuts nothing), that step is visibly flagged and the condition is queryable from the core API.
  - **success:** Acceptance case H6 (height 30→4) flags the fillet as disabled and flags the pocket as cutting nothing; the ballooned-region situation from H1 raises a step flag rather than only a log line; a test asserts each flag through the core API; when a step's recorded sketch region is gone, the step keeps its last good profile and is flagged, identically in-session and after reload (it never sweeps other regions and never depends on a saved footprint).

- **CAP-4** Labeled history
  - **intent:** Every step (sketch, extrude, fillet, boolean, and so on) shows a label the user can rename, with an automatic default.
  - **success:** Rename a step, save, reload, and the same label appears in the history list; old projects open with generated default labels.

- **CAP-5** Onshape-style feature list
  - **intent:** The user sees history as an ordered list with a visible, draggable rollback bar, edits any step, inserts a step at the rollback bar, and suppresses or unsuppresses steps.
  - **success:** Cases H3 (insert between Pad and Fillet), H4 (suppress Fillet) and H4b (delete Fillet) pass through the app's history list actions, not only headless calls; dragging the rollback bar to any step shows the model as it was after that step, and a new step added there is inserted at that point; editing an early sketch from the list re-resolves all later steps.

- **CAP-6** Live direct edit
  - **intent:** The user drags a face or dimension and sees the result update in real time; release records one editable step.
  - **success:** During a drag, the history and undo stack are unchanged; on release exactly one new step exists and one undo removes it; the step can be reopened and its value edited later (initial op set and frame budget are open questions).

- **CAP-7** Acceptance suite in CI
  - **intent:** The torture cases guard the history engine permanently.
  - **success:** All cases in `acceptance-cases.md` run under `ctest` as gtests and pass on macOS and Linux.

- **CAP-8** Version snapshots with history
  - **intent:** The user saves named snapshots of the whole document, including its full editable history, browses them, and and restores any one.
  - **success:** Save a snapshot, change the model, restore the snapshot: bodies and every history step return and remain editable (edit an early sketch and downstream steps re-resolve); auto-saved snapshots are listed with time and label; restoring never destroys the current state without a snapshot of it first.

## Constraints

- Replay is deterministic: after reload it must produce the same geometry as in-session. Any "saved footprint" or cached state that changes replay results is out.
- Old `.mzr` and `.materializr` project files keep opening with full editable history; new fields (labels, face attachments) must default sanely when absent.
- A degraded or failed step is never signalled only via stderr or logs; it is visible on the step in the UI and queryable from the core API.
- Follow the C++ rules in `_bmad-output/project-context.md` (local, not committed; the plan's Global Constraints repeat the rules) (OCCT exceptions are not `std::exception`, implicit TShape sharing, four-compiler portability).
- Steps stay serializable and addressable by stable id, so later assemblies, scan reverse-engineering and AI tools can drive the same history.

## Non-goals

- Assemblies and mates, reverse engineering from 3D scans, the AI operator, and 5-axis CAM: each is a later spec built on this history model.
- iPad/touch-first UX work; existing mobile targets are not extended by this spec.
- Replacing OCCT or moving to the FreeCAD engine.
- Rewriting the whole modeling layer; fixes target the failing mechanisms named in `brownfield.md`.

## Success signal

An owner takes a multi-step part (pad, fillet, sketch on a face with a pocket, chamfer), reloads it from disk, edits an early sketch or extrude length, and every downstream step lands where it should with no hand repair. Anything that cannot follow is flagged on its step. All `acceptance-cases.md` cases pass in CI on macOS and Linux.

## Assumptions

- Findings come from headless probes that copy the app's `captureProjectHistory`, `rebuildHistoryFromProject` and `ensureSketchSourceFace` logic at Materializr HEAD `9112369`. A code read of the UI's sketch-on-face path (see `brownfield.md`) confirmed the probe matches it for CAP-1; the CAP-2 guard is in core `ExtrudeOp`, shared by the UI and the probe.
- Existing Android, iOS and Windows builds must not regress but are not gated by this spec.
- The torture model (40×30 pad, fillet r3, pocket on top face) is representative enough to start; more shapes get added as cases.

## Open Questions

- CAP-1: sketches drawn on a face created by a chamfer or fillet cannot be hosted by design B and today end up as an internal void with no warning. Do we host them via the face-lineage ids in `doc.bodyFaceIds` (survived replay in the spike, untested in a hook), or only flag them as "lost host face" (CAP-3)? `ExtrudeOp` Custom direction is unimplemented, so it is out of scope until it exists.
- What replay time counts as interactive? The 3-step base model replays in about 4 ms today.
- CAP-6: which operations get live direct edit first (move face, offset, extrude length), and what frame budget applies?
- CAP-8: existing snapshots omit editable history (`VersionManager.cpp` saves and restores through `ProjectIO::save`/`load` with no `ProjectHistory` argument, although both accept one), so CAP-8 is a real change and not a UI task. Does "branch from a snapshot" (Onshape-style) belong in v1, or only restore?
- After forking away, does the fork keep merging upstream Materializr, or diverge fully?
- H6 leaves a pocket that cuts nothing enabled with no warning; does CAP-3 also cover "enabled but no-op" for every operation type or only pockets and cuts?
