// Patch (Tier 1 + 2): an N-sided surface fitted across a ring of edges, held
// at position (C0), tangent (G1) or curvature-continuous (G2) to the faces the
// edges came from, and sewn back into the body so the void is actually filled.
//
// The discriminating test is TangencyDomesTheCapOnALeaningWall: one rim, one
// solver, only the continuity changed. Position has no reason to leave the
// plane of the rim, so it lands as a flat disc. Tangent has to leave the rim
// along the wall, which no flat disc can do, so it domes. If the continuity
// were being dropped on the floor - as it silently is when the enumerator is
// spelled the way the kernel documents it - those two areas would match.
//
// PerpendicularWallsDegradeToPositionAndSaySo pins the other half: where the
// solver genuinely cannot deliver tangency, the void is still filled and the op
// reports that it fell back, rather than handing over a flat patch labelled
// tangent.
#include <gtest/gtest.h>

#include "core/Document.h"
#include "core/History.h"
#include "modeling/PatchOp.h"

#include <BRepAdaptor_Surface.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_Sewing.hxx>
#include <BRepGProp.hxx>
#include <BRepPrimAPI_MakeBox.hxx>
#include <BRepPrimAPI_MakeCone.hxx>
#include <BRepPrimAPI_MakeCylinder.hxx>
#include <BRep_Tool.hxx>
#include <GProp_GProps.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopTools_IndexedDataMapOfShapeListOfShape.hxx>
#include <TopoDS.hxx>
#include <gp_Pnt.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakeWire.hxx>
#include <TopTools_ListIteratorOfListOfShape.hxx>
#include <TopoDS_Vertex.hxx>
#include <gp_Ax2.hxx>
#include <gp_Circ.hxx>
#include <gp_Pln.hxx>

#include <cmath>
#include <vector>

namespace {

double vol(const TopoDS_Shape& s) {
    GProp_GProps g;
    BRepGProp::VolumeProperties(s, g);
    return g.Mass();
}

double surfaceArea(const TopoDS_Shape& s) {
    GProp_GProps g;
    BRepGProp::SurfaceProperties(s, g);
    return g.Mass();
}

// Every face of `solid` except the one whose centre is highest / lowest along
// Z, sewn back into an open shell - i.e. a body with a hole in it, which is
// what this tool exists to repair.
TopoDS_Shape shellWithFaceRemoved(const TopoDS_Shape& solid, bool removeTop) {
    TopoDS_Face victim;
    double best = removeTop ? -1e30 : 1e30;
    for (TopExp_Explorer ex(solid, TopAbs_FACE); ex.More(); ex.Next()) {
        GProp_GProps g;
        BRepGProp::SurfaceProperties(ex.Current(), g);
        const double z = g.CentreOfMass().Z();
        if (removeTop ? (z > best) : (z < best)) {
            best = z;
            victim = TopoDS::Face(ex.Current());
        }
    }
    BRepBuilderAPI_Sewing sew(1e-6);
    for (TopExp_Explorer ex(solid, TopAbs_FACE); ex.More(); ex.Next())
        if (!ex.Current().IsSame(victim)) sew.Add(ex.Current());
    sew.Perform();
    return sew.SewedShape();
}

// The open boundary of `shape`: edges carried by exactly one face.
std::vector<TopoDS_Edge> freeEdges(const TopoDS_Shape& shape) {
    TopTools_IndexedDataMapOfShapeListOfShape anc;
    TopExp::MapShapesAndAncestors(shape, TopAbs_EDGE, TopAbs_FACE, anc);
    std::vector<TopoDS_Edge> out;
    for (int i = 1; i <= anc.Extent(); ++i) {
        const TopoDS_Edge& e = TopoDS::Edge(anc.FindKey(i));
        if (BRep_Tool::Degenerated(e)) continue;
        if (anc.FindFromIndex(i).Extent() == 1) out.push_back(e);
    }
    return out;
}

} // namespace

// ── Tier 1: fill the void ───────────────────────────────────────────────────

TEST(Patch, FlatLidClosesTheBoxBackToItsOriginalVolume) {
    Document doc;
    const TopoDS_Shape box = BRepPrimAPI_MakeBox(10.0, 10.0, 10.0).Shape();
    const TopoDS_Shape open = shellWithFaceRemoved(box, /*removeTop=*/true);
    const int id = doc.addBody(open, "Open");
    const std::vector<TopoDS_Edge> rim = freeEdges(open);
    ASSERT_EQ(rim.size(), 4u) << "a box missing one face has a four-edge rim";

    PatchOp op;
    op.setBody(id);
    op.setEdges(rim);
    op.setContinuity(PatchOp::Continuity::Position);
    ASSERT_TRUE(op.execute(doc));

    EXPECT_TRUE(op.healedIntoBody()) << "the patch should be sewn in, not "
                                        "added as a loose surface";
    EXPECT_NEAR(vol(doc.getBody(id)), 1000.0, 1.0);
    EXPECT_EQ(freeEdges(doc.getBody(id)).size(), 0u) << "no hole left";
    EXPECT_LT(op.g0Error(), 1e-3);
}

TEST(Patch, UndoPutsTheHoleBack) {
    Document doc;
    const TopoDS_Shape open =
        shellWithFaceRemoved(BRepPrimAPI_MakeBox(10.0, 10.0, 10.0).Shape(), true);
    const int id = doc.addBody(open, "Open");

    PatchOp op;
    op.setBody(id);
    op.setEdges(freeEdges(open));
    op.setContinuity(PatchOp::Continuity::Position);
    ASSERT_TRUE(op.execute(doc));
    ASSERT_EQ(freeEdges(doc.getBody(id)).size(), 0u);

    ASSERT_TRUE(op.undo(doc));
    EXPECT_EQ(freeEdges(doc.getBody(id)).size(), 4u);
}

// ── Tier 2: the continuity actually reaches the solver ──────────────────────

TEST(Patch, TangencyDomesTheCapOnALeaningWall) {
    // A cone frustum, lid removed. The wall leans ~11 degrees off vertical, so
    // a tangent cap has to leave the rim at that angle and dome - it cannot be
    // the flat disc that satisfies position alone.
    const double r1 = 5.0, r2 = 3.0, h = 10.0;
    const double flatArea = M_PI * r2 * r2;

    auto cap = [&](PatchOp::Continuity c, double& outArea, double& outG1,
                   bool& outAchieved) {
        Document doc;
        const TopoDS_Shape open = shellWithFaceRemoved(
            BRepPrimAPI_MakeCone(r1, r2, h).Shape(), /*removeTop=*/true);
        const int id = doc.addBody(open, "OpenCone");
        PatchOp op;
        op.setBody(id);
        op.setEdges(freeEdges(open));
        op.setContinuity(c);
        const bool ok = op.execute(doc);
        outArea = ok ? surfaceArea(op.patchFace()) : -1.0;
        outG1 = op.g1Error();
        outAchieved = op.continuityAchieved();
        EXPECT_EQ(op.unsupportedEdgeCount(), 0)
            << "the rim sits on the conical wall, so it has a support to blend into";
        EXPECT_EQ(op.ambiguousEdgeCount(), 0) << "one face on the rim: nothing to choose";
        EXPECT_EQ(op.unresolvedEdgeCount(), 0);
        return ok;
    };

    double flat = 0, domed = 0, g1flat = 0, g1domed = 0;
    bool achFlat = false, achDomed = false;
    ASSERT_TRUE(cap(PatchOp::Continuity::Position, flat, g1flat, achFlat));
    ASSERT_TRUE(cap(PatchOp::Continuity::Tangent, domed, g1domed, achDomed));

    EXPECT_NEAR(flat, flatArea, flatArea * 0.02) << "position-only stays a disc";
    EXPECT_TRUE(achDomed) << "an 11-degree wall is well inside the solver's reach";
    EXPECT_LT(g1domed, 1e-3) << "tangency error, radians";
    EXPECT_GT(domed, flatArea * 1.5) << "a tangent cap has to bulge";
}

TEST(Patch, CurvatureContinuityIsAskedForWithTheRightEnumerator) {
    // GeomAbs_G2 is the documented spelling and the one that throws; the op has
    // to send the enumerator whose ordinal is 2. If that regressed, every
    // curvature fit would fall down the ladder to position-only and the cap
    // would come back flat.
    Document doc;
    const TopoDS_Shape open = shellWithFaceRemoved(
        BRepPrimAPI_MakeCone(5.0, 3.0, 10.0).Shape(), true);
    const int id = doc.addBody(open, "OpenCone");

    PatchOp op;
    op.setBody(id);
    op.setEdges(freeEdges(open));
    op.setContinuity(PatchOp::Continuity::Curvature);
    ASSERT_TRUE(op.execute(doc));
    EXPECT_LT(op.g1Error(), 0.05) << "a curvature fit is tangent too";
    EXPECT_GT(surfaceArea(op.patchFace()), M_PI * 9.0 * 1.5);
}

TEST(Patch, PerpendicularWallsDegradeToPositionAndSaySo) {
    // A flat lid on vertical walls: the tangent solution would have to leave the
    // rim vertically and balloon without limit, and GeomPlate discards the
    // constraint rather than chasing it. What must NOT happen is a flat patch
    // reported as tangent, or a corrupted body.
    Document doc;
    const TopoDS_Shape open =
        shellWithFaceRemoved(BRepPrimAPI_MakeBox(10.0, 10.0, 10.0).Shape(), true);
    const int id = doc.addBody(open, "Open");

    PatchOp op;
    op.setBody(id);
    op.setEdges(freeEdges(open));
    op.setContinuity(PatchOp::Continuity::Tangent);
    ASSERT_TRUE(op.execute(doc)) << "the void still gets filled";
    EXPECT_FALSE(op.continuityAchieved()) << "and the op admits the tangency failed";
    EXPECT_TRUE(op.healedIntoBody());
    EXPECT_EQ(freeEdges(doc.getBody(id)).size(), 0u);
    EXPECT_NEAR(vol(doc.getBody(id)), 1000.0, 1.0);
}

// ── Solver knobs are wired, not decorative ──────────────────────────────────

TEST(Patch, SamplesPerCurveChangeTheFit) {
    auto fitError = [](int nbPts) {
        Document doc;
        const TopoDS_Shape open = shellWithFaceRemoved(
            BRepPrimAPI_MakeCone(5.0, 3.0, 10.0).Shape(), true);
        const int id = doc.addBody(open, "OpenCone");
        PatchOp op;
        op.setBody(id);
        op.setEdges(freeEdges(open));
        op.setContinuity(PatchOp::Continuity::Tangent);
        PatchOp::Solver s;
        s.nbPtsOnCur = nbPts;
        op.setSolver(s);
        return op.execute(doc) ? op.g0Error() : -1.0;
    };
    const double coarse = fitError(5);
    const double fine = fitError(30);
    ASSERT_GE(coarse, 0.0);
    ASSERT_GE(fine, 0.0);
    EXPECT_NE(coarse, fine) << "nbPtsOnCur reached the solver";
}

// ── Standalone patch (no body to heal) ──────────────────────────────────────

TEST(Patch, LooseRingBecomesItsOwnSurfaceBody) {
    Document doc;
    const gp_Pnt a(0, 0, 0), b(10, 0, 0), c(10, 10, 3), d(0, 10, 3);
    std::vector<TopoDS_Edge> ring = {
        BRepBuilderAPI_MakeEdge(a, b), BRepBuilderAPI_MakeEdge(b, c),
        BRepBuilderAPI_MakeEdge(c, d), BRepBuilderAPI_MakeEdge(d, a)};

    PatchOp op;
    op.setEdges(ring);          // no body
    op.setContinuity(PatchOp::Continuity::Position);
    ASSERT_TRUE(op.execute(doc));
    EXPECT_FALSE(op.healedIntoBody());
    EXPECT_EQ(doc.getAllBodyIds().size(), 1u);

    const OperationDiff diff = op.captureDiff();
    EXPECT_EQ(diff.created.size(), 1u);
    EXPECT_TRUE(diff.modifiedBefore.empty());

    ASSERT_TRUE(op.undo(doc));
    EXPECT_TRUE(doc.getAllBodyIds().empty());
}

// ── Round trip ──────────────────────────────────────────────────────────────

TEST(Patch, ParamsRoundTrip) {
    Document doc;
    const TopoDS_Shape open = shellWithFaceRemoved(
        BRepPrimAPI_MakeCone(5.0, 3.0, 10.0).Shape(), true);
    const int id = doc.addBody(open, "OpenCone");

    PatchOp op;
    op.setBody(id);
    op.setEdges(freeEdges(open));
    op.setContinuity(PatchOp::Continuity::Curvature);
    PatchOp::Solver s;
    s.nbPtsOnCur = 22;
    s.maxDeg = 11;
    s.tol3d = 5e-4;
    op.setSolver(s);
    ASSERT_TRUE(op.execute(doc));

    const std::string blob = op.serializeParams();
    PatchOp back;
    ASSERT_TRUE(back.deserializeParams(blob));
    EXPECT_EQ(back.getBodyId(), id);
    EXPECT_EQ(back.edgeCount(), op.edgeCount());
    EXPECT_EQ(static_cast<int>(back.continuity()),
              static_cast<int>(PatchOp::Continuity::Curvature));
    EXPECT_EQ(back.solver().nbPtsOnCur, 22);
    EXPECT_EQ(back.solver().maxDeg, 11);
    EXPECT_NEAR(back.solver().tol3d, 5e-4, 1e-12);

    // A reloaded patch re-fits against the live body rather than replaying a
    // baked shape.
    Document doc2;
    const int id2 = doc2.addBody(open, "Open");
    ASSERT_EQ(id2, id) << "fixture assumption: same first body id";
    EXPECT_TRUE(back.execute(doc2));
    EXPECT_EQ(freeEdges(doc2.getBody(id2)).size(), 0u);
}

TEST(Patch, RefusesAGarbageBlob) {
    PatchOp op;
    EXPECT_FALSE(op.deserializeParams(""));
    EXPECT_FALSE(op.deserializeParams("body=0;ne=-1;brep=4:junk"));
    EXPECT_FALSE(op.deserializeParams("body=0;ne=2;ns=0;brep=99999999999999:x"));
    EXPECT_FALSE(op.deserializeParams("body=0;ne=2;ns=0;t3d=nan;brep=2:xx"));
}

// ── Why a patch didn't join the body ───────────────────────────────────────
//
// Three different situations hand the user the same loose surface, and they
// want three different things done next. The one that reads as the tool
// ignoring you is a hole that goes right THROUGH: capping one end cannot close
// the body, so the patch correctly refuses to sew - and used to say nothing at
// all about why.

TEST(Patch, AClosedBodyReportsThatThereIsNothingToSewInto) {
    Document doc;
    const TopoDS_Shape box = BRepPrimAPI_MakeBox(10.0, 10.0, 10.0).Shape();
    const int id = doc.addBody(box, "Box");

    // The four top edges of an intact solid: a perfectly good ring, on a body
    // with no opening anywhere.
    const TopoDS_Face top = [&] {
        TopoDS_Face best;
        double bestZ = -1e30;
        for (TopExp_Explorer ex(box, TopAbs_FACE); ex.More(); ex.Next()) {
            GProp_GProps g;
            BRepGProp::SurfaceProperties(ex.Current(), g);
            if (g.CentreOfMass().Z() > bestZ) { bestZ = g.CentreOfMass().Z(); best = TopoDS::Face(ex.Current()); }
        }
        return best;
    }();
    std::vector<TopoDS_Edge> ring;
    for (TopExp_Explorer ex(top, TopAbs_EDGE); ex.More(); ex.Next())
        ring.push_back(TopoDS::Edge(ex.Current()));
    ASSERT_EQ(ring.size(), 4u);

    PatchOp op;
    op.setBody(id);
    op.setEdges(ring);
    op.setContinuity(PatchOp::Continuity::Position);
    ASSERT_TRUE(op.execute(doc)) << "the surface still fits";

    EXPECT_FALSE(op.healedIntoBody());
    EXPECT_EQ(op.healOutcome(), PatchOp::Heal::BodyIsClosed)
        << "and the panel can now say WHY, instead of dropping a silent extra body";
    EXPECT_EQ(doc.getAllBodyIds().size(), 2u) << "the patch is its own surface";
    EXPECT_NEAR(vol(doc.getBody(id)), 1000.0, 1e-6) << "the solid is untouched";
}

TEST(Patch, HealingReportsItself) {
    Document doc;
    const TopoDS_Shape open =
        shellWithFaceRemoved(BRepPrimAPI_MakeBox(10.0, 10.0, 10.0).Shape(), true);
    const int id = doc.addBody(open, "Open");

    PatchOp op;
    op.setBody(id);
    op.setEdges(freeEdges(open));
    op.setContinuity(PatchOp::Continuity::Position);
    ASSERT_TRUE(op.execute(doc));
    EXPECT_EQ(op.healOutcome(), PatchOp::Heal::Sewn);
}

TEST(Patch, EdgesFromNoBodyReportNoSingleBody) {
    Document doc;
    const gp_Pnt a(0, 0, 0), b(10, 0, 0), c(10, 10, 3), d(0, 10, 3);
    PatchOp op;
    op.setEdges({BRepBuilderAPI_MakeEdge(a, b), BRepBuilderAPI_MakeEdge(b, c),
                 BRepBuilderAPI_MakeEdge(c, d), BRepBuilderAPI_MakeEdge(d, a)});
    op.setContinuity(PatchOp::Continuity::Position);
    ASSERT_TRUE(op.execute(doc));
    EXPECT_EQ(op.healOutcome(), PatchOp::Heal::NoSingleBody);
}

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
    int    ambiguous = -1;
    int    unresolved = -1;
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
    r.ambiguous = op.ambiguousEdgeCount();
    r.unresolved = op.unresolvedEdgeCount();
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
        EXPECT_EQ(wall.ambiguous, 0) << "an explicit pick resolves the edge";
        EXPECT_EQ(wall.unresolved, 0);

        const CapResult flange = tangentCap(flangeFirst, Support::Flange);
        ASSERT_TRUE(flange.ok);
        EXPECT_EQ(flange.unsupported, 0);
        EXPECT_TRUE(flange.achieved);
        EXPECT_LT(flange.g1, 1e-3);
        EXPECT_NEAR(flange.area, flat, flat * 0.02)
            << "tangent to a flange in the rim's plane, the flat disc already is";
        EXPECT_EQ(flange.ambiguous, 0);
        EXPECT_EQ(flange.unresolved, 0);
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
        EXPECT_EQ(r.ambiguous, 0);
        EXPECT_EQ(r.unresolved, 0);
    }
}

TEST(Patch, WithNoPickAnAmbiguousEdgeFollowsTheFlatterFaceInEitherOrder) {
    // The flange lies in the plane of the rim, the wall leans ~11 degrees off
    // vertical: the flange is the flatter support, whichever face was sewn
    // first. The edge is reported as ambiguous so the panel can say a choice
    // was made for the user.
    const double flat = M_PI * kFlangeR2 * kFlangeR2;
    for (bool flangeFirst : {false, true}) {
        SCOPED_TRACE(flangeFirst ? "flange sewn first" : "wall sewn first");
        const CapResult picked = tangentCap(flangeFirst, Support::Automatic);
        ASSERT_TRUE(picked.ok);
        EXPECT_EQ(picked.unsupported, 0);
        EXPECT_EQ(picked.ambiguous, 1);
        EXPECT_EQ(picked.unresolved, 0);
        EXPECT_TRUE(picked.achieved);
        EXPECT_NEAR(picked.area, flat, flat * 0.02);
    }
}

// Two faces leaning alike are not guessed between. The rim of the same open
// frustum, with a mirrored cone sewn on above it (an hourglass waist): tangent
// to the lower wall the cap domes up, tangent to the upper one it domes down,
// and neither is flatter. Picking one by construction order is what this
// replaced, so the edge holds position until a face is picked.

namespace {

struct HourglassRim {
    TopoDS_Shape shell;
    TopoDS_Edge  rim;
    TopoDS_Face  upper;
    bool         valid = false;
};

HourglassRim hourglassRim(bool upperFirst) {
    const TopoDS_Shape lower = BRepPrimAPI_MakeCone(kFlangeR1, kFlangeR2, kFlangeH).Shape();
    const TopoDS_Shape above = BRepPrimAPI_MakeCone(
        gp_Ax2(gp_Pnt(0, 0, kFlangeH), gp_Dir(0, 0, 1)), kFlangeR2, kFlangeR1, kFlangeH).Shape();
    auto isCone = [](const TopoDS_Shape& f) {
        return BRepAdaptor_Surface(TopoDS::Face(f)).GetType() == GeomAbs_Cone;
    };
    std::vector<TopoDS_Shape> lowerFaces, upperFaces;
    for (TopExp_Explorer ex(lower, TopAbs_FACE); ex.More(); ex.Next()) {
        GProp_GProps g;
        BRepGProp::SurfaceProperties(ex.Current(), g);
        // Keep the lower cone's wall and its base; its lid is the void.
        if (isCone(ex.Current()) || std::abs(g.CentreOfMass().Z()) < 1e-6)
            lowerFaces.push_back(ex.Current());
    }
    for (TopExp_Explorer ex(above, TopAbs_FACE); ex.More(); ex.Next())
        if (isCone(ex.Current())) upperFaces.push_back(ex.Current());

    BRepBuilderAPI_Sewing sew(1e-6);
    if (upperFirst) for (const auto& f : upperFaces) sew.Add(f);
    for (const auto& f : lowerFaces) sew.Add(f);
    if (!upperFirst) for (const auto& f : upperFaces) sew.Add(f);
    sew.Perform();

    HourglassRim out;
    out.shell = sew.SewedShape();
    TopTools_IndexedDataMapOfShapeListOfShape anc;
    TopExp::MapShapesAndUniqueAncestors(out.shell, TopAbs_EDGE, TopAbs_FACE, anc);
    auto onRim = [](const TopoDS_Vertex& v) {
        const gp_Pnt p = BRep_Tool::Pnt(v);
        return std::abs(p.Z() - kFlangeH) < 1e-6 &&
               std::abs(std::hypot(p.X(), p.Y()) - kFlangeR2) < 1e-6;
    };
    int candidates = 0;
    TopoDS_Face lowerWall;
    for (int i = 1; i <= anc.Extent(); ++i) {
        const TopoDS_Edge& e = TopoDS::Edge(anc.FindKey(i));
        if (BRep_Tool::Degenerated(e)) continue;
        TopoDS_Vertex v0, v1;
        TopExp::Vertices(e, v0, v1);
        if (!onRim(v0) || !onRim(v1)) continue;
        ++candidates;
        out.rim = e;
        const TopTools_ListOfShape& faces = anc.FindFromIndex(i);
        if (faces.Extent() != 2) continue;
        for (TopTools_ListIteratorOfListOfShape it(faces); it.More(); it.Next()) {
            GProp_GProps g;
            BRepGProp::SurfaceProperties(it.Value(), g);
            (g.CentreOfMass().Z() > kFlangeH ? out.upper : lowerWall) = TopoDS::Face(it.Value());
        }
    }
    out.valid = candidates == 1 && !out.upper.IsNull() && !lowerWall.IsNull() &&
                !out.upper.IsSame(lowerWall);
    return out;
}

} // namespace

TEST(Patch, EqualLeaningFacesAreNotGuessedBetween) {
    const double flat = M_PI * kFlangeR2 * kFlangeR2;
    for (bool upperFirst : {false, true}) {
        SCOPED_TRACE(upperFirst ? "upper sewn first" : "lower sewn first");
        const HourglassRim h = hourglassRim(upperFirst);
        ASSERT_TRUE(h.valid) << "fixture: one rim edge carried by both cones";

        Document doc;
        const int id = doc.addBody(h.shell, "Hourglass");
        PatchOp op;
        op.setBody(id);
        op.setEdges({h.rim});
        op.setContinuity(PatchOp::Continuity::Tangent);
        ASSERT_TRUE(op.execute(doc)) << "the void is still filled";
        EXPECT_EQ(op.unresolvedEdgeCount(), 1);
        EXPECT_EQ(op.ambiguousEdgeCount(), 0);
        EXPECT_EQ(op.unsupportedEdgeCount(), 0) << "it has faces; it just isn't guessed";
        EXPECT_FALSE(op.continuityAchieved());
        EXPECT_FALSE(op.continuityMeasured()) << "no edge carried a tangency constraint";
        EXPECT_NEAR(surfaceArea(op.patchFace()), flat, flat * 0.02) << "held in position: flat";

        // One pick settles it.
        Document doc2;
        const HourglassRim h2 = hourglassRim(upperFirst);
        const int id2 = doc2.addBody(h2.shell, "Hourglass");
        PatchOp picked;
        picked.setBody(id2);
        picked.setEdges({h2.rim});
        picked.setContinuity(PatchOp::Continuity::Tangent);
        picked.setSupportFaces({h2.upper});
        ASSERT_TRUE(picked.execute(doc2));
        EXPECT_EQ(picked.unresolvedEdgeCount(), 0);
        EXPECT_TRUE(picked.continuityAchieved());
        EXPECT_GT(surfaceArea(picked.patchFace()), flat * 1.5) << "tangent to a cone, it domes";
    }
}

// ── Reporting: only claim continuity that was actually delivered ────────────

TEST(Patch, CurvatureMissedAgainstATightToleranceIsReported) {
    // The open cone's curvature fit lands g2 ~1.8e-3 against the default 0.1.
    // With the tolerance tightened below that, the fit is still tangent but
    // not curvature-continuous, and must say so rather than checking G1 only.
    Document doc;
    const TopoDS_Shape open = shellWithFaceRemoved(
        BRepPrimAPI_MakeCone(5.0, 3.0, 10.0).Shape(), true);
    const int id = doc.addBody(open, "OpenCone");
    PatchOp op;
    op.setBody(id);
    op.setEdges(freeEdges(open));
    op.setContinuity(PatchOp::Continuity::Curvature);
    PatchOp::Solver s;
    s.tolCurv = 1e-6;
    op.setSolver(s);
    ASSERT_TRUE(op.execute(doc));

    // Premise: a real curvature fit, tangent, that misses only on G2.
    ASSERT_FALSE(op.fellBackToPosition());
    ASSERT_TRUE(op.continuityMeasured());
    ASSERT_LT(op.g1Error(), s.tolAng);
    ASSERT_GT(op.g2Error(), s.tolCurv);
    ASSERT_EQ(op.unsupportedEdgeCount(), 0);
    ASSERT_EQ(op.unresolvedEdgeCount(), 0);

    EXPECT_FALSE(op.supportedContinuityMet());
    EXPECT_FALSE(op.continuityAchieved());
}

TEST(Patch, APositionOnlyFallbackIsNotReportedAsTangent) {
    // A box missing its top and its front: the six free edges form a
    // non-planar loop. Tangency is asked for, both tangent attempts fail and
    // the ladder's last rung fits position only. That fit has no G1 error to
    // report, which used to read as tangency achieved.
    const TopoDS_Shape box = BRepPrimAPI_MakeBox(10.0, 10.0, 10.0).Shape();
    TopoDS_Face top, front;
    double zTop = -1e30, yFront = 1e30;
    for (TopExp_Explorer ex(box, TopAbs_FACE); ex.More(); ex.Next()) {
        GProp_GProps g;
        BRepGProp::SurfaceProperties(ex.Current(), g);
        if (g.CentreOfMass().Z() > zTop) { zTop = g.CentreOfMass().Z(); top = TopoDS::Face(ex.Current()); }
        if (g.CentreOfMass().Y() < yFront) { yFront = g.CentreOfMass().Y(); front = TopoDS::Face(ex.Current()); }
    }
    BRepBuilderAPI_Sewing sew(1e-6);
    for (TopExp_Explorer ex(box, TopAbs_FACE); ex.More(); ex.Next())
        if (!ex.Current().IsSame(top) && !ex.Current().IsSame(front)) sew.Add(ex.Current());
    sew.Perform();
    const TopoDS_Shape open = sew.SewedShape();
    ASSERT_EQ(freeEdges(open).size(), 6u);

    Document doc;
    const int id = doc.addBody(open, "OpenCorner");
    PatchOp op;
    op.setBody(id);
    op.setEdges(freeEdges(open));
    op.setContinuity(PatchOp::Continuity::Tangent);
    ASSERT_TRUE(op.execute(doc)) << "the void is still filled";
    EXPECT_TRUE(op.fellBackToPosition());
    EXPECT_FALSE(op.continuityMeasured());
    EXPECT_FALSE(op.supportedContinuityMet());
    EXPECT_FALSE(op.continuityAchieved());
}
