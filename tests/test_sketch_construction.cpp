// Construction geometry: toggled elements stay in the sketch (and the solver)
// as references but never form a profile, a region or a divider, never split
// real geometry, and keep their flag through copy, undo and save.

#include "modeling/Sketch.h"
#include "modeling/SketchEditOp.h"
#include "modeling/SketchEditSignature.h"
#include "modeling/SketchTool.h"
#include "io/ProjectIO.h"
#include "core/Document.h"
#include "viewport/SketchDash.h"

#include <gtest/gtest.h>
#include <gp_Ax3.hxx>
#include <gp_Pln.hxx>
#include <TopExp_Explorer.hxx>
#include <cmath>
#include <memory>
#include <sstream>

using namespace materializr;

namespace {

void xyPlane(Sketch& sk) {
    sk.setPlane(gp_Pln(gp_Ax3(gp_Pnt(0, 0, 0), gp_Dir(0, 0, 1), gp_Dir(1, 0, 0))));
}

// Axis-aligned 10 x 10 square from (0,0); returns its four line ids.
std::vector<int> square(Sketch& sk) {
    int a = sk.addPoint({0, 0}), b = sk.addPoint({10, 0});
    int c = sk.addPoint({10, 10}), d = sk.addPoint({0, 10});
    return {sk.addLine(a, b), sk.addLine(b, c), sk.addLine(c, d), sk.addLine(d, a)};
}

int edgeCount(const TopoDS_Wire& w) {
    int n = 0;
    for (TopExp_Explorer e(w, TopAbs_EDGE); e.More(); e.Next()) ++n;
    return n;
}

const SketchPolygon* polygon(const Sketch& sk, int id) {
    for (const auto& p : sk.getPolygons()) if (p.id == id) return &p;
    return nullptr;
}

} // namespace

TEST(SketchConstruction, ToggleFlipsEachElementAndTwiceRestores) {
    Sketch sk;
    int p0 = sk.addPoint({0, 0}), p1 = sk.addPoint({5, 0}), p2 = sk.addPoint({5, 5});
    int l1 = sk.addLine(p0, p1);
    int l2 = sk.addLine(p1, p2);
    int c1 = sk.addCircle(p0, 3.0);
    ASSERT_TRUE(sk.setConstruction(l2, true));
    EXPECT_FALSE(sk.setConstruction(l2, true)) << "already construction: no change";
    EXPECT_FALSE(sk.setConstruction(9999, true)) << "unknown id";

    EXPECT_EQ(3, sk.toggleConstruction({l1, l2, 9999}, {c1}, {}, {}));
    EXPECT_TRUE(sk.isConstructionElement(l1));
    EXPECT_FALSE(sk.isConstructionElement(l2)) << "a mixed selection flips per element";
    EXPECT_TRUE(sk.isConstructionElement(c1));

    EXPECT_EQ(3, sk.toggleConstruction({l1, l2}, {c1}, {}, {}));
    EXPECT_FALSE(sk.isConstructionElement(l1));
    EXPECT_TRUE(sk.isConstructionElement(l2)) << "the second toggle restores the mix";
    EXPECT_FALSE(sk.isConstructionElement(c1));
}

TEST(SketchConstruction, APolygonIsConstructionExactlyWhenAllItsLinesAre) {
    Sketch sk;
    int pg = sk.addPolygon(sk.addPoint({0, 0}), 5.0, 6);
    ASSERT_NE(nullptr, polygon(sk, pg));
    const std::vector<int> lines = polygon(sk, pg)->lineIds;
    ASSERT_EQ(6u, lines.size());

    sk.toggleConstruction(std::set<int>(lines.begin(), lines.end()), {}, {}, {});
    EXPECT_TRUE(polygon(sk, pg)->isConstruction);
    sk.toggleConstruction({lines[0]}, {}, {}, {});
    EXPECT_FALSE(polygon(sk, pg)->isConstruction) << "one real side: not construction";
}

TEST(SketchConstruction, AConstructionDiagonalDoesNotDivideTheSquare) {
    Sketch sk;
    xyPlane(sk);
    square(sk);
    const auto& pts = sk.getPoints();
    int diag = sk.addLine(pts[0].id, pts[2].id);
    ASSERT_EQ(2u, sk.buildRegions().size()) << "setup: a real diagonal splits it";
    sk.setConstruction(diag, true);
    EXPECT_EQ(1u, sk.buildRegions().size());
}

TEST(SketchConstruction, AnAllConstructionSquareFormsNothing) {
    Sketch sk;
    xyPlane(sk);
    for (int id : square(sk)) sk.setConstruction(id, true);
    EXPECT_TRUE(sk.buildWires().empty());
    EXPECT_TRUE(sk.buildRegions().empty());
}

TEST(SketchConstruction, AConstructionCircleFormsNoRegionAndCutsNoSquare) {
    Sketch alone;
    xyPlane(alone);
    alone.setConstruction(alone.addCircle(alone.addPoint({0, 0}), 4.0), true);
    EXPECT_TRUE(alone.buildRegions().empty());

    Sketch sk;
    xyPlane(sk);
    square(sk);
    int c = sk.addCircle(sk.addPoint({10, 5}), 3.0); // straddles the right side
    ASSERT_GT(sk.buildRegions().size(), 1u) << "setup: a real circle cuts the square";
    sk.setConstruction(c, true);
    EXPECT_EQ(1u, sk.buildRegions().size());
}

TEST(SketchConstruction, AConstructionArcDoesNotCloseAProfile) {
    Sketch sk;
    xyPlane(sk);
    int ctr = sk.addPoint({0, 0}), a = sk.addPoint({10, 0}), b = sk.addPoint({-10, 0});
    sk.addLine(b, a);
    int arc = sk.addArc(ctr, a, b, 10.0); // CCW over the top: a D shape
    ASSERT_EQ(1u, sk.buildRegions().size()) << "setup: the D closes";
    sk.setConstruction(arc, true);
    EXPECT_TRUE(sk.buildRegions().empty()) << "same object: the region cache must see the flag";
}

TEST(SketchConstruction, AConstructionArcDoesNotDivideTheSquare) {
    Sketch sk;
    xyPlane(sk);
    square(sk);
    // Quarter arc from the bottom side to the left side, inside the square.
    int arc = sk.addArc(sk.getPoints()[0].id, sk.addPoint({5, 0}), sk.addPoint({0, 5}), 5.0);
    ASSERT_EQ(2u, sk.buildRegions().size()) << "setup: a real arc cuts off a quarter disc";
    sk.setConstruction(arc, true);
    EXPECT_EQ(1u, sk.buildRegions().size());
}

TEST(SketchConstruction, AClosedConstructionSplineFormsNoRegion) {
    Sketch sk;
    xyPlane(sk);
    int p0 = sk.addPoint({0, 0}), p1 = sk.addPoint({10, 0});
    int p2 = sk.addPoint({10, 10}), p3 = sk.addPoint({0, 10});
    int sp = sk.addSpline({p0, p1, p2, p3, p0});
    ASSERT_EQ(1u, sk.buildRegions().size()) << "setup: a closed spline is a region";
    sk.setConstruction(sp, true);
    EXPECT_TRUE(sk.buildRegions().empty()) << "same object: the region cache must see the flag";
}

TEST(SketchConstruction, AConstructionLineCrossingTheSquareAddsNoNodes) {
    Sketch sk;
    xyPlane(sk);
    square(sk);
    int l = sk.addLine(sk.addPoint({-5, 5}), sk.addPoint({15, 5}));
    sk.setConstruction(l, true);
    auto wires = sk.buildWires();
    ASSERT_EQ(1u, wires.size());
    EXPECT_EQ(4, edgeCount(wires[0])) << "its crossings must not split the sides";
}

TEST(SketchConstruction, AConstructionLineEndingOnASideDoesNotSplitIt) {
    Sketch sk;
    xyPlane(sk);
    square(sk);
    int l = sk.addLine(sk.addPoint({5, 5}), sk.addPoint({5, 0})); // ends on the bottom
    sk.setConstruction(l, true);
    auto wires = sk.buildWires();
    ASSERT_EQ(1u, wires.size());
    EXPECT_EQ(4, edgeCount(wires[0]));
}

TEST(SketchConstruction, AConstructionChordDoesNotSplitItsCircle) {
    Sketch sk;
    xyPlane(sk);
    sk.addCircle(sk.addPoint({0, 0}), 5.0);
    int l = sk.addLine(sk.addPoint({-5, 0}), sk.addPoint({5, 0})); // ends on the rim
    sk.setConstruction(l, true);
    auto wires = sk.buildWires();
    ASSERT_EQ(1u, wires.size());
    EXPECT_EQ(1, edgeCount(wires[0])) << "the circle must stay one full edge";
}

TEST(SketchConstruction, AConstructionLineEndingOnASplineDoesNotSplitIt) {
    auto splineEdges = [](bool construction) {
        Sketch sk;
        xyPlane(sk);
        int p0 = sk.addPoint({0, 0}), p1 = sk.addPoint({10, 0});
        int p2 = sk.addPoint({10, 10}), p3 = sk.addPoint({0, 10});
        sk.addSpline({p0, p1, p2, p3, p0});
        std::vector<glm::vec2> samp = sk.sampleSpline2D(sk.getSplines().back(), 24);
        glm::vec2 on = 0.5f * (samp[5] + samp[6]); // between control points
        int l = sk.addLine(sk.addPoint({5, 5}), sk.addPoint(on));
        sk.setConstruction(l, construction);
        auto wires = sk.buildWires();
        return wires.size() == 1 ? edgeCount(wires[0]) : -1;
    };
    ASSERT_GT(splineEdges(false), 1) << "setup: a real line's endpoint splits the spline";
    EXPECT_EQ(1, splineEdges(true));
}

TEST(SketchConstruction, AConstructionPolygonsCentreDoesNotSplitASide) {
    Sketch sk;
    xyPlane(sk);
    square(sk);
    // Centre on the bottom side; rotated so no vertex lands on y = 0.
    int pg = sk.addPolygon(sk.addPoint({5, 0}), 2.0, 6, M_PI / 6.0);
    const std::vector<int> lines = polygon(sk, pg)->lineIds;
    for (int v : polygon(sk, pg)->vertexPointIds)
        ASSERT_GT(std::abs(sk.getPoint(v)->pos.y), 0.5f) << "setup: vertex off the side";
    sk.toggleConstruction(std::set<int>(lines.begin(), lines.end()), {}, {}, {});
    auto wires = sk.buildWires();
    ASSERT_EQ(1u, wires.size());
    EXPECT_EQ(4, edgeCount(wires[0]));
}

TEST(SketchConstruction, TheEditSignatureSeesEveryFlag) {
    Sketch sk;
    int p0 = sk.addPoint({0, 0}), p1 = sk.addPoint({5, 0}), p2 = sk.addPoint({5, 5});
    std::vector<int> ids = {sk.addLine(p0, p1), sk.addCircle(p0, 2.0),
                            sk.addArc(p0, p1, p2, 5.0), sk.addSpline({p0, p1, p2})};
    const Sketch copy = sk;
    EXPECT_EQ(sketchEditSignature(copy), sketchEditSignature(sk));
    for (int id : ids) {
        const std::size_t before = sketchEditSignature(sk);
        sk.setConstruction(id, true);
        EXPECT_NE(before, sketchEditSignature(sk)) << "element " << id;
        sk.setConstruction(id, false);
    }
}

TEST(SketchConstruction, MirrorKeepsEachFlag) {
    Sketch sk;
    SketchTool t;
    t.setSketch(&sk);
    t.setPixelScale(0.02f);
    // Enough elements that the mirror's add* calls reallocate every vector.
    for (int i = 0; i < 20; ++i)
        sk.addLine(sk.addPoint({2.0f + i, 1.0f}), sk.addPoint({2.0f + i, 3.0f}));
    int p0 = sk.addPoint({5, 5}), p1 = sk.addPoint({8, 5}), p2 = sk.addPoint({5, 8});
    sk.setConstruction(sk.addLine(p0, p1), true);
    sk.setConstruction(sk.addCircle(p0, 1.0), true);
    sk.setConstruction(sk.addArc(p0, p1, p2, 3.0), true);
    sk.setConstruction(sk.addSpline({p0, p1, p2}), true);
    auto count = [&](const auto& v) {
        int n = 0;
        for (const auto& e : v) n += e.isConstruction ? 1 : 0;
        return n;
    };
    t.selectAll();
    ASSERT_TRUE(t.beginMirror());
    t.setMirrorAnchor({0, 0});
    t.setMirrorAngle(static_cast<float>(M_PI) * 0.5f); // mirror across x = 0
    std::set<int> outP, outL;
    t.commitMirror(outP, outL);
    ASSERT_EQ(42u, sk.getLines().size()) << "setup: every line mirrored";
    EXPECT_EQ(2, count(sk.getLines()));
    EXPECT_EQ(2, count(sk.getCircles()));
    EXPECT_EQ(2, count(sk.getArcs()));
    EXPECT_EQ(2, count(sk.getSplines()));
}

TEST(SketchConstruction, FlagsSurviveASaveRoundTrip) {
    Sketch sk;
    int p0 = sk.addPoint({0, 0}), p1 = sk.addPoint({5, 0}), p2 = sk.addPoint({5, 5});
    std::vector<int> on = {sk.addLine(p0, p1), sk.addCircle(p0, 2.0),
                           sk.addArc(p0, p1, p2, 5.0), sk.addSpline({p0, p1, p2})};
    int off = sk.addLine(p1, p2);
    for (int id : on) sk.setConstruction(id, true);
    std::stringstream ss;
    ProjectIO::writeSketchBody(ss, sk);
    ss << "SKETCH_END\n";
    Sketch back;
    ProjectIO::parseSketchBody(ss, back);
    for (int id : on) EXPECT_TRUE(back.isConstructionElement(id)) << "element " << id;
    EXPECT_FALSE(back.isConstructionElement(off));
}

TEST(SketchConstruction, UndoNamesAndRevertsTheToggle) {
    Document doc;
    auto live = std::make_shared<Sketch>();
    int p0 = live->addPoint({0, 0}), p1 = live->addPoint({5, 0});
    int l = live->addLine(p0, p1);
    int c = live->addCircle(p0, 2.0);
    auto before = std::make_shared<Sketch>(*live);

    live->toggleConstruction({l}, {c}, {}, {});
    SketchEditOp onOp(live, before, std::make_shared<Sketch>(*live));
    EXPECT_EQ("Construction on", onOp.description());

    auto on = std::make_shared<Sketch>(*live);
    live->toggleConstruction({l}, {}, {}, {});
    EXPECT_EQ("Construction off", SketchEditOp(live, on, std::make_shared<Sketch>(*live)).description());

    live->setConstruction(l, false);
    live->setConstruction(c, true);
    auto mixedBefore = std::make_shared<Sketch>(*live);
    live->toggleConstruction({l}, {c}, {}, {});
    EXPECT_EQ("Toggle construction",
              SketchEditOp(live, mixedBefore, std::make_shared<Sketch>(*live)).description());

    live->setConstruction(l, true);
    live->setConstruction(c, true);
    ASSERT_TRUE(onOp.undo(doc));
    EXPECT_FALSE(live->isConstructionElement(l));
    EXPECT_FALSE(live->isConstructionElement(c));
}

TEST(SketchDash, DashesAndGapsAlternateAlongALine) {
    std::vector<glm::vec2> segs;
    appendDashed({{0, 0}, {10, 0}}, 1.0f, segs);
    ASSERT_EQ(10u, segs.size()) << "five dashes, two endpoints each";
    float total = 0.0f;
    for (size_t i = 0; i + 1 < segs.size(); i += 2) total += glm::length(segs[i + 1] - segs[i]);
    EXPECT_NEAR(5.0f, total, 1e-4f);
    EXPECT_NEAR(2.0f, segs[2].x, 1e-4f) << "the second dash starts after one gap";
}

TEST(SketchDash, ThePhaseCarriesAcrossACorner) {
    std::vector<glm::vec2> segs;
    appendDashed({{0, 0}, {1.5f, 0}, {1.5f, 1.5f}}, 1.0f, segs);
    // Dash [0,1] on the first leg; the gap takes 0.5 there and 0.5 on the
    // second leg, so the next dash starts 0.5 up the second leg.
    ASSERT_EQ(4u, segs.size());
    EXPECT_NEAR(1.5f, segs[2].x, 1e-4f);
    EXPECT_NEAR(0.5f, segs[2].y, 1e-4f);
}

TEST(SketchDash, DegenerateInputDrawsNothing) {
    std::vector<glm::vec2> segs;
    appendDashed({{3, 3}, {3, 3}}, 1.0f, segs);
    appendDashed({{3, 3}}, 1.0f, segs);
    EXPECT_TRUE(segs.empty());
}

TEST(SketchDash, AShortElementStaysDashedBesideAHugeSketch) {
    const float global = 1000.0f / 120.0f; // an outlier stretches the bounds
    const float len = 2.0f;
    std::vector<glm::vec2> segs;
    appendDashed({{0, 0}, {len, 0}}, dashFor(global, len), segs);
    EXPECT_GE(segs.size() / 2, 2u) << "a 2 mm line must not render as one solid dash";
}
