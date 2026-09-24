# Patch: deterministic support choice, and honest continuity reporting

**Goal:** Fix the two findings from `2026-09-24-patch-support-ambiguity-tests.md`.

1. **Order-dependent support.** With no explicit pick, `PatchOp::supportFor` takes an ambiguous
   edge's FIRST ancestor face, so identical geometry gives different caps depending only on
   sewing order. Measured on two rims:
   - Flanged cone rim (wall + flat flange): the cap domes (area 99.2) or stays flat (28.3).
   - Hourglass rim (the frustum wall below plus a mirrored cone above, so both faces lean
     equally): the cap domes up (centroid z 13.1) or down (6.9).
2. **Over-promising reports.**
   - `PatchOp.h:46-47` says an unsupported edge falls back to C0 "for that edge alone (the rest
     of the ring keeps its continuity)".
   - The dialog says the faces "stand square" and the hole is "held in position only" whenever
     tangency is missed with no bare edges. It also hides the continuity miss entirely whenever
     any edge is bare (the `else if` at `Application_Dialogs.cpp:2987`).
   - `continuityAchieved()` checks only G1 even when G2 was requested (`PatchOp.cpp:384-387`).

   Measured counter-examples for the wording:
   - A square tray rim, walls leaning 10/20/30 degrees, all four edges supported, domes (area
     485 vs flat 138 at 10 degrees) yet misses tangency by 0.12-0.24 rad at the corners.
   - A wedge knife edge plus three bare edges came back exactly flat, missing by 30 degrees.

Branch `test/patch-support-ambiguity` (on top of c4d93ba, the tests commit).

## Decision: how an edge with two faces is resolved

Reference: the average plane of the whole ring (`GeomPlate_BuildAveragePlane`, inertial
option, POption 1), fitted to points sampled by arc length along every ring edge. For each
distinct candidate face, the score is `|n_face . n_plane|` at the edge's midpoint, i.e. the cosine
of the angle between the face's normal and the plane's normal.

- **Flatter:** if the two best candidates' angles differ by at least 1 degree, take the flatter
  (highest score). Counted in `ambiguousEdgeCount()`. This asks the solver for the least
  bending, which is also where GeomPlate is reliable (it discards a G1 constraint as the target
  normal approaches 90 degrees from its initial plane, `PatchOp.cpp:365-378`).
- **Unresolved:** if they are within 1 degree of each other, or any candidate's normal can't be
  evaluated, or the ring has no average plane, the edge is NOT guessed. It gets no support (C0),
  is counted in `unresolvedEdgeCount()`, and the dialog asks for a pick. The hourglass shows
  near-ties give non-equivalent caps, so guessing would reintroduce order dependence. The
  1-degree margin keeps a negligible geometric difference from flipping the answer.
- An **explicit pick** still wins, and resolves the edge (neither count).

Candidates are distinct faces: build the map with `TopExp::MapShapesAndUniqueAncestors`
(OCCT 7.1+; `TopExp.hxx:96`). Plain `MapShapesAndAncestors` appends a face twice for a seam
edge, which would make a seam look like two faces.

## Changes

### `src/modeling/PatchOp.h`
- Public results beside `unsupportedEdgeCount()`:
  ```cpp
  // Edges with a face on both sides and no explicit pick, resolved by taking
  // the face lying flatter to the opening. Pick a support to choose the other.
  int ambiguousEdgeCount() const { return m_ambiguous; }
  // Edges with a face on both sides that could not be told apart (leaning
  // within a degree of each other, or not measurable). They are held in
  // position only until a support face is picked.
  int unresolvedEdgeCount() const { return m_unresolved; }
  // Was the continuity asked for delivered on the edges that had a support?
  // Unlike continuityAchieved(), bare and unresolved edges don't count
  // against it. Always true for C0.
  bool supportedContinuityMet() const { return m_supportedMet; }
  // True when tangency/curvature was asked for but the surface that came back
  // was fitted to position only (the ladder's planar or cold-C0 rungs), so
  // g1Error()/g2Error() were never measured and read 0.
  bool fellBackToPosition() const { return m_fellBack; }
  // True when g1Error()/g2Error() describe real constraints: continuity above
  // C0 was asked for, the winning fit was built at that order, and at least
  // one edge actually carried a G1/G2 constraint. False for Position, for a
  // fallback, and for a ring whose every edge was bare or unresolved.
  bool continuityMeasured() const { return m_measured; }
  ```
- Members `int m_ambiguous = 0, m_unresolved = 0; bool m_supportedMet = true, m_fellBack = false, m_measured = false;`. `struct Fit`
  gains `int ambiguous = 0, unresolved = 0, constrained = 0;` and
  `GeomAbs_Shape order = GeomAbs_C0;` (the order the successful attempt was built at, and how
  many edges it gave a G1/G2 constraint; `fitOnce` sets both).
- Private: `enum class Resolve { None, Single, Explicit, Flatter, Unresolved };`.
  `supportFor(edge, ancestors, const gp_Dir* ringNormal, Resolve& how)`;
  `fitOnce(edges, ancestors, order, initFace, const gp_Dir* ringNormal, Fit& out)`. No other
  callers (`git grep -n "supportFor\|fitOnce" -- src tests`).
- `#include <gp_Dir.hxx>`.
- Replace the `continuityAchieved()` comment (lines 114-116):
  ```cpp
  // Did the WHOLE boundary get the continuity that was asked for? False when
  // any edge is bare or unresolved (it holds position only) or the supported
  // edges missed their tolerance; supportedContinuityMet() separates the two.
  // Always true for C0.
  ```
- Replace the SUPPORT FACES bullets (lines 42-47):
  ```cpp
  //   * a face the user explicitly selected alongside the edges wins,
  //   * otherwise the edge's adjacent face on the target body is used. When
  //     the edge has a face on both sides, the one lying flatter to the
  //     opening is taken (ambiguousEdgeCount); if the two lean within a degree
  //     of each other the edge is not guessed and holds position only until a
  //     face is picked (unresolvedEdgeCount),
  //   * an edge with no support is held in position only. Continuity is still
  //     asked for on the rest of the ring, but where neighbouring constraints
  //     meet at a corner (a bare edge against a tangent one, two walls at an
  //     angle) no surface can satisfy both, and the solver may miss it there
  //     too. continuityAchieved() and supportedContinuityMet() report what was
  //     delivered.
  ```

### `src/modeling/PatchOp.cpp`
- Includes: `<GeomPlate_BuildAveragePlane.hxx>`, `<Geom_Plane.hxx>`, `<TColgp_HArray1OfPnt.hxx>`,
  `<GCPnts_AbscissaPoint.hxx>`, `<GCPnts_UniformAbscissa.hxx>`, `<BRepAdaptor_Curve.hxx>`,
  `<BRepAdaptor_CompCurve.hxx>`, `<BRepBuilderAPI_MakeWire.hxx>` (already included),
  `<BRepBuilderAPI_WireError.hxx>`, `<BRepAdaptor_Surface.hxx>`,
  `<BRepLProp_SLProps.hxx>`, `<Geom2d_Curve.hxx>`, `<gp_Pnt2d.hxx>`, `<gp_Dir.hxx>`,
  `<TopTools_ListIteratorOfListOfShape.hxx>`, `<cmath>`, `<algorithm>`.
- Anonymous namespace:
  ```cpp
  // Normal of the average plane through the ring: the ring's edges assembled
  // into one closed wire and sampled at 64 points evenly spaced by arc length
  // along the whole wire, so how the boundary is split into edges (or
  // oriented) enters only as the phase of the samples, never their weight.
  // False when the edges don't assemble into one closed wire using every
  // edge, or the points have no plane.
  bool ringPlaneNormal(const std::vector<TopoDS_Edge>& edges, gp_Dir& out) {
      try {
          OCC_CATCH_SIGNALS
          TopTools_ListOfShape list;
          for (const TopoDS_Edge& e : edges)
              if (!e.IsNull() && !BRep_Tool::Degenerated(e)) list.Append(e);
          if (list.IsEmpty()) return false;
          BRepBuilderAPI_MakeWire mw;
          mw.Add(list);
          // Add(list) can return a PARTIAL wire with IsDone() true when some
          // edges don't connect; require every edge, closed.
          if (mw.Error() != BRepBuilderAPI_WireDone) return false;
          const TopoDS_Wire w = mw.Wire();
          int used = 0;
          for (TopExp_Explorer ex(w, TopAbs_EDGE); ex.More(); ex.Next()) ++used;
          if (used != list.Extent() || !BRep_Tool::IsClosed(w)) return false;
          const BRepAdaptor_CompCurve cc(w);
          // 65 samples, the last dropped: on a closed wire it repeats the first.
          GCPnts_UniformAbscissa ua(cc, 65);
          if (!ua.IsDone() || ua.NbPoints() < 4) return false;
          const int n = ua.NbPoints() - 1;
          Handle(TColgp_HArray1OfPnt) arr = new TColgp_HArray1OfPnt(1, n);
          for (int i = 1; i <= n; ++i) arr->SetValue(i, cc.Value(ua.Parameter(i)));
          GeomPlate_BuildAveragePlane avg(arr, arr->Length(), 1e-6, 1, 1);
          if (!avg.IsPlane()) return false;
          out = avg.Plane()->Axis().Direction();
          return true;
      } catch (...) {
          return false;
      }
  }

  // |cos| between `f`'s normal at the arc-length midpoint of `e` and `ref`;
  // -1 when it can't be evaluated. The half-length parameter is found on the
  // edge's 3D curve; a valid edge is SameParameter, so its pcurve on `f`
  // shares that parameter.
  double flatness(const TopoDS_Face& f, const TopoDS_Edge& e, const gp_Dir& ref) {
      try {
          OCC_CATCH_SIGNALS
          double a = 0, b = 0;
          Handle(Geom2d_Curve) pc = BRep_Tool::CurveOnSurface(e, f, a, b);
          if (pc.IsNull() || !BRep_Tool::SameParameter(e)) return -1.0;
          const BRepAdaptor_Curve c(e);
          const double half = 0.5 * GCPnts_AbscissaPoint::Length(c);
          GCPnts_AbscissaPoint mid(c, half, c.FirstParameter());
          if (!mid.IsDone()) return -1.0;
          const gp_Pnt2d uv = pc->Value(mid.Parameter());
          BRepAdaptor_Surface s(f, Standard_False);  // pcurve's own parameter space
          BRepLProp_SLProps p(s, uv.X(), uv.Y(), 1, 1e-9);
          if (!p.IsNormalDefined()) return -1.0;
          return std::abs(p.Normal().Dot(ref));
      } catch (...) {
          return -1.0;
      }
  }
  ```
  Adaptors are built per edge, never stored or copied (OCCT 7.6+ made them transient handles).
- `supportFor`, after the explicit loop (sets `how = Explicit`) and the empty check
  (`how = None`):
  ```cpp
  if (faces.Extent() == 1) { how = Resolve::Single; return TopoDS::Face(faces.First()); }
  // Two or more distinct faces (the map is built unique): pick the flatter
  // only when the choice is clear; otherwise leave it to the user.
  how = Resolve::Unresolved;
  if (ringNormal == nullptr) return TopoDS_Face();
  constexpr double kClearRad = 0.017453292519943295;  // 1 degree; no M_PI in core (MSVC)
  TopoDS_Face best;
  double bestAng = 1e30, secondAng = 1e30;
  for (TopTools_ListIteratorOfListOfShape it(faces); it.More(); it.Next()) {
      const TopoDS_Face cand = TopoDS::Face(it.Value());
      const double k = flatness(cand, edge, *ringNormal);
      if (k < 0.0) return TopoDS_Face();
      const double ang = std::acos(std::min(1.0, k));
      if (ang < bestAng) { secondAng = bestAng; bestAng = ang; best = cand; }
      else if (ang < secondAng) secondAng = ang;
  }
  if (secondAng - bestAng < kClearRad) return TopoDS_Face();
  how = Resolve::Flatter;
  return best;
  ```
  Rewrite the comment above `supportFor` to describe this. The old "take the first rather than
  refusing" paragraph goes.
- `fitOnce(..., const gp_Dir* ringNormal, Fit& out)`: reset `out.ambiguous = out.unresolved = 0`
  and set `out.order = order`. Count `++out.constrained` for every edge given
  `fill.Add(e, sup, order)` (a real G1/G2 constraint).
  On the `order != GeomAbs_C0` path:
  `Resolve how = Resolve::None; sup = supportFor(e, ancestors, ringNormal, how);`, then
  `if (how == Resolve::Flatter) ++out.ambiguous;` and
  `if (how == Resolve::Unresolved) ++out.unresolved;`. A null `sup` still goes through
  `fill.Add(e, GeomAbs_C0)`. `out.unsupported` counts only `how == Resolve::None`, not
  Unresolved; the two are reported separately.
- `execute`:
  - Build `ancestors` with `TopExp::MapShapesAndUniqueAncestors`.
  - Compute `gp_Dir rn; const bool haveRn = ringPlaneNormal(edges, rn);` once, and pass
    `haveRn ? &rn : nullptr` to every `fitOnce`.
  - Copy `m_ambiguous`, `m_unresolved` from `fit`. The planar shortcut zeroes both, as it does
    `unsupported`.
  - Replace the achievement logic. The winning attempt's own order is what counts. The last
    rung (a cold C0 fit, `PatchOp.cpp:349-350`) reports zero G1/G2 error because it asked for
    none, and today that reads as tangency achieved. Measured: a box with top and front
    removed, Tangent requested, has rungs 1-2 fail and rung 4 win, and
    `continuityAchieved()` returns true.
    ```cpp
    const bool g1ok = fit.g1 <= std::max(m_solver.tolAng, 1e-3);
    const bool g2ok = fit.g2 <= m_solver.tolCurv;
    const bool fitAtOrder = !planarShortcut && fit.order == order;
    m_fellBack = order != GeomAbs_C0 && !fitAtOrder;
    m_measured = order != GeomAbs_C0 && fitAtOrder && fit.constrained > 0;
    m_supportedMet = order == GeomAbs_C0 ? true
                   : !fitAtOrder         ? false
                   : order == GeomAbs_G1 ? g1ok
                                         : (g1ok && g2ok);
    m_continuityAchieved = m_supportedMet &&
        (order == GeomAbs_C0 || (fit.unsupported == 0 && fit.unresolved == 0));
    ```
    (`order` is `GeomAbs_C1` for Curvature, see `occOrder`, so the last arm is G2.) Update the
    comment block above to mention the G2 check.

### `src/app/Application_Dialogs.cpp` (result block, ~2976-2993)
Hoist `const ImVec4 amber(1.0f, 0.7f, 0.2f, 1.0f);`. The error line:
- Whenever `!op->continuityMeasured()` (Position, a fallback, or no edge constrained):
  `"Gap %.4f mm"` only. The tangency/curvature numbers would describe no constraint.
- Tangent/Curvature requested and `op->fellBackToPosition()`: `"Gap %.4f mm"` only, then
  (amber) `"No surface meeting the requested continuity was\nfound; the hole is filled, held in
  position only."` The tangency and curvature values were never measured, so they are not
  shown.
- Measured and Curvature requested: `"Gap %.4f mm  -  tangency %.2f deg  -  curvature %.4f"`.
- Measured and Tangent requested: the existing gap/tangency line.

Then render each condition independently (no `else`):
```cpp
if (op->unsupportedEdgeCount() > 0)
    ImGui::TextColored(amber, materializr::tr("%d edge(s) have no neighbouring face, so\nthey only hold position."),
                       op->unsupportedEdgeCount());
if (op->unresolvedEdgeCount() > 0)
    ImGui::TextColored(amber, materializr::tr("%d edge(s) border two faces leaning alike, so\nthey only hold position. Pick a face to blend into."),
                       op->unresolvedEdgeCount());
if (op->ambiguousEdgeCount() > 0)
    ImGui::TextColored(amber, materializr::tr("%d edge(s) border two faces; the flatter one was\nfollowed. Pick a face to blend into the other."),
                       op->ambiguousEdgeCount());
if (!op->supportedContinuityMet() && !op->fellBackToPosition())
    ImGui::TextColored(amber, "%s", materializr::tr(
        "The requested continuity was not met around the whole\nboundary; the error is shown above. Possible causes:\nfaces standing square to the opening, or corners\nwhere two faces meet."));
```
The new strings are uncatalogued, so they fall back to English (`tools/i18n_catalogue.py`
header). There is no CI i18n gate.

### `tests/CMakeLists.txt`
Add `TKGeomAlgo` after `TKGeomBase` in `materializr_core`'s links. The app already links it
(`CMakeLists.txt:471`). macOS two-level namespaces don't re-export a transitive dylib's
symbols, and `PatchOp.cpp` now calls `GeomPlate_BuildAveragePlane` directly.

### `tests/test_patch.cpp`
- `CapResult` gains `int ambiguous = -1, unresolved = -1;` from the new accessors.
- Explicit-pick tests (`AnExplicitSupportDecides...`, `...DoesNotCarryTheEdgeIsSkipped`): add
  `EXPECT_EQ(x.ambiguous, 0); EXPECT_EQ(x.unresolved, 0);`.
- Replace `WithNoPickAnAmbiguousEdgeFollowsOneWholeSupport` with
  `WithNoPickAnAmbiguousEdgeFollowsTheFlatterFaceInEitherOrder`: both orders, flat area
  (`EXPECT_NEAR(picked.area, flat, flat * 0.02)`), `ambiguous == 1`, `unresolved == 0`,
  `unsupported == 0`, `achieved`.
- New fixture `hourglassRim(bool upperFirst)`: lower frustum `BRepPrimAPI_MakeCone(5, 3, 10)`
  (keep its conical face and its base), plus the conical face of
  `BRepPrimAPI_MakeCone(gp_Ax2(gp_Pnt(0,0,10), gp_Dir(0,0,1)), 3, 5, 10)`, sewn in the given
  order. Find the rim with the same strict one-candidate, two-distinct-faces check as
  `flangedRim`. Faces are classified by `BRepAdaptor_Surface::GetType() == GeomAbs_Cone`.
  Include `<BRepAdaptor_Surface.hxx>`, `<gp_Dir.hxx>`.
- New `EqualLeaningFacesAreNotGuessedBetween`: both orders, Tangent, rim only, no pick.
  `ASSERT_TRUE(ok)`, `unresolved == 1`, `ambiguous == 0`, `unsupported == 0`,
  `EXPECT_FALSE(achieved)`, `EXPECT_FALSE(op.continuityMeasured())` (no edge carried a
  constraint), flat area within 2%. Also: with `setSupportFaces({upper})`, the
  cap is not flat (area > 1.5 x flat), `unresolved == 0`, `achieved`.
- New `CurvatureMissedAgainstATightToleranceIsReported`: the existing open cone, Curvature,
  `Solver s; s.tolCurv = 1e-6; op.setSolver(s);`. Measured g2 is 1.8e-3 and g1 1.2e-4 on this
  body. First assert the premise: `ok`, `ASSERT_FALSE(op.fellBackToPosition())`,
  `ASSERT_TRUE(op.continuityMeasured())`,
  `ASSERT_LT(op.g1Error(), s.tolAng)`, `ASSERT_GT(op.g2Error(), s.tolCurv)`,
  `unsupportedEdgeCount() == 0`, `unresolvedEdgeCount() == 0`. Then
  `EXPECT_FALSE(op.supportedContinuityMet())` and `EXPECT_FALSE(op.continuityAchieved())`.
- `TangencyDomesTheCapOnALeaningWall` lambda: `EXPECT_EQ(op.ambiguousEdgeCount(), 0)` and
  `EXPECT_EQ(op.unresolvedEdgeCount(), 0)`.
- New `APositionOnlyFallbackIsNotReportedAsTangent`: a box with its top AND front faces removed
  (the six free edges form a non-planar loop; built like `shellWithFaceRemoved`, dropping the
  highest-z and lowest-y faces). Tangent requested, default solver. Expect `ok` (the void is
  filled), `EXPECT_TRUE(op.fellBackToPosition())`, `EXPECT_FALSE(op.continuityMeasured())`,
  `EXPECT_FALSE(op.supportedContinuityMet())`,
  `EXPECT_FALSE(op.continuityAchieved())`.
  Measured today: `ok`, `g1Error() == 0`, `continuityAchieved() == true`, so this fails
  before the fix.

Not tested, deliberately:
- **Seam-edge dedupe:** there's no meaningful patch ring through the public API that includes a
  seam, and the dedupe is OCCT's own `MapShapesAndUniqueAncestors`.
- **Degenerate ring (no plane):** a ring whose points are collinear can't bound a patch.
- **Split-edge invariance:** the ring is sampled as one assembled wire at a fixed point count
  by arc length, so the split can shift where the samples start by less than one step, but
  never how many there are or how they're weighted.
- **Ring that doesn't assemble into a wire:** its ambiguous edges become Unresolved. That's the
  safe side (asks the user), and the fixture would be an arbitrary broken ring.

## Verification

1. Build `test_patch`; all Patch tests pass.
2. Mutation checks (procedure from the tests plan: clean precheck, `cp` backup, rm
   `build/tests/CMakeFiles/materializr_core.dir/__/src/modeling/PatchOp.cpp.o`, `make` must exit
   0 with the log saved and grepped for `PatchOp.cpp.o`, exact `--gtest_filter`, read the
   failure, restore, `git diff --exit-code`):

   | mutant | edit | must fail | predicted assertion |
   |---|---|---|---|
   | M4 | return `TopoDS::Face(faces.First())` right after `how = Resolve::Unresolved;` | `...FlatterFaceInEitherOrder` | "wall sewn first" domes: area not flat |
   | M5 | `const double ang = std::acos(...)` -> `const double ang = -std::acos(...)` (steepest ranks best; margin logic unchanged) | same | both orders dome |
   | M6 | delete `if (secondAng - bestAng < kClearRad) return TopoDS_Face();` | `EqualLeaningFacesAreNotGuessedBetween` | cap domes, `unresolved` 0 |
   | M7 | delete the `++out.ambiguous` line | `...FlatterFaceInEitherOrder` | `ambiguous == 1` sees 0 |
   | M8 | G2 arm -> `g1ok` only | `CurvatureMissedAgainstATightToleranceIsReported` | `supportedContinuityMet` true |
   | M10 | `const bool fitAtOrder = !planarShortcut && fit.order == order;` -> `= !planarShortcut;` | `APositionOnlyFallbackIsNotReportedAsTangent` | `supportedContinuityMet` true |
   | M9 | `MapShapesAndUniqueAncestors` -> `MapShapesAndAncestors` | none expected | record the result. This documents that the dedupe is defensive and untested (see above) |

3. Full build (the app target too, so the dialog compiles) and full `ctest`; no new failures.
4. Gates: `tools/no_em_dashes.py`, `tools/no_double_build.py`, `tools/units_audit.py` plus
   `git diff --exit-code docs/units-audit.md docs/units-audit-allow.txt`. Regenerate and
   commit if line shifts moved an audited row.
5. No `Co-Authored-By: Claude` trailer; commit on `test/patch-support-ambiguity`.

## Risks

- **Behavior change for a user relying on the old first-ancestor pick.** It was
  construction-order dependent, so nobody could rely on it.
- **Tied edges now hold position instead of blending.** That's intended: the dialog says so and
  one click resolves it.
- **`BRepAdaptor_Surface(f, Standard_False)`:** untrimmed, so the pcurve's (u, v) lands in the
  surface's own parameter space.

## Out of scope

- LoftOp / BoundaryFillOp support logic.
- The fit ladder and GeomPlate parameters.
