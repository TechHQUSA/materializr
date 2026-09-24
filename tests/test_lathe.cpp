// Lathe (sketch revolve): the shared kernel call the popup preview and
// RevolveOp::execute both use, the popup's axis resolver (world / construction
// axis / sketch line, flip), the default centre line, and reload/undo.

#include "core/Document.h"
#include "core/History.h"
#include "modeling/OperationFactory.h"
#include "modeling/RevolveOp.h"
#include "modeling/Sketch.h"

#include <gtest/gtest.h>
#include <BRepBndLib.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakePolygon.hxx>
#include <BRepGProp.hxx>
#include <Bnd_Box.hxx>
#include <ElSLib.hxx>
#include <GProp_GProps.hxx>
#include <TopExp_Explorer.hxx>
#include <gp_Ax3.hxx>
#include <gp_Pln.hxx>
#include <cmath>
#include <memory>

using materializr::Sketch;

namespace {

constexpr double kPi = 3.14159265358979323846;

// Planar rectangle through four corners (in order).
TopoDS_Shape quad(gp_Pnt a, gp_Pnt b, gp_Pnt c, gp_Pnt d) {
    BRepBuilderAPI_MakePolygon poly(a, b, c, d, Standard_True);
    return BRepBuilderAPI_MakeFace(poly.Wire()).Face();
}

// 10 x 5 rectangle in the XZ plane, x in [20,30], z in [0,5] (contains +Z).
TopoDS_Shape xzProfile() {
    return quad({20, 0, 0}, {30, 0, 0}, {30, 0, 5}, {20, 0, 5});
}

double volume(const TopoDS_Shape& s) {
    GProp_GProps g;
    BRepGProp::VolumeProperties(s, g);
    return g.Mass();
}

int faceCount(const TopoDS_Shape& s) {
    int n = 0;
    for (TopExp_Explorer e(s, TopAbs_FACE); e.More(); e.Next()) ++n;
    return n;
}

Bnd_Box box(const TopoDS_Shape& s) {
    Bnd_Box b;
    BRepBndLib::Add(s, b);
    return b;
}

// Sketch on the world XZ plane: sketch u = world X, v = world Z.
std::shared_ptr<Sketch> xzSketch() {
    auto sk = std::make_shared<Sketch>();
    sk->setPlane(gp_Pln(gp_Ax3(gp_Pnt(0, 0, 0), gp_Dir(0, -1, 0), gp_Dir(1, 0, 0))));
    return sk;
}

void rect(Sketch& sk, float u0, float v0, float u1, float v1) {
    int a = sk.addPoint({u0, v0}), b = sk.addPoint({u1, v0});
    int c = sk.addPoint({u1, v1}), d = sk.addPoint({u0, v1});
    sk.addLine(a, b); sk.addLine(b, c); sk.addLine(c, d); sk.addLine(d, a);
}

// Upstream has no construction setter yet (the toggle ships separately), so
// the tests flip the persisted flag directly - the resolver only reads it.
void markConstruction(Sketch& sk, int lineId) {
    for (auto& l : const_cast<std::vector<materializr::SketchLine>&>(sk.getLines()))
        if (l.id == lineId) l.isConstruction = true;
}

// A 10 x 5 profile at u in [2,12] plus a separate construction centre line
// at u = 0 running +v (world +Z). Returns the centre line's id.
int profileWithCentreLine(Sketch& sk) {
    rect(sk, 2, 0, 12, 5);
    int line = sk.addLine(sk.addPoint({0, 0}), sk.addPoint({0, 5}));
    markConstruction(sk, line);
    return line;
}

} // namespace

TEST(Lathe, AFullTurnHasThePappusVolume) {
    const gp_Ax1 z(gp_Pnt(0, 0, 0), gp_Dir(0, 0, 1));
    const TopoDS_Shape full = RevolveOp::revolveProfile(xzProfile(), z, 360.0);
    ASSERT_FALSE(full.IsNull());
    EXPECT_NEAR(2 * kPi * 25 * 50, volume(full), 1e-3 * 2 * kPi * 25 * 50);
    const TopoDS_Shape quarter = RevolveOp::revolveProfile(xzProfile(), z, 90.0);
    EXPECT_NEAR(volume(full) / 4, volume(quarter), 1e-3 * volume(full));
}

TEST(Lathe, TheFullTurnThresholdSitsAtOneMillionthOfADegree) {
    const gp_Ax1 z(gp_Pnt(0, 0, 0), gp_Dir(0, 0, 1));
    EXPECT_EQ(4, faceCount(RevolveOp::revolveProfile(xzProfile(), z, 360.0 - 5e-7)))
        << "within 1e-6 of 360: the closed revolve, no end caps";
    EXPECT_EQ(6, faceCount(RevolveOp::revolveProfile(xzProfile(), z, 360.0 - 5e-6)))
        << "beyond it: a partial sweep with two caps";
}

TEST(Lathe, TheOpBuildsExactlyWhatThePreviewShows) {
    const gp_Ax1 z(gp_Pnt(0, 0, 0), gp_Dir(0, 0, 1));
    Document doc;
    RevolveOp op;
    op.setProfile(xzProfile());
    op.setAxis(z);
    op.setAngle(135.0);
    ASSERT_TRUE(op.execute(doc));
    ASSERT_EQ(1u, doc.getAllBodyIds().size());
    EXPECT_NEAR(volume(RevolveOp::revolveProfile(xzProfile(), z, 135.0)),
                volume(doc.getBody(doc.getAllBodyIds().front())), 1e-6);
}

TEST(Lathe, WorldAxesMapUserYAndZToWorldZAndY) {
    Document doc;
    const gp_Dir expect[3] = {gp_Dir(1, 0, 0), gp_Dir(0, 0, 1), gp_Dir(0, 1, 0)};
    for (int i = 0; i < 3; ++i) {
        LatheAxisChoice c;
        c.worldIdx = i;
        gp_Ax1 ax;
        ASSERT_TRUE(resolveLatheAxis(doc, nullptr, c, ax));
        EXPECT_TRUE(ax.Direction().IsEqual(expect[i], 1e-12)) << "world index " << i;
        c.flip = true;
        ASSERT_TRUE(resolveLatheAxis(doc, nullptr, c, ax));
        EXPECT_TRUE(ax.Direction().IsEqual(expect[i].Reversed(), 1e-12)) << "flipped " << i;
    }
}

TEST(Lathe, ADeletedConstructionAxisRefusesInsteadOfSpinningAboutZ) {
    Document doc;
    const int id = doc.addAxis(gp_Pnt(1, 2, 3), gp_Dir(1, 1, 0), "A");
    LatheAxisChoice c;
    c.source = LatheAxisSource::Construction;
    c.axisId = id;
    gp_Ax1 ax;
    ASSERT_TRUE(resolveLatheAxis(doc, nullptr, c, ax));
    EXPECT_TRUE(ax.Location().IsEqual(gp_Pnt(1, 2, 3), 1e-12));
    EXPECT_TRUE(ax.Direction().IsEqual(gp_Dir(1, 1, 0), 1e-12));
    doc.removeAxis(id);
    EXPECT_FALSE(resolveLatheAxis(doc, nullptr, c, ax));
}

TEST(Lathe, ASketchLineMapsThroughATiltedPlane) {
    Document doc;
    Sketch sk;
    const gp_Pln pln(gp_Ax3(gp_Pnt(5, 5, 5), gp_Dir(0, 1, 1), gp_Dir(1, 0, 0)));
    sk.setPlane(pln);
    const int line = sk.addLine(sk.addPoint({1, 2}), sk.addPoint({4, -3}));
    const int dot = sk.addPoint({7, 7});
    const int zero = sk.addLine(dot, sk.addPoint({7, 7}));
    LatheAxisChoice c;
    c.source = LatheAxisSource::SketchLine;
    c.sketchLineId = line;
    c.axisId = doc.addAxis(gp_Pnt(0, 0, 0), gp_Dir(0, 0, 1)); // must not win
    gp_Ax1 ax;
    ASSERT_TRUE(resolveLatheAxis(doc, &sk, c, ax));
    const gp_Pnt a = ElSLib::Value(1, 2, pln), b = ElSLib::Value(4, -3, pln);
    EXPECT_LT(ax.Location().Distance(a), 1e-9) << "origin at the start point";
    EXPECT_TRUE(ax.Direction().IsParallel(gp_Dir(gp_Vec(a, b)), 1e-9));
    EXPECT_GT(ax.Direction().Dot(gp_Dir(gp_Vec(a, b))), 0.0) << "start to end";

    c.sketchLineId = zero;
    EXPECT_FALSE(resolveLatheAxis(doc, &sk, c, ax)) << "zero-length line";
    c.sketchLineId = 9999;
    EXPECT_FALSE(resolveLatheAxis(doc, &sk, c, ax)) << "unknown line";
    EXPECT_FALSE(resolveLatheAxis(doc, nullptr, c, ax)) << "no sketch";
}

TEST(Lathe, FlipSendsAQuarterSweepToTheOtherSide) {
    Document doc;
    // Profile in the XY plane on +X; world index 2 is world +Y.
    const TopoDS_Shape prof = quad({20, 0, 0}, {30, 0, 0}, {30, 5, 0}, {20, 5, 0});
    LatheAxisChoice c; // World, index 2
    gp_Ax1 ax;
    ASSERT_TRUE(resolveLatheAxis(doc, nullptr, c, ax));
    const TopoDS_Shape a = RevolveOp::revolveProfile(prof, ax, 90.0);
    c.flip = true;
    ASSERT_TRUE(resolveLatheAxis(doc, nullptr, c, ax));
    const TopoDS_Shape b = RevolveOp::revolveProfile(prof, ax, 90.0);
    double x0, y0, z0, x1, y1, z1;
    // Right-hand rotation about +Y carries +X toward -Z.
    box(a).Get(x0, y0, z0, x1, y1, z1);
    EXPECT_LE(z1, 1e-6) << "unflipped sweeps into -Z";
    box(b).Get(x0, y0, z0, x1, y1, z1);
    EXPECT_GE(z0, -1e-6) << "flipped sweeps into +Z";
    EXPECT_GT(volume(a), 0.0);
    EXPECT_GT(volume(b), 0.0) << "the flipped sweep is not inside-out";
}

TEST(Lathe, TheDefaultAxisIsTheFirstConstructionLine) {
    Sketch sk;
    rect(sk, 0, 0, 10, 10);
    EXPECT_EQ(-1, defaultLatheAxisLine(sk));
    int normal = sk.addLine(sk.addPoint({20, 0}), sk.addPoint({20, 5}));
    int centre = sk.addLine(sk.addPoint({30, 0}), sk.addPoint({30, 5}));
    int later = sk.addLine(sk.addPoint({40, 0}), sk.addPoint({40, 5}));
    markConstruction(sk, centre);
    markConstruction(sk, later);
    (void)normal;
    EXPECT_EQ(centre, defaultLatheAxisLine(sk));
}

TEST(Lathe, TheLargestRegionIsTheProfileInEitherOrder) {
    for (bool bigFirst : {true, false}) {
        auto sk = xzSketch();
        if (bigFirst) { rect(*sk, 0, 0, 10, 5); rect(*sk, 20, 0, 21, 1); }
        else          { rect(*sk, 20, 0, 21, 1); rect(*sk, 0, 0, 10, 5); }
        const TopoDS_Face f = RevolveOp::largestRevolveProfile(*sk);
        ASSERT_FALSE(f.IsNull());
        GProp_GProps g;
        BRepGProp::SurfaceProperties(f, g);
        EXPECT_NEAR(50.0, g.Mass(), 1e-6) << (bigFirst ? "big first" : "small first");
    }
}

TEST(Lathe, ACentreLineInTheSketchIsTheAxis) {
    Document doc;
    auto sk = xzSketch();
    const int line = profileWithCentreLine(*sk);
    doc.addSketch(sk, "S");
    LatheAxisChoice c;
    c.source = LatheAxisSource::SketchLine;
    c.sketchLineId = line;
    gp_Ax1 ax;
    ASSERT_TRUE(resolveLatheAxis(doc, sk.get(), c, ax));
    RevolveOp op;
    op.setProfile(RevolveOp::largestRevolveProfile(*sk));
    op.setAxis(ax);
    op.setAngle(360.0);
    ASSERT_TRUE(op.execute(doc));
    EXPECT_NEAR(2 * kPi * 7 * 50, volume(doc.getBody(doc.getAllBodyIds().front())),
                1e-3 * 2 * kPi * 7 * 50);
}

TEST(Lathe, AFlippedSketchLineLatheReplaysAfterReloadAndUndoes) {
    // Original document: a flipped 90 deg Lathe about the sketch centre line.
    Document doc;
    History history;
    auto sk = xzSketch();
    const int line = profileWithCentreLine(*sk);
    const int sid = doc.addSketch(sk, "S");
    LatheAxisChoice c;
    c.source = LatheAxisSource::SketchLine;
    c.sketchLineId = line;
    c.flip = true;
    gp_Ax1 ax;
    ASSERT_TRUE(resolveLatheAxis(doc, sk.get(), c, ax));
    auto op = std::make_unique<RevolveOp>();
    op->setProfile(RevolveOp::largestRevolveProfile(*sk));
    op->setSketchSource(sid);
    op->setAxis(ax);
    op->setAngle(90.0);
    const std::string blob = op->serializeParams();
    ASSERT_TRUE(history.pushOperation(std::move(op), doc));
    ASSERT_EQ(1u, doc.getAllBodyIds().size());
    const int body = doc.getAllBodyIds().front();
    const double vol = volume(doc.getBody(body));
    double x0, y0, z0, x1, y1, z1;
    box(doc.getBody(body)).Get(x0, y0, z0, x1, y1, z1);
    // About -Z, a positive quarter turn carries +X toward -Y.
    EXPECT_LE(y1, 1e-6);

    // Reload: a fresh document with the same sketch, the op rebuilt through
    // the factory and rehydrated the way ProjectIO does, then replayed.
    Document doc2;
    auto sk2 = xzSketch();
    profileWithCentreLine(*sk2);
    ASSERT_EQ(sid, doc2.addSketch(sk2, "S"));
    auto re = OperationFactory::create("revolve");
    ASSERT_NE(nullptr, re);
    ASSERT_TRUE(re->deserializeParams(blob));
    Operation::ReloadState st;
    st.created = {body};
    ASSERT_TRUE(re->rehydrateFromReload(st, doc2));
    ASSERT_TRUE(re->execute(doc2));
    ASSERT_EQ(1u, doc2.getAllBodyIds().size());
    EXPECT_EQ(body, doc2.getAllBodyIds().front()) << "the created body keeps its id";
    EXPECT_NEAR(vol, volume(doc2.getBody(body)), 1e-3 * vol);
    box(doc2.getBody(body)).Get(x0, y0, z0, x1, y1, z1);
    EXPECT_LE(y1, 1e-6) << "the flipped direction survives the round trip";

    // Undo / redo on the original.
    ASSERT_TRUE(history.undo(doc));
    EXPECT_TRUE(doc.getAllBodyIds().empty());
    ASSERT_TRUE(history.redo(doc));
    ASSERT_EQ(1u, doc.getAllBodyIds().size());
    EXPECT_NEAR(vol, volume(doc.getBody(doc.getAllBodyIds().front())), 1e-3 * vol);
}
