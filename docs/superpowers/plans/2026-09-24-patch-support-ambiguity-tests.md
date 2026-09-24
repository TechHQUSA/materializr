# Patch: tests for which support face the tangency follows

**Goal:** Cover `PatchOp::supportFor` (`src/modeling/PatchOp.cpp:164-181`), which has no test
today. It decides which neighbouring face a boundary edge is tangent to. Two paths:

1. An explicitly picked support (`setSupportFaces`, wired to the UI at
   `src/app/Application_InteractiveOps.cpp:1467`) wins.
2. Otherwise the edge's first ancestor face is used. For an edge with a face on both sides
   (a rim with a flange sewn on, the crease of a notch) that choice is silent.

`unsupportedEdgeCount()` is only ever asserted to be 0 in `tests/test_patch.cpp`, and
`setSupportFaces` is never called there.

**Scope:** tests only. No production code changes. Branch `test/patch-support-ambiguity`,
worktree `.worktrees/patch-support-ambiguity`, based on `upstream/main` (c291a41).

## Evidence (throwaway probe, already run and discarded)

Fixture: an open cone frustum (r1=5, r2=3, h=10, lid removed, the same body
`TangencyDomesTheCapOnALeaningWall` uses) with a flat annular flange (r 3..5, z=10) sewn onto
the same rim edge. The rim then has two ancestor faces: the leaning wall and the flange.
Continuity = Tangent, ring = the rim alone. Flat disc area = pi*9 = 28.274.

| support            | ok | unsupported | achieved | g1      | area   |
|--------------------|----|-------------|----------|---------|--------|
| explicit wall      | 1  | 0           | 1        | 5.6e-6  | 99.205 |
| explicit flange    | 1  | 0           | 1        | 0       | 28.274 |
| none, wall sewn first   | 1 | 0       | 1        | 5.6e-6  | 99.205 |
| none, flange sewn first | 1 | 0       | 1        | 0       | 28.274 |

Both explicit rows are identical under either sewing order. Each case ran in under 10 ms (no
GeomPlate hang on the flange case, which is the flat-boundary configuration that
`tryPlanarFace` exists for). Heal outcome was `SewFailed` in every row, which is expected: the
rim already has two faces, so the patch comes back as its own surface body and the tests read
`patchFace()` rather than the healed body.

**Finding (not fixed here):** with no explicit pick, identical geometry gives a domed cap or a
flat one depending only on which face was sewn first, because that orders the rim's ancestor
list. See "Out of scope".

## Task 1: add the tests to `tests/test_patch.cpp`

`test_patch` is already registered in `tests/CMakeLists.txt`; no CMake change.

Add to the include block:

```cpp
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakeWire.hxx>
#include <TopTools_ListIteratorOfListOfShape.hxx>
#include <TopoDS_Vertex.hxx>
#include <gp_Ax2.hxx>
#include <gp_Circ.hxx>
#include <gp_Pln.hxx>
```

Append at the end of the file:

```cpp
// ── Tier 3: which neighbour the tangency follows ────────────────────────────
//
// An edge with a face on both sides (a rim with a flange sewn onto it, the
// crease a patch bridges in a notch) has two candidate supports, and the patch
// comes out differently depending on which one it is tangent to. The open cone
// frustum from the tangency test, with a flat flange sewn onto the same rim,
// makes the difference measurable: tangent to the leaning wall the cap has to
// dome, while tangent to the flange - which lies in the plane of the rim - the
// flat disc already is tangent.

namespace {

constexpr double kFlangeR1 = 5.0, kFlangeR2 = 3.0, kFlangeH = 10.0;

struct FlangedRim {
    TopoDS_Shape shell;  // cone base + wall + flange; the lid is the void
    TopoDS_Edge  rim;    // carried by both the wall and the flange
    TopoDS_Face  wall, flange;
    TopoDS_Face  base;   // a face of the same body that does NOT carry the rim
    bool         valid = false;
};

// `flangeFirst` changes nothing but the order the faces reach the sewing, and
// with it the order of the rim's ancestor list. The geometry is identical.
FlangedRim flangedRim(bool flangeFirst) {
    const TopoDS_Shape cone =
        BRepPrimAPI_MakeCone(kFlangeR1, kFlangeR2, kFlangeH).Shape();
    const gp_Ax2 ax(gp_Pnt(0, 0, kFlangeH), gp_Dir(0, 0, 1));
    const TopoDS_Wire outer = BRepBuilderAPI_MakeWire(
        BRepBuilderAPI_MakeEdge(gp_Circ(ax, kFlangeR1)).Edge()).Wire();
    const TopoDS_Wire inner = BRepBuilderAPI_MakeWire(
        BRepBuilderAPI_MakeEdge(gp_Circ(ax, kFlangeR2)).Edge()).Wire();
    BRepBuilderAPI_MakeFace annulus(gp_Pln(ax), outer);
    annulus.Add(TopoDS::Wire(inner.Reversed()));

    // The cone's lid is the face whose centre sits highest.
    TopoDS_Face lid;
    double top = -1e30;
    for (TopExp_Explorer ex(cone, TopAbs_FACE); ex.More(); ex.Next()) {
        GProp_GProps g;
        BRepGProp::SurfaceProperties(ex.Current(), g);
        if (g.CentreOfMass().Z() > top) {
            top = g.CentreOfMass().Z();
            lid = TopoDS::Face(ex.Current());
        }
    }
    BRepBuilderAPI_Sewing sew(1e-6);
    if (flangeFirst) sew.Add(annulus.Face());
    for (TopExp_Explorer ex(cone, TopAbs_FACE); ex.More(); ex.Next())
        if (!ex.Current().IsSame(lid)) sew.Add(ex.Current());
    if (!flangeFirst) sew.Add(annulus.Face());
    sew.Perform();

    FlangedRim out;
    out.shell = sew.SewedShape();
    for (TopExp_Explorer ex(out.shell, TopAbs_FACE); ex.More(); ex.Next()) {
        GProp_GProps g;
        BRepGProp::SurfaceProperties(ex.Current(), g);
        if (std::abs(g.CentreOfMass().Z()) < 1e-6) out.base = TopoDS::Face(ex.Current());
    }
    TopTools_IndexedDataMapOfShapeListOfShape anc;
    TopExp::MapShapesAndAncestors(out.shell, TopAbs_EDGE, TopAbs_FACE, anc);
    auto onRim = [](const TopoDS_Vertex& v) {
        const gp_Pnt p = BRep_Tool::Pnt(v);
        return std::abs(p.Z() - kFlangeH) < 1e-6 &&
               std::abs(std::hypot(p.X(), p.Y()) - kFlangeR2) < 1e-6;
    };
    int candidates = 0;
    for (int i = 1; i <= anc.Extent(); ++i) {
        const TopoDS_Edge& e = TopoDS::Edge(anc.FindKey(i));
        if (BRep_Tool::Degenerated(e)) continue;
        TopoDS_Vertex v0, v1;
        TopExp::Vertices(e, v0, v1);
        // Both ends on the rim circle: the closed rim edge, not the cone's
        // seam line, which has one end there and one on the base.
        if (!onRim(v0) || !onRim(v1)) continue;
        ++candidates;
        out.rim = e;
        const TopTools_ListOfShape& faces = anc.FindFromIndex(i);
        if (faces.Extent() != 2) continue;
        for (TopTools_ListIteratorOfListOfShape it(faces); it.More(); it.Next()) {
            GProp_GProps g;
            BRepGProp::SurfaceProperties(it.Value(), g);
            const bool isFlange = std::abs(g.CentreOfMass().Z() - kFlangeH) < 1e-6;
            (isFlange ? out.flange : out.wall) = TopoDS::Face(it.Value());
        }
    }
    // One sewn rim carried by two distinct faces, plus a face that is not one
    // of them. Two unsewn coincident rim edges would show up as candidates > 1.
    out.valid = candidates == 1 && !out.wall.IsNull() && !out.flange.IsNull() &&
                !out.wall.IsSame(out.flange) && !out.base.IsNull() &&
                !out.base.IsSame(out.wall) && !out.base.IsSame(out.flange);
    return out;
}

// BaseThenWall passes {base, wall}: the base is a face of the same body that
// does not carry the rim, and must be skipped rather than used.
enum class Support { Automatic, Wall, Flange, BaseThenWall };

struct CapResult {
    bool   ok = false;
    double area = -1.0;
    double g1 = 0.0;
    bool   achieved = false;
    int    unsupported = -1;
};

CapResult tangentCap(bool flangeFirst, Support pick) {
    const FlangedRim f = flangedRim(flangeFirst);
    CapResult r;
    if (!f.valid) {
        ADD_FAILURE() << "fixture: expected one rim edge carried by the wall and the "
                         "flange, and a separate base face";
        return r;
    }
    Document doc;
    const int id = doc.addBody(f.shell, "FlangedCone");
    PatchOp op;
    op.setBody(id);
    op.setEdges({f.rim});
    op.setContinuity(PatchOp::Continuity::Tangent);
    if (pick == Support::Wall) op.setSupportFaces({f.wall});
    if (pick == Support::Flange) op.setSupportFaces({f.flange});
    if (pick == Support::BaseThenWall) op.setSupportFaces({f.base, f.wall});
    r.ok = op.execute(doc);
    if (r.ok) r.area = surfaceArea(op.patchFace());
    r.g1 = op.g1Error();
    r.achieved = op.continuityAchieved();
    r.unsupported = op.unsupportedEdgeCount();
    return r;
}

} // namespace

TEST(Patch, AnExplicitSupportDecidesWhichFaceTheTangencyFollows) {
    const double flat = M_PI * kFlangeR2 * kFlangeR2;
    for (bool flangeFirst : {false, true}) {
        SCOPED_TRACE(flangeFirst ? "flange sewn first" : "wall sewn first");

        const CapResult wall = tangentCap(flangeFirst, Support::Wall);
        ASSERT_TRUE(wall.ok);
        EXPECT_EQ(wall.unsupported, 0);
        EXPECT_TRUE(wall.achieved);
        EXPECT_LT(wall.g1, 1e-3) << "tangency error, radians";
        EXPECT_GT(wall.area, flat * 1.5) << "tangent to the leaning wall, the cap domes";

        const CapResult flange = tangentCap(flangeFirst, Support::Flange);
        ASSERT_TRUE(flange.ok);
        EXPECT_EQ(flange.unsupported, 0);
        EXPECT_TRUE(flange.achieved);
        EXPECT_LT(flange.g1, 1e-3);
        EXPECT_NEAR(flange.area, flat, flat * 0.02)
            << "tangent to a flange in the rim's plane, the flat disc already is";
    }
}

TEST(Patch, AnExplicitSupportThatDoesNotCarryTheEdgeIsSkipped) {
    // Picked faces are matched to boundary edges by topology, so a pick that
    // does not carry the edge must be passed over for the next one, not used.
    // The base is horizontal: used as a support (or thrown out by the kernel
    // and the ladder falling back) it can only give a flat cap, so a domed one
    // means the wall - the second pick - was taken. Under "flange sewn first"
    // the automatic choice would be flat too, so there the dome also proves
    // the explicit list was honoured rather than skipped entirely.
    const double flat = M_PI * kFlangeR2 * kFlangeR2;
    for (bool flangeFirst : {false, true}) {
        SCOPED_TRACE(flangeFirst ? "flange sewn first" : "wall sewn first");
        const CapResult r = tangentCap(flangeFirst, Support::BaseThenWall);
        ASSERT_TRUE(r.ok);
        EXPECT_EQ(r.unsupported, 0);
        EXPECT_TRUE(r.achieved);
        EXPECT_LT(r.g1, 1e-3);
        EXPECT_GT(r.area, flat * 1.5) << "tangent to the wall, the cap domes";
    }
}

TEST(Patch, WithNoPickAnAmbiguousEdgeFollowsOneWholeSupport) {
    // Which one is deliberately not pinned: today it is whichever face heads the
    // edge's ancestor list (PatchOp::supportFor), so it follows the order the
    // faces were built in. What is pinned is that the result is one of the two
    // explicit outcomes - the tangency is neither dropped nor blended into a
    // surface that follows neither face.
    for (bool flangeFirst : {false, true}) {
        SCOPED_TRACE(flangeFirst ? "flange sewn first" : "wall sewn first");
        const CapResult wall = tangentCap(flangeFirst, Support::Wall);
        const CapResult flange = tangentCap(flangeFirst, Support::Flange);
        const CapResult picked = tangentCap(flangeFirst, Support::Automatic);
        ASSERT_TRUE(wall.ok);
        ASSERT_TRUE(flange.ok);
        ASSERT_TRUE(picked.ok);

        EXPECT_EQ(picked.unsupported, 0) << "an edge with two faces is supported, not bare";
        EXPECT_TRUE(picked.achieved);
        const bool followsWall = std::abs(picked.area - wall.area) <= wall.area * 1e-3;
        const bool followsFlange =
            std::abs(picked.area - flange.area) <= flange.area * 1e-3;
        EXPECT_NE(followsWall, followsFlange)
            << "area " << picked.area << " should match the wall cap (" << wall.area
            << ") or the flange cap (" << flange.area << "), and only one";
    }
}
```

## Task 2: prove the tests bite (mutation checks)

Run from the worktree root. Per project memory, delete the object before each mutant build and
after the restore (a same-second edit-build can leave `make` believing it is current), and
confirm the log shows `Building CXX object ...PatchOp.cpp.o`.

```
OBJ=build/tests/CMakeFiles/materializr_core.dir/__/src/modeling/PatchOp.cpp.o
git diff --exit-code -- src/modeling/PatchOp.cpp     # precheck: file must be clean
cp src/modeling/PatchOp.cpp "$TMPDIR/PatchOp.cpp.orig"
# apply mutant, then:
rm -f "$OBJ"
make -C build test_patch > "$TMPDIR/mutant-build.log" 2>&1 || { echo BUILD FAILED; exit 1; }
grep -q 'PatchOp.cpp.o' "$TMPDIR/mutant-build.log" || { echo NOT REBUILT; exit 1; }
build/tests/test_patch --gtest_filter='<exact test name>'   # must exit nonzero
# restore:
cp "$TMPDIR/PatchOp.cpp.orig" src/modeling/PatchOp.cpp && rm -f "$OBJ"
git diff --exit-code -- src/modeling/PatchOp.cpp
```

Each mutant counts as killed only if the named test fails on the assertion the table predicts
(read the failure text, not just the exit code).

| mutant | edit to `supportFor` | test that must fail | predicted failing assertion |
|---|---|---|---|
| M1 | delete the `m_supports` loop (explicit pick ignored) | `Patch.AnExplicitSupportDecidesWhichFaceTheTangencyFollows` | flange pick under "wall sewn first" domes: `EXPECT_NEAR(flange.area, flat, ...)` |
| M2 | `if (!f.IsNull()) return f;` (no carries-edge check) | `Patch.AnExplicitSupportThatDoesNotCarryTheEdgeIsSkipped` | base used (or rejected by the kernel): cap flat, `EXPECT_GT(r.area, flat * 1.5)` fails |
| M3 | `return TopoDS_Face();` when `faces.Extent() > 1` | `Patch.WithNoPickAnAmbiguousEdgeFollowsOneWholeSupport` | `EXPECT_EQ(picked.unsupported, 0)` sees 1 |

M2's exact path is not measured yet (a G1 constraint on a face that does not carry the edge may
throw and fall down the ladder, or fit against the horizontal base); both end flat, which the
area assertion catches. Record which one happened. If the test does not fail, it does not bite
and must be revised before commit.

## Task 3: verify

From the worktree `build/` (UNSANDBOXED, per project memory):

- `ctest -R '^test_patch$' --no-tests=error --output-on-failure`
- full suite: `ctest --output-on-failure`, no new failures
- gates from the repo root: `python3 tools/no_em_dashes.py`,
  `python3 tools/units_audit.py && git diff --exit-code docs/units-audit.md docs/units-audit-allow.txt`,
  `python3 tools/no_double_build.py`

## Constraints

- Tests only. No change to `PatchOp.cpp` or `PatchOp.h` survives this change
  (`git diff --exit-code -- src/` before commit).
- No em dashes in new code, comments, or commit message (`tools/no_em_dashes.py`).
- No `Co-Authored-By: Claude` trailer (project convention for materializr).
- Commit on `test/patch-support-ambiguity` only. Do not touch the main checkout, which is on the
  user's `feature/sketch-fillet-and-revolve-tools`.

## Out of scope (reported to the user, not fixed)

1. **Order-dependent automatic support.** Shown above: same geometry, domed or flat depending on
   sewing order. Fixing it is a product decision (which face should win, or should the op
   surface an ambiguous-edge count so the panel can ask). The second test is written so it
   keeps passing under any fix that still picks one whole face.
2. **Mixed ring tangency.** Separate probe: a wedge knife edge (30 degree faces) plus three
   edges in open air, Tangent requested. The patch came back exactly flat with g1 = 0.524 rad
   (the full 30 degrees) whichever knife face was picked. `PatchOp.h` says an unsupported edge
   "falls back to C0 for that edge alone (the rest of the ring keeps its continuity)"; in this
   one configuration the rest of the ring did not. The op still reported
   `continuityAchieved() == false` (because `unsupported > 0`), so nothing is mislabelled. One
   data point, so no doc change here.
