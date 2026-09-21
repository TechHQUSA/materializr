# Acceptance cases

Model (mm): S1 rectangle W=40 × H=30 with editable dimensions; Pad T=10; Fillet r=3 on the two vertical edges at x=W (corners (40,0) and (40,30)); S2 circle Ø8 centered (10,15) sketched on the top face (z=T); Pocket depth 5.
Base volume = W·H·T − 2·(r² − πr²/4)·T − π·4²·5 = **11710.044**.

**Oracle for every case:** compare the edited model against a fresh build with the same final parameters. Pass requires: no failed or disabled steps unless the case expects them; `BRepCheck` valid; exactly 1 shell; volume within 0.1%; same cylindrical faces as the fresh build (radius, axis xy, z-range). Volume alone is not enough (E2 passes on volume while wrong).

| Case | Edit | Expected volume | Materializr HEAD (2026-09-21) |
|---|---|---|---|
| Base | none | 11710.044 | Pass |
| E1 | S1 width 40→60 (in-session) | 17710.044; fillets at (57,3),(57,27) | Pass |
| E2 | Pad length 10→20 | 23671.416; pocket floor z=15, 1 shell | **FAIL, silent**: 2 shells, pocket is internal void z 5..10 |
| E3 | Add Ø6 circle at (30,15) to S1 | 11427.301; through-hole full height | Pass |
| E4 | Chamfer d=1 on edge next to fillet, then E1 | 17636.855 (fresh-build equal) | Pass; chamfer propagates along tangent chain (OCCT) |
| H1 | Save, reload, then width 40→60 (also 40→80) | 17710.044 | **FAIL, silent**: 40→50 and 40→59 pass; 40→60, 61, 80 give a 40×30 slab at z −10..0, 11961.372, pocket gone |
| H1c | Save, reload, then SHRINK width 40→30 and 40→20 | 8710.044 and 5710.044 | **FAIL, silent**: both give 11961.372 (the saved footprint wins); log shows `only 10/12` and `only 5/12 recorded region points found`. Cause: region seeds sit on the new boundary, so the partial-match fallback fires |
| H8 | Two disjoint regions in one sketch, extrude only region A, then move A so its recorded seed lands in no face (in-session, and again after save/reload) | body volume ~500 (region A alone at its old place), step flagged | Reload: passes today via the saved footprint (`test_extrude_recovered_profile`). **In-session: sweeps all regions, ~1000, unflagged** |
| H2 | Notch 10 wide × 5 deep cut into S1's y=30 edge, x 15..25 | 11210.044 | Pass |
| H3 | Insert boss pad (10×10 at x25..35, y10..20, h4) between Pad and Fillet | 12110.044 | Pass |
| H4 / H4b | Suppress / delete Fillet | 11748.673, no fillets, pocket intact | Pass |
| H5 | Fillet radius 3→8 | 11473.982; fillet axes at (32,8),(32,22) | Pass |
| H6 | S1 height 30→4 (fillet r3 cannot fit) | Fillet flagged disabled; block 40×4×10 = 1600; Pocket flagged as cutting nothing | Partly: fillet disabled, block correct; pocket no-op **unflagged** |
| H7 | Timing | report only | 3-step replay 3.7 ms; E1 cascade 4.2 ms |
| E2b | Pad length 10→25 | 29652.102; pocket floor z=20 | FAIL, silent (same cause as E2) |
| E5 | Chamfer distance 6 on the pad's top rim edge at x=W, pad 10→20 and 10→25 | chamfer face centroid at z = T−3 (17 and 22), not z=3 | **FAIL, silent**: chamfer lands on the bottom rim at 20 and 25; passes at 12, 15, 19; volume unchanged |

Cases E2, E2b, E5, H1 and H1c must fail first, then pass after CAP-1 and CAP-2 (E5 needs the EdgeAnchor cap-side fix); H6's pocket flag is CAP-3.

## Reference results on the FreeCAD 1.1.1 engine (why the fork was chosen)

Passes E1–E4, H1, H2, H4, H5 only after the document is recomputed about 3× after each feature is created (first recomputes renumber element names and the fillet goes Invalid, body shows stale shape). Fails H3 (Fillet.Base relinked to the boss pad but old edge names dangle). H6: Fillet flagged Invalid, body keeps stale geometry. Recompute 7 ms.

## Probes

`probes/mz_torture.cpp` (round 1), `probes/mz_r2.cpp` (round 2, H1–H7) drive `core/Document` + `History` headless; `build.sh`, `build_r2.sh` link them against `build_new`. They were written against HEAD `9112369` and copy some `Application` logic (`captureProjectHistory`, `rebuildHistoryFromProject`, `ensureSketchSourceFace`); when the fix lands, turn them into gtests registered in `tests/CMakeLists.txt`. `probes/torture.py`, `probes/round2.py` are the FreeCAD-side scripts (`freecadcmd`, `SETTLE=3`).
