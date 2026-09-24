// DistancePointLine: perpendicular distance from a point (entityA) to the
// infinite line carried by a sketch line (entityB). Solver drives the point
// and the line's endpoints apart/together along the line normal.

#include "modeling/Sketch.h"
#include "modeling/SketchSolver.h"

#include <gtest/gtest.h>
#include <glm/glm.hpp>
#include <cmath>
#include "test_tmp_path.h"

using materializr::Constraint;
using materializr::ConstraintType;
using materializr::Sketch;
using materializr::SketchSolver;

namespace {

double pointLineDist(const Sketch& sk, int ptId, int lineId) {
    const auto* p = sk.getPoint(ptId);
    for (const auto& l : sk.getLines()) {
        if (l.id != lineId) continue;
        const auto* a = sk.getPoint(l.startPointId);
        const auto* b = sk.getPoint(l.endPointId);
        glm::vec2 d = b->pos - a->pos;
        glm::vec2 r = p->pos - a->pos;
        return std::abs(d.x * r.y - d.y * r.x) / glm::length(d);
    }
    return -1.0;
}

Constraint makeDPL(int ptId, int lineId, double value) {
    Constraint c{};
    c.id = 0;
    c.type = ConstraintType::DistancePointLine;
    c.entityA = ptId;
    c.entityB = lineId;
    c.value = value;
    return c;
}

} // namespace

TEST(DistancePointLine, ConvergesToTarget) {
    Sketch sk;
    int a = sk.addPoint({0.0f, 0.0f});
    int b = sk.addPoint({10.0f, 0.0f});
    int ln = sk.addLine(a, b);
    int p = sk.addPoint({5.0f, 3.0f});
    sk.addConstraint(makeDPL(p, ln, 7.0));

    SketchSolver solver;
    EXPECT_TRUE(solver.solve(sk, 500, 1e-4));
    EXPECT_NEAR(pointLineDist(sk, p, ln), 7.0, 1e-3);
}

TEST(EqualConstraint, EqualisesCircleRadii) {
    // Equal on two circle ids drives both radii to their average.
    Sketch sk;
    int ca = sk.addPoint({0.0f, 0.0f});
    int ciA = sk.addCircle(ca, 4.0);
    int cb = sk.addPoint({20.0f, 0.0f});
    int ciB = sk.addCircle(cb, 10.0);
    Constraint c{};
    c.type = ConstraintType::Equal;
    c.entityA = ciA;
    c.entityB = ciB;
    sk.addConstraint(c);

    SketchSolver solver;
    EXPECT_TRUE(solver.solve(sk, 500, 1e-4));
    double rA = 0, rB = 0;
    for (const auto& ci : sk.getCircles()) {
        if (ci.id == ciA) rA = ci.radius;
        if (ci.id == ciB) rB = ci.radius;
    }
    EXPECT_NEAR(rA, 7.0, 1e-3); // (4 + 10) / 2
    EXPECT_NEAR(rB, 7.0, 1e-3);
}

TEST(EqualConstraint, StillEqualisesLineLengths) {
    // Regression: Equal on two line ids keeps meaning equal length.
    Sketch sk;
    int a = sk.addPoint({0.0f, 0.0f});
    int b = sk.addPoint({4.0f, 0.0f});
    int lnA = sk.addLine(a, b);
    int cc = sk.addPoint({0.0f, 5.0f});
    int dd = sk.addPoint({0.0f, 15.0f}); // length 10
    int lnB = sk.addLine(cc, dd);
    Constraint c{};
    c.type = ConstraintType::Equal;
    c.entityA = lnA;
    c.entityB = lnB;
    sk.addConstraint(c);

    SketchSolver solver;
    EXPECT_TRUE(solver.solve(sk, 500, 1e-4));
    double lenA = glm::length(sk.getPoint(a)->pos - sk.getPoint(b)->pos);
    double lenB = glm::length(sk.getPoint(cc)->pos - sk.getPoint(dd)->pos);
    EXPECT_NEAR(lenA, lenB, 1e-2);
    EXPECT_NEAR(lenA, 7.0, 1e-2); // (4 + 10) / 2
}

TEST(RectangleRigidity, AddRectangleCarriesHVConstraints) {
    Sketch sk;
    sk.addRectangle({0.0f, 0.0f}, {10.0f, 6.0f});
    int nH = 0, nV = 0;
    for (const auto& c : sk.getConstraints()) {
        if (c.type == ConstraintType::Horizontal) ++nH;
        if (c.type == ConstraintType::Vertical) ++nV;
    }
    EXPECT_EQ(nH, 2);
    EXPECT_EQ(nV, 2);
}

TEST(RectangleRigidity, StaysSquareWhenACornerIsPulled) {
    // A rectangle whose corner is dragged (as a distance dim would) must stay
    // rectangular - sides horizontal/vertical - not skew into a parallelogram.
    Sketch sk;
    sk.addRectangle({0.0f, 0.0f}, {10.0f, 6.0f});
    // Pull the top-right corner off-axis, then solve: H/V constraints re-square.
    const auto& pts = sk.getPoints();
    ASSERT_GE(pts.size(), 4u);
    // The 3rd point (corner2) - nudge it diagonally.
    int cornerId = pts[2].id;
    sk.movePoint(cornerId, pts[2].pos + glm::vec2(3.0f, 2.5f));
    SketchSolver solver;
    solver.solve(sk, 500, 1e-4);
    // Every line must be axis-aligned (dx≈0 or dy≈0).
    for (const auto& l : sk.getLines()) {
        glm::vec2 d = sk.getPoint(l.endPointId)->pos - sk.getPoint(l.startPointId)->pos;
        bool axis = std::abs(d.x) < 1e-2f || std::abs(d.y) < 1e-2f;
        EXPECT_TRUE(axis) << "line " << l.id << " not axis-aligned: "
                          << d.x << "," << d.y;
    }
}

TEST(CircleGap, SolverDrivesRimGapToTarget) {
    // Two circles, centres 20 apart, radii 5 and 3 → gap 12. Constrain the
    // rim gap to 2: centres should close to 10 apart, radii untouched.
    Sketch sk;
    int cA = sk.addPoint({0.0f, 0.0f});
    int ciA = sk.addCircle(cA, 5.0);
    int cB = sk.addPoint({20.0f, 0.0f});
    int ciB = sk.addCircle(cB, 3.0);
    Constraint c{};
    c.type = ConstraintType::CircleGap;
    c.entityA = ciA;
    c.entityB = ciB;
    c.value = 2.0;
    sk.addConstraint(c);

    SketchSolver solver;
    EXPECT_TRUE(solver.solve(sk, 500, 1e-4));
    double centreDist = glm::length(sk.getPoint(cA)->pos - sk.getPoint(cB)->pos);
    EXPECT_NEAR(centreDist, 10.0, 1e-2); // 2 + 5 + 3
    // Radii are left to their own constraints - unchanged here.
    double rA = 0, rB = 0;
    for (const auto& ci : sk.getCircles()) {
        if (ci.id == ciA) rA = ci.radius;
        if (ci.id == ciB) rB = ci.radius;
    }
    EXPECT_NEAR(rA, 5.0, 1e-9);
    EXPECT_NEAR(rB, 3.0, 1e-9);
}

TEST(ReferenceDimension, DoesNotDriveGeometry) {
    // A reference dimension measures without moving anything: the solver skips
    // it entirely. Same setup as SolverDrivesCircleRadius, isDriving cleared.
    Sketch sk;
    int ctr = sk.addPoint({0.0f, 0.0f});
    int ci  = sk.addCircle(ctr, 5.0);
    Constraint c{};
    c.type = ConstraintType::Radius;
    c.entityA = ci;
    c.value = 8.0;
    c.isDriving = false;
    sk.addConstraint(c);

    SketchSolver solver;
    EXPECT_TRUE(solver.solve(sk, 500, 1e-4));
    double r = 0.0;
    for (const auto& x : sk.getCircles()) if (x.id == ci) r = x.radius;
    EXPECT_NEAR(r, 5.0, 1e-9) << "reference dimension moved the geometry";
}

TEST(ReferenceDimension, RemeasuresItselfAfterSolve) {
    // The stored value follows the geometry, so the label always reports what
    // is actually there - value 999 is overwritten by the real radius.
    Sketch sk;
    int ctr = sk.addPoint({0.0f, 0.0f});
    int ci  = sk.addCircle(ctr, 5.0);
    Constraint c{};
    c.type = ConstraintType::Radius;
    c.entityA = ci;
    c.value = 999.0;
    c.isDriving = false;
    int id = sk.addConstraint(c);

    SketchSolver solver;
    solver.solve(sk, 500, 1e-4);
    double stored = 0.0;
    for (const auto& x : sk.getConstraints()) if (x.id == id) stored = x.value;
    EXPECT_NEAR(stored, 5.0, 1e-6) << "reference value did not re-measure";
}

TEST(ReferenceDimension, CostsNoDegreeOfFreedom) {
    // Annotating a sketch must not push it toward Fully/Over-constrained.
    Sketch sk;
    int a = sk.addPoint({0.0f, 0.0f});
    int b = sk.addPoint({10.0f, 0.0f});
    sk.addLine(a, b);

    SketchSolver solver;
    solver.solve(sk, 200, 1e-4);
    int dofBefore = solver.degreesOfFreedom();

    Constraint c{};
    c.type = ConstraintType::Distance;
    c.entityA = a;
    c.entityB = b;
    c.value = 10.0;
    c.isDriving = false;
    sk.addConstraint(c);
    solver.solve(sk, 200, 1e-4);
    EXPECT_EQ(solver.degreesOfFreedom(), dofBefore)
        << "reference dimension consumed a DOF";
}

TEST(ReferenceDimension, DrivingStillConsumesDegreeOfFreedom) {
    // Control for the test above - the same constraint, driving, does count.
    Sketch sk;
    int a = sk.addPoint({0.0f, 0.0f});
    int b = sk.addPoint({10.0f, 0.0f});
    sk.addLine(a, b);

    SketchSolver solver;
    solver.solve(sk, 200, 1e-4);
    int dofBefore = solver.degreesOfFreedom();

    Constraint c{};
    c.type = ConstraintType::Distance;
    c.entityA = a;
    c.entityB = b;
    c.value = 10.0;
    c.isDriving = true;
    sk.addConstraint(c);
    solver.solve(sk, 200, 1e-4);
    EXPECT_EQ(solver.degreesOfFreedom(), dofBefore - 1);
}

TEST(ReferenceDimension, DefaultsToDrivingForBackCompat) {
    // Every constraint ever written before isDriving existed - and every
    // geometric type - must keep driving. The struct default guarantees it.
    Constraint c{};
    EXPECT_TRUE(c.isDriving);
    EXPECT_FALSE(materializr::constraintSupportsReference(ConstraintType::Horizontal));
    EXPECT_TRUE(materializr::constraintSupportsReference(ConstraintType::Distance));
    EXPECT_TRUE(materializr::constraintSupportsReference(ConstraintType::Radius));
}

TEST(RadiusConstraint, SolverDrivesCircleRadius) {
    // Control for the arc case below: Radius on a CIRCLE does drive geometry.
    Sketch sk;
    int ctr = sk.addPoint({0.0f, 0.0f});
    int ci  = sk.addCircle(ctr, 5.0);
    Constraint c{};
    c.type = ConstraintType::Radius;
    c.entityA = ci;
    c.value = 8.0;
    sk.addConstraint(c);

    SketchSolver solver;
    EXPECT_TRUE(solver.solve(sk, 500, 1e-4));
    double r = 0.0;
    for (const auto& x : sk.getCircles()) if (x.id == ci) r = x.radius;
    EXPECT_NEAR(r, 8.0, 1e-2);
}

TEST(RadiusConstraint, SolverDrivesArcRadius) {
    // The Dimension tool creates ConstraintType::Radius for an ARC pick
    // (SketchTool::resolveDimension, the DimEntityKind::Arc branch), so the
    // solver must drive an arc's radius exactly as it drives a circle's.
    // computeError()'s Radius branch only scans getCircles(), so an arc id
    // yields error 0.0 → "already satisfied" → applyCorrection's arc branch is
    // never reached and the radius never moves, while solve() still returns
    // true and the label renders the TYPED value (Application_Viewport.cpp
    // renders c.value * 2.0, not the measured radius) - a dimension that
    // disagrees with its own geometry.
    Sketch sk;
    int ctr   = sk.addPoint({0.0f, 0.0f});
    int start = sk.addPoint({5.0f, 0.0f});
    int end   = sk.addPoint({0.0f, 5.0f});
    int ar    = sk.addArc(ctr, start, end, 5.0);
    Constraint c{};
    c.type = ConstraintType::Radius;
    c.entityA = ar;
    c.value = 8.0;
    sk.addConstraint(c);

    SketchSolver solver;
    bool converged = solver.solve(sk, 500, 1e-4);
    double r = 0.0;
    for (const auto& x : sk.getArcs()) if (x.id == ar) r = x.radius;
    // The bug: converged == true while r is still 5.0.
    EXPECT_NEAR(r, 8.0, 1e-2) << "arc radius not driven (solve returned "
                              << (converged ? "true" : "false")
                              << ") - label would read 16.00 mm on a 10.00 mm arc";
}

TEST(DistancePointLine, DegenerateLineDoesNotNaN) {
    Sketch sk;
    int a = sk.addPoint({2.0f, 2.0f});
    int b = sk.addPoint({2.0f, 2.0f}); // zero-length line
    int ln = sk.addLine(a, b);
    int p = sk.addPoint({5.0f, 3.0f});
    sk.addConstraint(makeDPL(p, ln, 4.0));

    SketchSolver solver;
    solver.solve(sk, 100, 1e-4); // must not crash or NaN, return value unspecified
    for (const auto& pt : sk.getPoints()) {
        EXPECT_TRUE(std::isfinite(pt.pos.x));
        EXPECT_TRUE(std::isfinite(pt.pos.y));
    }
}

TEST(DistancePointLine, MissingEntitiesAreInert) {
    Sketch sk;
    int p = sk.addPoint({1.0f, 1.0f});
    sk.addConstraint(makeDPL(p, 9999, 4.0)); // no such line
    SketchSolver solver;
    solver.solve(sk, 50, 1e-4);
    EXPECT_NEAR(sk.getPoint(p)->pos.x, 1.0f, 1e-6);
    EXPECT_NEAR(sk.getPoint(p)->pos.y, 1.0f, 1e-6);
}

TEST(DistancePointLine, DegeneratePointOnOwnLineStaysBounded) {
    // entityA == the line's own start point is a degenerate constraint that
    // resolveDimension now refuses to produce (see the DimensionResolve
    // rejection tests below), but a constraint can still reach the solver
    // another way - an older project file, or direct injection as here.
    // Before the applyCorrection identity guard, this residual-0 constraint
    // fed a non-zero ~value/2 correction into BOTH the point and the line's
    // endpoints every iteration, which cancelled out for the point (moved
    // back to where it started) but not for the far endpoint, which got
    // flung outward without bound. The guard should leave everything inert.
    Sketch sk;
    int a = sk.addPoint({0.0f, 0.0f});
    int b = sk.addPoint({10.0f, 0.0f});
    int ln = sk.addLine(a, b);
    glm::vec2 origA = sk.getPoint(a)->pos;
    glm::vec2 origB = sk.getPoint(b)->pos;
    const double value = 5.0;
    sk.addConstraint(makeDPL(a, ln, value));

    SketchSolver solver;
    solver.solve(sk, 200, 1e-4); // must not crash, NaN, or diverge

    for (const auto& pt : sk.getPoints()) {
        EXPECT_TRUE(std::isfinite(pt.pos.x));
        EXPECT_TRUE(std::isfinite(pt.pos.y));
    }
    double dispA = glm::length(sk.getPoint(a)->pos - origA);
    double dispB = glm::length(sk.getPoint(b)->pos - origB);
    EXPECT_LT(dispA, 10.0 * value);
    EXPECT_LT(dispB, 10.0 * value);
}

#include "core/Document.h"
#include "io/ProjectIO.h"

#include <cstdio>
#include <fstream>
#include <memory>
#include <sstream>

using materializr::ProjectIO;

namespace {

std::string tmpProjectPath(const char* name) {
    // temp_directory_path() honours TMPDIR on POSIX and TEMP/TMP on Windows.
    // The previous "/tmp" fallback was an unwritable path on Windows, so
    // ProjectIO::save failed and the ASSERT_TRUE(...success) below reported it
    // as a persistence bug (DimensionPersistence.KLineRoundTripsTypeAndLabelOffsets,
    // the first failure Windows CI ever caught).
    return mzrtest::tmpPath(name);
}

} // namespace

TEST(DimensionPersistence, KLineRoundTripsTypeAndLabelOffsets) {
    Document doc;
    auto sk = std::make_shared<Sketch>();
    int a = sk->addPoint({0.0f, 0.0f});
    int b = sk->addPoint({10.0f, 0.0f});
    int ln = sk->addLine(a, b);
    int p = sk->addPoint({5.0f, 3.0f});
    Constraint c{};
    c.type = ConstraintType::DistancePointLine;
    c.entityA = p;
    c.entityB = ln;
    c.value = 3.0;
    c.labelOffX = 1.5;
    c.labelOffY = -2.25;
    sk->addConstraint(c);
    doc.addSketch(sk, "dim-test");

    std::string path = tmpProjectPath("dim_roundtrip.mzr");
    ASSERT_TRUE(ProjectIO::save(path, doc).success);

    Document loaded;
    ASSERT_TRUE(ProjectIO::load(path, loaded).success);
    std::remove(path.c_str());

    // First (only) sketch in the loaded doc.
    auto ids = loaded.getAllSketchIds();
    ASSERT_EQ(ids.size(), 1u);
    auto lsk = loaded.getSketch(ids[0]);
    ASSERT_TRUE(lsk);
    ASSERT_EQ(lsk->getConstraints().size(), 1u);
    const Constraint& lc = lsk->getConstraints()[0];
    EXPECT_EQ(lc.type, ConstraintType::DistancePointLine);
    EXPECT_DOUBLE_EQ(lc.value, 3.0);
    EXPECT_DOUBLE_EQ(lc.labelOffX, 1.5);
    EXPECT_DOUBLE_EQ(lc.labelOffY, -2.25);
}

TEST(DimensionPersistence, LegacySixFieldKLineDefaultsOffsetsToZero) {
    // Legacy (pre-offset) K lines carry 6 fields; parseSketchBody must
    // default offsets to 0 and still load the constraint.
    std::string body =
        "PLANE 0 0 0 0 0 1 1 0 0 0 1 0\n"
        "POINT_COUNT 2\n"
        "P 1 0 0 0 0\n"
        "P 2 4 0 0 0\n"
        "LINE_COUNT 1\n"
        "L 3 1 2 0 0\n"
        "CIRCLE_COUNT 0\n"
        "ARC_COUNT 0\n"
        "SPLINE_COUNT 0\n"
        "POLYGON_COUNT 0\n"
        "CONSTRAINT_COUNT 1\n"
        "K 4 3 1 2 4 0\n"          // 6 fields, no offsets - ConstraintType 3 = Distance
        "SKETCH_END\n";
    std::istringstream is(body);
    Sketch sk;
    materializr::ProjectIO::parseSketchBody(is, sk, "SKETCH_END");
    ASSERT_EQ(sk.getConstraints().size(), 1u);
    EXPECT_EQ(sk.getConstraints()[0].type, ConstraintType::Distance);
    EXPECT_DOUBLE_EQ(sk.getConstraints()[0].value, 4.0);
    EXPECT_DOUBLE_EQ(sk.getConstraints()[0].labelOffX, 0.0);
    EXPECT_DOUBLE_EQ(sk.getConstraints()[0].labelOffY, 0.0);
}

TEST(DimensionPersistence, LegacyKLinesDefaultToDriving) {
    // Neither a 6-field (pre-offset) nor an 8-field (pre-isDriving) K line
    // carries the driving flag. Both must load as DRIVING, or every
    // constraint in every existing project would silently stop enforcing.
    std::string body =
        "PLANE 0 0 0 0 0 1 1 0 0 0 1 0\n"
        "POINT_COUNT 2\n"
        "P 1 0 0 0 0\n"
        "P 2 4 0 0 0\n"
        "LINE_COUNT 1\n"
        "L 3 1 2 0 0\n"
        "CIRCLE_COUNT 0\n"
        "ARC_COUNT 0\n"
        "SPLINE_COUNT 0\n"
        "POLYGON_COUNT 0\n"
        "CONSTRAINT_COUNT 2\n"
        "K 4 3 1 2 4 0\n"              // 6 fields (legacy)
        "K 5 3 1 2 4 0 1.5 2.5\n"      // 8 fields (pre-isDriving)
        "SKETCH_END\n";
    std::istringstream is(body);
    Sketch sk;
    materializr::ProjectIO::parseSketchBody(is, sk, "SKETCH_END");
    ASSERT_EQ(sk.getConstraints().size(), 2u);
    for (const auto& c : sk.getConstraints())
        EXPECT_TRUE(c.isDriving) << "legacy constraint id " << c.id
                                 << " loaded as non-driving";
}

TEST(DimensionPersistence, IsDrivingRoundTrips) {
    std::string body =
        "PLANE 0 0 0 0 0 1 1 0 0 0 1 0\n"
        "POINT_COUNT 2\n"
        "P 1 0 0 0 0\n"
        "P 2 4 0 0 0\n"
        "LINE_COUNT 1\n"
        "L 3 1 2 0 0\n"
        "CIRCLE_COUNT 0\n"
        "ARC_COUNT 0\n"
        "SPLINE_COUNT 0\n"
        "POLYGON_COUNT 0\n"
        "CONSTRAINT_COUNT 2\n"
        "K 4 3 1 2 4 0 0 0 0\n"        // 9 fields, reference
        "K 5 3 1 2 4 0 0 0 1\n"        // 9 fields, driving
        "SKETCH_END\n";
    std::istringstream is(body);
    Sketch sk;
    materializr::ProjectIO::parseSketchBody(is, sk, "SKETCH_END");
    ASSERT_EQ(sk.getConstraints().size(), 2u);
    EXPECT_FALSE(sk.getConstraints()[0].isDriving);
    EXPECT_TRUE(sk.getConstraints()[1].isDriving);

    // And back out through writeSketchBody, then in again.
    std::ostringstream os;
    materializr::ProjectIO::writeSketchBody(os, sk);
    std::istringstream back(os.str());
    Sketch sk2;
    materializr::ProjectIO::parseSketchBody(back, sk2, "SKETCH_END");
    ASSERT_EQ(sk2.getConstraints().size(), 2u);
    EXPECT_FALSE(sk2.getConstraints()[0].isDriving);
    EXPECT_TRUE(sk2.getConstraints()[1].isDriving);
}

TEST(DimensionPersistence, OutOfRangeConstraintTypeIsDropped) {
    // A garbage enum int must not be cast into ConstraintType - the solver's
    // switches have no default arm and the value would be UB.
    std::string body =
        "PLANE 0 0 0 0 0 1 1 0 0 0 1 0\n"
        "POINT_COUNT 2\n"
        "P 1 0 0 0 0\n"
        "P 2 4 0 0 0\n"
        "LINE_COUNT 1\n"
        "L 3 1 2 0 0\n"
        "CIRCLE_COUNT 0\n"
        "ARC_COUNT 0\n"
        "SPLINE_COUNT 0\n"
        "POLYGON_COUNT 0\n"
        "CONSTRAINT_COUNT 2\n"
        "K 4 999 1 2 4 0 0 0 1\n"      // out of range → dropped
        "K 5 3 1 2 4 0 0 0 1\n"        // valid Distance → kept
        "SKETCH_END\n";
    std::istringstream is(body);
    Sketch sk;
    materializr::ProjectIO::parseSketchBody(is, sk, "SKETCH_END");
    ASSERT_EQ(sk.getConstraints().size(), 1u);
    EXPECT_EQ(sk.getConstraints()[0].id, 5);
    EXPECT_EQ(sk.getConstraints()[0].type, ConstraintType::Distance);
}

TEST(DimensionPersistence, WriteSketchBodyPreservesLabelOffsets) {
    // writeSketchBody is used by SketchEditOp for undo/redo snapshots.
    // Verify that label offsets roundtrip through it.
    Sketch sk;
    int a = sk.addPoint({0.0f, 0.0f});
    int b = sk.addPoint({10.0f, 0.0f});
    int ln = sk.addLine(a, b);
    int p = sk.addPoint({5.0f, 3.0f});
    Constraint c{};
    c.type = ConstraintType::DistancePointLine;
    c.entityA = p;
    c.entityB = ln;
    c.value = 3.0;
    c.labelOffX = 2.5;
    c.labelOffY = -1.75;
    sk.addConstraint(c);

    // Serialize via writeSketchBody
    std::stringstream ss;
    materializr::ProjectIO::writeSketchBody(ss, sk);

    // Deserialize via parseSketchBody
    Sketch loaded;
    materializr::ProjectIO::parseSketchBody(ss, loaded, "SKETCH_END");

    ASSERT_EQ(loaded.getConstraints().size(), 1u);
    const Constraint& lc = loaded.getConstraints()[0];
    EXPECT_EQ(lc.type, ConstraintType::DistancePointLine);
    EXPECT_DOUBLE_EQ(lc.value, 3.0);
    EXPECT_DOUBLE_EQ(lc.labelOffX, 2.5);
    EXPECT_DOUBLE_EQ(lc.labelOffY, -1.75);
}

#include "modeling/SketchTool.h"

using materializr::DimEntityKind;
using materializr::DimPick;
using materializr::PendingDimension;
using materializr::SketchTool;

namespace {

// 10-unit horizontal line at y=0 and a second line at `deg` degrees from it,
// plus a free point at (5,3). Returns ids via out-params.
struct DimFixture {
    Sketch sk;
    int pA, pB, lnAB;      // horizontal line
    int pC, pD, lnCD;      // rotated line
    int pFree;
    explicit DimFixture(float deg) {
        pA = sk.addPoint({0.0f, 0.0f});
        pB = sk.addPoint({10.0f, 0.0f});
        lnAB = sk.addLine(pA, pB);
        float r = deg * 3.14159265358979f / 180.0f;
        pC = sk.addPoint({0.0f, 5.0f});
        pD = sk.addPoint({10.0f * std::cos(r), 5.0f + 10.0f * std::sin(r)});
        lnCD = sk.addLine(pC, pD);
        pFree = sk.addPoint({5.0f, 3.0f});
    }
};

DimPick pick(DimEntityKind k, int id) { return DimPick{k, id}; }

} // namespace

TEST(DimensionResolve, CircleAloneIsRadius) {
    Sketch sk;
    int c = sk.addPoint({0.0f, 0.0f});
    int ci = sk.addCircle(c, 6.5);
    auto r = SketchTool::resolveDimension(sk, pick(DimEntityKind::Circle, ci), DimPick{});
    ASSERT_TRUE(r.valid);
    EXPECT_EQ(r.type, ConstraintType::Radius);
    EXPECT_EQ(r.entityA, ci);
    EXPECT_NEAR(r.measured, 6.5, 1e-9);
}

TEST(DimensionResolve, LineAloneIsEndpointDistance) {
    DimFixture f(30.0f);
    auto r = SketchTool::resolveDimension(f.sk, pick(DimEntityKind::Line, f.lnAB), DimPick{});
    ASSERT_TRUE(r.valid);
    EXPECT_EQ(r.type, ConstraintType::Distance);
    EXPECT_EQ(r.entityA, f.pA);
    EXPECT_EQ(r.entityB, f.pB);
    EXPECT_NEAR(r.measured, 10.0, 1e-6);
}

TEST(DimensionResolve, PointPointIsDistance) {
    DimFixture f(30.0f);
    auto r = SketchTool::resolveDimension(f.sk, pick(DimEntityKind::Point, f.pA),
                                          pick(DimEntityKind::Point, f.pFree));
    ASSERT_TRUE(r.valid);
    EXPECT_EQ(r.type, ConstraintType::Distance);
    EXPECT_NEAR(r.measured, std::sqrt(25.0 + 9.0), 1e-6);
}

TEST(DimensionResolve, PointLineEitherOrderIsDistancePointLine) {
    DimFixture f(30.0f);
    auto r1 = SketchTool::resolveDimension(f.sk, pick(DimEntityKind::Point, f.pFree),
                                           pick(DimEntityKind::Line, f.lnAB));
    auto r2 = SketchTool::resolveDimension(f.sk, pick(DimEntityKind::Line, f.lnAB),
                                           pick(DimEntityKind::Point, f.pFree));
    for (const auto& r : {r1, r2}) {
        ASSERT_TRUE(r.valid);
        EXPECT_EQ(r.type, ConstraintType::DistancePointLine);
        EXPECT_EQ(r.entityA, f.pFree);
        EXPECT_EQ(r.entityB, f.lnAB);
        EXPECT_NEAR(r.measured, 3.0, 1e-6);
        EXPECT_EQ(r.rigidLineId, -1) << "a point pick moves only the point";
    }
}

TEST(DimensionResolve, ParallelLinesGiveDistance_NonParallelGiveAngle) {
    DimFixture par(0.5f);   // inside the 1° parallel threshold
    auto rp = SketchTool::resolveDimension(par.sk, pick(DimEntityKind::Line, par.lnAB),
                                           pick(DimEntityKind::Line, par.lnCD));
    ASSERT_TRUE(rp.valid);
    EXPECT_EQ(rp.type, ConstraintType::DistancePointLine);
    EXPECT_EQ(rp.entityA, par.pC);   // second line's start point
    EXPECT_EQ(rp.entityB, par.lnAB); // measured against the first line
    EXPECT_EQ(rp.rigidLineId, par.lnCD) << "picked as two lines: the whole second line";

    DimFixture ang(30.0f);
    auto ra = SketchTool::resolveDimension(ang.sk, pick(DimEntityKind::Line, ang.lnAB),
                                           pick(DimEntityKind::Line, ang.lnCD));
    ASSERT_TRUE(ra.valid);
    EXPECT_EQ(ra.type, ConstraintType::Angle);
    EXPECT_EQ(ra.entityA, ang.lnAB);
    EXPECT_EQ(ra.entityB, ang.lnCD);
    EXPECT_NEAR(ra.measured, 30.0 * 3.14159265358979 / 180.0, 1e-4); // signed, B rel A
}

TEST(DimensionResolve, AntiParallelLinesGiveDistance) {
    // 179.5° apart folds to 0.5° - inside the parallel threshold.
    DimFixture f(179.5f);
    auto r = SketchTool::resolveDimension(f.sk, pick(DimEntityKind::Line, f.lnAB),
                                          pick(DimEntityKind::Line, f.lnCD));
    ASSERT_TRUE(r.valid);
    EXPECT_EQ(r.type, ConstraintType::DistancePointLine);
    EXPECT_EQ(r.entityA, f.pC);
    EXPECT_EQ(r.entityB, f.lnAB);
}

TEST(DimensionResolve, ParallelPickPrefersEndpointOverFirstSegment) {
    // Second line drawn so its START's perpendicular foot lands past the
    // first segment's end (t≈1.5) while its END's foot lands inside (t≈0.5).
    // The dim must pin the END point, or the label hangs off to the side
    // over unrelated geometry (the rectangle "third line" bug).
    Sketch sk;
    int a = sk.addPoint({0.0f, 0.0f});
    int b = sk.addPoint({10.0f, 0.0f});
    int lnA = sk.addLine(a, b);
    int cS = sk.addPoint({15.0f, 5.0f});
    int cE = sk.addPoint({5.0f, 5.0f});
    int lnC = sk.addLine(cS, cE);
    auto r = SketchTool::resolveDimension(sk, pick(DimEntityKind::Line, lnA),
                                          pick(DimEntityKind::Line, lnC));
    ASSERT_TRUE(r.valid);
    EXPECT_EQ(r.type, ConstraintType::DistancePointLine);
    EXPECT_EQ(r.entityA, cE); // endpoint whose foot is inside the first segment
    EXPECT_EQ(r.entityB, lnA);
    EXPECT_NEAR(r.measured, 5.0, 1e-6);
}

TEST(DimensionResolve, InvalidCombosAreInvalid) {
    Sketch sk;
    int p = sk.addPoint({5.0f, 0.0f});
    // lone point
    auto r2 = SketchTool::resolveDimension(sk, pick(DimEntityKind::Point, p), DimPick{});
    EXPECT_FALSE(r2.valid);
    // dangling id
    auto r3 = SketchTool::resolveDimension(sk, pick(DimEntityKind::Line, 9999), DimPick{});
    EXPECT_FALSE(r3.valid);
}

TEST(DimensionResolve, TwoCirclesGiveRimGap) {
    Sketch sk;
    int cA = sk.addPoint({0.0f, 0.0f});
    int ciA = sk.addCircle(cA, 5.0);
    int cB = sk.addPoint({8.0f, 6.0f}); // centre distance 10
    int ciB = sk.addCircle(cB, 3.0);
    auto r = SketchTool::resolveDimension(sk, pick(DimEntityKind::Circle, ciA),
                                          pick(DimEntityKind::Circle, ciB));
    ASSERT_TRUE(r.valid);
    EXPECT_EQ(r.type, ConstraintType::CircleGap);
    EXPECT_EQ(r.entityA, ciA); // the circles, not their centre points
    EXPECT_EQ(r.entityB, ciB);
    EXPECT_NEAR(r.measured, 2.0, 1e-6); // 10 - 5 - 3
}

// Degenerate pick: a point that IS an endpoint of the target line measures a
// perpendicular distance of 0 by construction, which - if resolveDimension
// let it through - would create a DistancePointLine constraint whose
// applyCorrection has nothing to correct along (see the solver-side
// DegeneratePointOnOwnLineStaysBounded test above). Both reachable paths
// (direct point+line pick, and the line-line parallel branch whose derived
// point is the second line's own start) must reject instead.
TEST(DimensionResolve, RejectsPointOnOwnLineEndpoint) {
    DimFixture f(30.0f);
    // pA is the START point of lnAB itself.
    auto r1 = SketchTool::resolveDimension(f.sk, pick(DimEntityKind::Point, f.pA),
                                           pick(DimEntityKind::Line, f.lnAB));
    EXPECT_FALSE(r1.valid);
    // pB is the END point of lnAB - same rejection, opposite endpoint and
    // opposite pick order (line first, point second).
    auto r2 = SketchTool::resolveDimension(f.sk, pick(DimEntityKind::Line, f.lnAB),
                                           pick(DimEntityKind::Point, f.pB));
    EXPECT_FALSE(r2.valid);
    // Sanity: a genuinely off-line point through the same branch still
    // resolves normally (guards against an over-broad rejection).
    auto r3 = SketchTool::resolveDimension(f.sk, pick(DimEntityKind::Point, f.pFree),
                                           pick(DimEntityKind::Line, f.lnAB));
    EXPECT_TRUE(r3.valid);
}

TEST(DimensionResolve, RejectsChainedCollinearLineLineSharedVertex) {
    Sketch sk;
    int pA = sk.addPoint({0.0f, 0.0f});
    int pB = sk.addPoint({10.0f, 0.0f});
    int lnAB = sk.addLine(pA, pB);
    // Second line starts exactly AT pB (a chained segment sharing the
    // vertex, e.g. drawn as a continuing line chain) and is nearly
    // collinear with AB (~0.29 deg) - inside the parallel threshold. The
    // parallel branch's derived point (second line's start == pB) is an
    // endpoint of the FIRST line, so this must reject just like the direct
    // point+line pick above.
    int pF = sk.addPoint({20.0f, 0.05f});
    int lnBF = sk.addLine(pB, pF);
    auto r = SketchTool::resolveDimension(sk, pick(DimEntityKind::Line, lnAB),
                                          pick(DimEntityKind::Line, lnBF));
    EXPECT_FALSE(r.valid);
}

// TEST GAP 9: pin the parallel/angle threshold's boundary behaviour. The
// tolerance check in resolveDimension is `folded <= kParallelTol` with
// kParallelTol == 1.0 degree in double precision. DimFixture builds its
// rotated line through a FLOAT pi/180 conversion and float sin/cos, so the
// angle it actually produces for deg=1.0 is not bit-identical to the double
// 1-degree tolerance - empirically (see scratch probe) it lands a hair
// UNDER the tolerance, so <= keeps 1.0 deg on the parallel
// (DistancePointLine) side. 1.5 deg is unambiguously past the threshold.
TEST(DimensionResolve, ParallelThresholdBoundary) {
    DimFixture at1(1.0f);
    auto atThreshold = SketchTool::resolveDimension(
        at1.sk, pick(DimEntityKind::Line, at1.lnAB), pick(DimEntityKind::Line, at1.lnCD));
    ASSERT_TRUE(atThreshold.valid);
    EXPECT_EQ(atThreshold.type, ConstraintType::DistancePointLine);

    DimFixture at15(1.5f);
    auto pastThreshold = SketchTool::resolveDimension(
        at15.sk, pick(DimEntityKind::Line, at15.lnAB), pick(DimEntityKind::Line, at15.lnCD));
    ASSERT_TRUE(pastThreshold.valid);
    EXPECT_EQ(pastThreshold.type, ConstraintType::Angle);
}

// linesParallelWithinDimTol is the shared "same tolerance as
// resolveDimension's line-line branch" helper the mirrored-DistancePointLine
// dedup in Application::applyPendingDimension gates on (Application-level
// logic remains untestable here per the established exception; this
// standalone helper is the part of that fix that IS unit-testable).
TEST(DimensionResolve, LinesParallelWithinDimTol) {
    DimFixture par(0.5f);   // inside the 1 deg threshold
    EXPECT_TRUE(SketchTool::linesParallelWithinDimTol(par.sk, par.lnAB, par.lnCD));

    DimFixture ang(30.0f);  // well past the threshold
    EXPECT_FALSE(SketchTool::linesParallelWithinDimTol(ang.sk, ang.lnAB, ang.lnCD));

    DimFixture anti(179.5f); // anti-parallel: folds to 0.5 deg, inside threshold
    EXPECT_TRUE(SketchTool::linesParallelWithinDimTol(anti.sk, anti.lnAB, anti.lnCD));

    // Dangling / self / degenerate inputs are all false, not crashes.
    EXPECT_FALSE(SketchTool::linesParallelWithinDimTol(par.sk, par.lnAB, 9999));
    Sketch degenerate;
    int dp1 = degenerate.addPoint({0.0f, 0.0f});
    int dp2 = degenerate.addPoint({0.0f, 0.0f}); // zero-length line
    int dln = degenerate.addLine(dp1, dp2);
    int dp3 = degenerate.addPoint({5.0f, 0.0f});
    int dp4 = degenerate.addPoint({10.0f, 0.0f});
    int dln2 = degenerate.addLine(dp3, dp4);
    EXPECT_FALSE(SketchTool::linesParallelWithinDimTol(degenerate, dln, dln2));
}

// The triangle-altitude scenario the parallel gate exists to prevent: two
// lines sharing endpoint p2 but at a real (non-parallel) angle. Dimensioning
// p1-to-L2 then, separately, p2-to-L1 satisfies the OLD mirrored-DPL
// endpoint-membership check (each picked point is an endpoint of the OTHER
// line) but is not the same physical gap - the fix's parallel gate must
// reject it so applyPendingDimension (untestable here) falls through to
// adding a second, independent constraint instead of overwriting the first.
TEST(DimensionResolve, TriangleAltitudeIsNotMirroredDPL) {
    Sketch sk;
    // A right-angle-ish triangle: L1 = p1-p2 (horizontal), L2 = p2-p3
    // (vertical) - 90 deg apart, nowhere near the 1 deg parallel tolerance.
    int p1 = sk.addPoint({0.0f, 0.0f});
    int p2 = sk.addPoint({10.0f, 0.0f});
    int l1 = sk.addLine(p1, p2);
    int p3 = sk.addPoint({10.0f, 10.0f});
    int l2 = sk.addLine(p2, p3);
    EXPECT_FALSE(SketchTool::linesParallelWithinDimTol(sk, l1, l2));
}

TEST(DimensionResolve, CircleCentreToLineIsDistancePointLine) {
    // Hole-centre-to-edge: the single most common machining dimension. The
    // circle pick substitutes its centre point.
    Sketch sk;
    int la = sk.addPoint({0.0f, 0.0f});
    int lb = sk.addPoint({20.0f, 0.0f});
    int ln = sk.addLine(la, lb);
    int ctr = sk.addPoint({10.0f, 7.0f});
    int ci  = sk.addCircle(ctr, 2.0);

    auto r = SketchTool::resolveDimension(sk, {DimEntityKind::Circle, ci},
                                              {DimEntityKind::Line, ln});
    ASSERT_TRUE(r.valid) << "circle+line must resolve, not be rejected";
    EXPECT_EQ(r.type, ConstraintType::DistancePointLine);
    EXPECT_EQ(r.entityA, ctr) << "should measure from the circle's centre";
    EXPECT_EQ(r.entityB, ln);
    EXPECT_NEAR(r.measured, 7.0, 1e-6);
}

TEST(DimensionResolve, CircleCentreToLineIsOrderIndependent) {
    Sketch sk;
    int la = sk.addPoint({0.0f, 0.0f});
    int lb = sk.addPoint({20.0f, 0.0f});
    int ln = sk.addLine(la, lb);
    int ctr = sk.addPoint({10.0f, 7.0f});
    int ci  = sk.addCircle(ctr, 2.0);

    auto r = SketchTool::resolveDimension(sk, {DimEntityKind::Line, ln},
                                              {DimEntityKind::Circle, ci});
    ASSERT_TRUE(r.valid);
    EXPECT_EQ(r.type, ConstraintType::DistancePointLine);
    EXPECT_EQ(r.entityA, ctr);
    EXPECT_NEAR(r.measured, 7.0, 1e-6);
}

TEST(DimensionResolve, CircleCentreToPointIsDistance) {
    Sketch sk;
    int ctr = sk.addPoint({0.0f, 0.0f});
    int ci  = sk.addCircle(ctr, 2.0);
    int p   = sk.addPoint({3.0f, 4.0f});

    auto r = SketchTool::resolveDimension(sk, {DimEntityKind::Circle, ci},
                                              {DimEntityKind::Point, p});
    ASSERT_TRUE(r.valid);
    EXPECT_EQ(r.type, ConstraintType::Distance);
    EXPECT_NEAR(r.measured, 5.0, 1e-6);
}

TEST(DimensionResolve, ArcCentreToLineWorksToo) {
    Sketch sk;
    int la = sk.addPoint({0.0f, 0.0f});
    int lb = sk.addPoint({20.0f, 0.0f});
    int ln = sk.addLine(la, lb);
    int ctr = sk.addPoint({5.0f, 9.0f});
    int s   = sk.addPoint({8.0f, 9.0f});
    int e   = sk.addPoint({5.0f, 12.0f});
    int ar  = sk.addArc(ctr, s, e, 3.0);

    auto r = SketchTool::resolveDimension(sk, {DimEntityKind::Arc, ar},
                                              {DimEntityKind::Line, ln});
    ASSERT_TRUE(r.valid);
    EXPECT_EQ(r.type, ConstraintType::DistancePointLine);
    EXPECT_EQ(r.entityA, ctr);
    EXPECT_NEAR(r.measured, 9.0, 1e-6);
}

TEST(DimensionResolve, TwoCirclesStillGiveRimGapNotCentreDistance) {
    // Regression: the centre-substitution above must not swallow the
    // circle+circle case, which stays a rim-to-rim gap.
    Sketch sk;
    int cA = sk.addPoint({0.0f, 0.0f});
    int ciA = sk.addCircle(cA, 5.0);
    int cB = sk.addPoint({20.0f, 0.0f});
    int ciB = sk.addCircle(cB, 3.0);

    auto r = SketchTool::resolveDimension(sk, {DimEntityKind::Circle, ciA},
                                              {DimEntityKind::Circle, ciB});
    ASSERT_TRUE(r.valid);
    EXPECT_EQ(r.type, ConstraintType::CircleGap);
    EXPECT_NEAR(r.measured, 12.0, 1e-6);
}

TEST(DimensionPersistence, LegacyKLinesCarryNoOrientation) {
    // The orientation pair (which side an unsigned dimension was placed on) is
    // the 10th/11th field. No file written before it existed has it, and a
    // 9-field line leaves the stream failed for the two extractions, so the
    // "not recorded" default must stand rather than picking up garbage.
    std::string body =
        "PLANE 0 0 0 0 0 1 1 0 0 0 1 0\n"
        "POINT_COUNT 2\n"
        "P 1 0 0 0 0\n"
        "P 2 4 0 0 0\n"
        "LINE_COUNT 1\n"
        "L 3 1 2 0 0\n"
        "CIRCLE_COUNT 0\n"
        "ARC_COUNT 0\n"
        "SPLINE_COUNT 0\n"
        "POLYGON_COUNT 0\n"
        "CONSTRAINT_COUNT 3\n"
        "K 4 3 1 2 4 0\n"                    // 6 fields
        "K 5 3 1 2 4 0 1.5 2.5\n"            // 8 fields
        "K 6 3 1 2 4 0 1.5 2.5 1\n"          // 9 fields (pre-orientation)
        "SKETCH_END\n";
    std::istringstream is(body);
    Sketch sk;
    materializr::ProjectIO::parseSketchBody(is, sk, "SKETCH_END");
    ASSERT_EQ(sk.getConstraints().size(), 3u);
    for (const auto& c : sk.getConstraints()) {
        EXPECT_DOUBLE_EQ(c.orientX, 0.0) << "constraint id " << c.id;
        EXPECT_DOUBLE_EQ(c.orientY, 0.0) << "constraint id " << c.id;
        EXPECT_TRUE(c.isDriving) << "constraint id " << c.id;
    }
}

TEST(DimensionPersistence, OrientationRoundTrips) {
    // A point-line distance placed on the NEGATIVE side must come back on the
    // negative side after a save/load, or reopening a project would let the
    // next edit mirror the geometry.
    Sketch sk;
    int a = sk.addPoint({0.0f, 0.0f});
    int b = sk.addPoint({10.0f, 0.0f});
    int ln = sk.addLine(a, b);
    int p = sk.addPoint({5.0f, -4.0f});

    Constraint d{};
    d.type = ConstraintType::DistancePointLine;
    d.entityA = p;
    d.entityB = ln;
    d.value = 4.0;
    sk.addConstraint(d);

    SketchSolver solver;
    ASSERT_TRUE(solver.solve(sk, 500, 1e-4));
    ASSERT_LT(sk.getConstraints()[0].orientX, 0.0) << "should record the -1 side";

    std::ostringstream os;
    materializr::ProjectIO::writeSketchBody(os, sk);
    std::istringstream is(os.str());
    Sketch loaded;
    materializr::ProjectIO::parseSketchBody(is, loaded, "SKETCH_END");

    ASSERT_EQ(loaded.getConstraints().size(), 1u);
    EXPECT_DOUBLE_EQ(loaded.getConstraints()[0].orientX,
                     sk.getConstraints()[0].orientX);
    EXPECT_DOUBLE_EQ(loaded.getConstraints()[0].orientY,
                     sk.getConstraints()[0].orientY);
}

// ── Line-to-line distance: the second line keeps its angle ──────────────────
//
// A distance picked between two lines used to be solved as the distance from
// ONE endpoint of the second line, and driving it moved that endpoint alone -
// so the line pivoted about its other end. It now holds both ends at the
// distance: the line lies parallel at that distance, translating rather than
// rotating when the value changes.

#include "core/Document.h"
#include "modeling/CombineSketchesOp.h"
#include "modeling/SketchEditOp.h"

using materializr::LineLineTarget;
using materializr::SketchEditOp;
using materializr::SketchLine;

namespace {

double angleOf(const Sketch& sk, int lineId) {
    for (const auto& l : sk.getLines()) {
        if (l.id != lineId) continue;
        const glm::vec2 d = sk.getPoint(l.endPointId)->pos - sk.getPoint(l.startPointId)->pos;
        return std::atan2(d.y, d.x);
    }
    return 1e9;
}

double lengthOf(const Sketch& sk, int lineId) {
    for (const auto& l : sk.getLines()) {
        if (l.id != lineId) continue;
        return glm::length(sk.getPoint(l.endPointId)->pos - sk.getPoint(l.startPointId)->pos);
    }
    return -1.0;
}

// Pick AB then CD, and add the result as a DRIVING dimension at `value` - the
// same Constraint applyPendingDimension builds (via constraintFromPending).
int driveLineLine(DimFixture& f, double value) {
    const PendingDimension pd = SketchTool::resolveDimension(
        f.sk, DimPick{DimEntityKind::Line, f.lnAB}, DimPick{DimEntityKind::Line, f.lnCD});
    EXPECT_TRUE(pd.valid);
    Constraint c = SketchTool::constraintFromPending(pd);
    c.isDriving = true;
    c.value = value;
    return f.sk.addConstraint(c);
}

} // namespace

TEST(DimensionLineLine, ConstraintFromPendingCarriesProvenance) {
    DimFixture f(0.0f);
    const PendingDimension pd = SketchTool::resolveDimension(
        f.sk, DimPick{DimEntityKind::Line, f.lnAB}, DimPick{DimEntityKind::Line, f.lnCD});
    const Constraint c = SketchTool::constraintFromPending(pd);
    EXPECT_EQ(c.type, ConstraintType::DistancePointLine);
    EXPECT_EQ(c.entityA, pd.entityA);
    EXPECT_EQ(c.entityB, pd.entityB);
    EXPECT_DOUBLE_EQ(c.value, pd.measured);
    EXPECT_EQ(c.rigidLineId, f.lnCD);
    EXPECT_FALSE(c.isDriving) << "a placed dimension is a reference measurement";
}

TEST(DimensionLineLine, LineLineDistanceTranslatesAParallelLine) {
    DimFixture f(0.0f);
    const glm::vec2 c0 = f.sk.getPoint(f.pC)->pos, d0 = f.sk.getPoint(f.pD)->pos;
    const double ang0 = angleOf(f.sk, f.lnCD), len0 = lengthOf(f.sk, f.lnCD);
    driveLineLine(f, 9.0);  // 5 -> 9

    SketchSolver solver;
    EXPECT_TRUE(solver.solve(f.sk, 500, 1e-6));
    const glm::vec2 dc = f.sk.getPoint(f.pC)->pos - c0, dd = f.sk.getPoint(f.pD)->pos - d0;
    EXPECT_NEAR(dc.x, dd.x, 1e-3f) << "both ends moved by the same vector";
    EXPECT_NEAR(dc.y, dd.y, 1e-3f);
    EXPECT_NEAR(dc.y, 4.0f, 1e-3f);
    EXPECT_NEAR(angleOf(f.sk, f.lnCD), ang0, 1e-4) << "the line did not rotate";
    EXPECT_NEAR(lengthOf(f.sk, f.lnCD), len0, 1e-3);
    EXPECT_NEAR(f.sk.getPoint(f.pA)->pos.y, 0.0f, 1e-6f) << "the reference line stays put";
    EXPECT_NEAR(f.sk.getPoint(f.pB)->pos.y, 0.0f, 1e-6f);
}

TEST(DimensionLineLine, LineLineDistanceStraightensANearlyParallelLine) {
    DimFixture f(0.5f);  // inside the 1 degree parallel threshold
    driveLineLine(f, 8.0);
    SketchSolver solver;
    EXPECT_TRUE(solver.solve(f.sk, 500, 1e-6));
    EXPECT_NEAR(angleOf(f.sk, f.lnCD), angleOf(f.sk, f.lnAB), 1e-4) << "now parallel";
    EXPECT_NEAR(pointLineDist(f.sk, f.pC, f.lnAB), 8.0, 1e-3);
    EXPECT_NEAR(pointLineDist(f.sk, f.pD, f.lnAB), 8.0, 1e-3);
    EXPECT_NEAR(f.sk.getPoint(f.pB)->pos.y, 0.0f, 1e-6f);
}

TEST(DimensionLineLine, LineLineDistanceWithAPinnedEndpointStaysBounded) {
    // The measured end is Fixed, so the new distance can't be met. Driving each
    // end to its own target settles; translating the whole line by the pinned
    // end's correction would re-apply every pass and fling the other end.
    DimFixture f(0.0f);
    const int dim = driveLineLine(f, 9.0);  // delta 4
    int anchor = -1;
    for (const auto& c : f.sk.getConstraints()) if (c.id == dim) anchor = c.entityA;
    const int other = anchor == f.pC ? f.pD : f.pC;
    const glm::vec2 o0 = f.sk.getPoint(other)->pos;
    Constraint fix{};
    fix.type = ConstraintType::Fixed;
    fix.entityA = anchor;
    fix.value = f.sk.getPoint(anchor)->pos.x;
    fix.valueY = f.sk.getPoint(anchor)->pos.y;
    f.sk.addConstraint(fix);

    SketchSolver solver;
    EXPECT_FALSE(solver.solve(f.sk, 500, 1e-6)) << "over-constrained";
    EXPECT_LE(glm::length(f.sk.getPoint(other)->pos - o0), 4.0f + 1e-3f)
        << "the free end drifted instead of settling";
}

TEST(DimensionLineLine, LineLineDistanceMovesACoincidentNeighbour) {
    DimFixture f(0.0f);
    const int pE = f.sk.addPoint({0.0f, 5.0f});
    const int pF = f.sk.addPoint({-5.0f, 8.0f});
    f.sk.addLine(pE, pF);
    Constraint co{};
    co.type = ConstraintType::Coincident;
    co.entityA = f.pC;
    co.entityB = pE;
    f.sk.addConstraint(co);
    driveLineLine(f, 9.0);

    SketchSolver solver;
    EXPECT_TRUE(solver.solve(f.sk, 2000, 1e-5));
    EXPECT_NEAR(angleOf(f.sk, f.lnCD), angleOf(f.sk, f.lnAB), 1e-3);
    EXPECT_NEAR(pointLineDist(f.sk, f.pC, f.lnAB), 9.0, 1e-3);
    EXPECT_LT(glm::length(f.sk.getPoint(pE)->pos - f.sk.getPoint(f.pC)->pos), 1e-3f)
        << "the coincident end followed";
}

TEST(DimensionLineLine, PointLineDistanceStillMovesOnlyThePoint) {
    DimFixture f(0.0f);
    const glm::vec2 d0 = f.sk.getPoint(f.pD)->pos;
    const PendingDimension pd = SketchTool::resolveDimension(
        f.sk, DimPick{DimEntityKind::Point, f.pC}, DimPick{DimEntityKind::Line, f.lnAB});
    ASSERT_EQ(pd.rigidLineId, -1);
    Constraint c = SketchTool::constraintFromPending(pd);
    c.isDriving = true;
    c.value = 9.0;
    f.sk.addConstraint(c);
    SketchSolver solver;
    EXPECT_TRUE(solver.solve(f.sk, 500, 1e-6));
    EXPECT_NEAR(pointLineDist(f.sk, f.pC, f.lnAB), 9.0, 1e-3);
    EXPECT_LT(glm::length(f.sk.getPoint(f.pD)->pos - d0), 1e-6f) << "D is not dimensioned";
}

TEST(DimensionLineLine, ReferenceLineLineDimensionMeasuresTheAnchor) {
    DimFixture f(0.0f);
    const PendingDimension pd = SketchTool::resolveDimension(
        f.sk, DimPick{DimEntityKind::Line, f.lnAB}, DimPick{DimEntityKind::Line, f.lnCD});
    const int id = f.sk.addConstraint(SketchTool::constraintFromPending(pd));  // reference
    const int other = pd.entityA == f.pC ? f.pD : f.pC;
    f.sk.movePoint(other, f.sk.getPoint(other)->pos + glm::vec2(0.0f, 2.0f));
    const glm::vec2 o0 = f.sk.getPoint(other)->pos;

    SketchSolver solver;
    solver.solve(f.sk, 500, 1e-6);
    double v = -1.0;
    for (const auto& c : f.sk.getConstraints()) if (c.id == id) v = c.value;
    EXPECT_NEAR(v, 5.0, 1e-4) << "reads the anchored end, not the far one";
    EXPECT_LT(glm::length(f.sk.getPoint(other)->pos - o0), 1e-6f) << "a reference moves nothing";
}

TEST(DimensionLineLine, EquivalentGapDistanceFindsARectanglesHeight) {
    Sketch sk;
    const int bottom = sk.addRectangle({0.0f, 0.0f}, {10.0f, 6.0f});
    const int top = bottom + 2;  // addRectangle: bottom, right, top, left
    int height = -1;
    for (const auto& c : sk.getConstraints())
        if (c.type == ConstraintType::Distance && std::abs(c.value - 6.0) < 1e-6) height = c.id;
    ASSERT_GE(height, 0);
    const PendingDimension pd = SketchTool::resolveDimension(
        sk, DimPick{DimEntityKind::Line, bottom}, DimPick{DimEntityKind::Line, top});
    ASSERT_EQ(pd.rigidLineId, top);
    EXPECT_EQ(SketchTool::equivalentGapDistance(sk, pd), height);

    DimFixture f(0.0f);  // no Distance between the lines at all
    const PendingDimension free = SketchTool::resolveDimension(
        f.sk, DimPick{DimEntityKind::Line, f.lnAB}, DimPick{DimEntityKind::Line, f.lnCD});
    EXPECT_EQ(SketchTool::equivalentGapDistance(f.sk, free), -1);

    Constraint diag{};  // A to D: across the lines but not perpendicular to them
    diag.type = ConstraintType::Distance;
    diag.entityA = f.pA;
    diag.entityB = f.pD;
    diag.value = glm::length(f.sk.getPoint(f.pD)->pos - f.sk.getPoint(f.pA)->pos);
    f.sk.addConstraint(diag);
    EXPECT_EQ(SketchTool::equivalentGapDistance(f.sk, free), -1);
}

TEST(DimensionLineLine, ConvertedRectangleHeightMovesOnlyTheTopEdge) {
    Sketch sk;
    const int bottom = sk.addRectangle({0.0f, 0.0f}, {10.0f, 6.0f});
    const int top = bottom + 2;
    const PendingDimension pd = SketchTool::resolveDimension(
        sk, DimPick{DimEntityKind::Line, bottom}, DimPick{DimEntityKind::Line, top});
    const LineLineTarget t = SketchTool::lineLineDimensionTarget(sk, pd);
    ASSERT_EQ(t.kind, LineLineTarget::Convert);
    const size_t before = sk.getConstraints().size();
    SketchSolver solver;
    solver.setSketch(&sk);
    solver.solve(sk, 500, 1e-6);
    const int dofBefore = solver.degreesOfFreedom();
    for (auto& c : sk.getMutableConstraints())
        if (c.id == t.id) {
            SketchTool::convertToLineLineDimension(c, pd);
            c.value = 9.0;
        }
    EXPECT_EQ(sk.getConstraints().size(), before) << "converted, not added";
    EXPECT_TRUE(solver.solve(sk, 500, 1e-6));
    EXPECT_EQ(solver.degreesOfFreedom(), dofBefore) << "same one equation as the Distance";

    const SketchLine* b = nullptr;
    const SketchLine* tp = nullptr;
    for (const auto& l : sk.getLines()) {
        if (l.id == bottom) b = &l;
        if (l.id == top) tp = &l;
    }
    ASSERT_TRUE(b && tp);
    EXPECT_NEAR(sk.getPoint(b->startPointId)->pos.y, 0.0f, 1e-4f) << "the reference edge stays";
    EXPECT_NEAR(sk.getPoint(b->endPointId)->pos.y, 0.0f, 1e-4f);
    EXPECT_NEAR(sk.getPoint(tp->startPointId)->pos.y, 9.0f, 1e-3f);
    EXPECT_NEAR(sk.getPoint(tp->endPointId)->pos.y, 9.0f, 1e-3f);
}

TEST(DimensionLineLine, ConvertedConnectorDistanceKeepsFreeLinesParallel) {
    DimFixture f(0.0f);
    Constraint conn{};  // a perpendicular point-point dimension between the lines
    conn.type = ConstraintType::Distance;
    conn.entityA = f.pA;
    conn.entityB = f.pC;
    conn.value = 5.0;
    const int connId = f.sk.addConstraint(conn);
    const PendingDimension pd = SketchTool::resolveDimension(
        f.sk, DimPick{DimEntityKind::Line, f.lnAB}, DimPick{DimEntityKind::Line, f.lnCD});
    const LineLineTarget t = SketchTool::lineLineDimensionTarget(f.sk, pd);
    ASSERT_EQ(t.kind, LineLineTarget::Convert);
    ASSERT_EQ(t.id, connId);
    for (auto& c : f.sk.getMutableConstraints())
        if (c.id == t.id) {
            SketchTool::convertToLineLineDimension(c, pd);
            c.value = 8.0;
        }
    const double angAB = angleOf(f.sk, f.lnAB), angCD = angleOf(f.sk, f.lnCD);
    SketchSolver solver;
    EXPECT_TRUE(solver.solve(f.sk, 500, 1e-6));
    EXPECT_NEAR(angleOf(f.sk, f.lnAB), angAB, 1e-4) << "editing a point-point Distance "
                                                       "would have rotated both lines";
    EXPECT_NEAR(angleOf(f.sk, f.lnCD), angCD, 1e-4);
    EXPECT_NEAR(pointLineDist(f.sk, f.pD, f.lnAB), 8.0, 1e-3);
}

TEST(DimensionLineLine, TargetPrefersAnExistingDimensionOverConversion) {
    DimFixture f(0.0f);
    const PendingDimension pd = SketchTool::resolveDimension(
        f.sk, DimPick{DimEntityKind::Line, f.lnAB}, DimPick{DimEntityKind::Line, f.lnCD});
    EXPECT_EQ(SketchTool::lineLineDimensionTarget(f.sk, pd).kind, LineLineTarget::None);

    Constraint conn{};
    conn.type = ConstraintType::Distance;
    conn.entityA = f.pA;
    conn.entityB = f.pC;
    conn.value = 5.0;
    const int connId = f.sk.addConstraint(conn);
    LineLineTarget t = SketchTool::lineLineDimensionTarget(f.sk, pd);
    EXPECT_EQ(t.kind, LineLineTarget::Convert);
    EXPECT_EQ(t.id, connId);

    // Both present: the existing line-line dimension wins, the Distance is left alone.
    const int dplId = f.sk.addConstraint(SketchTool::constraintFromPending(pd));
    t = SketchTool::lineLineDimensionTarget(f.sk, pd);
    EXPECT_EQ(t.kind, LineLineTarget::Reuse);
    EXPECT_EQ(t.id, dplId);

    // A point pick never converts.
    const PendingDimension pointPick = SketchTool::resolveDimension(
        f.sk, DimPick{DimEntityKind::Point, f.pC}, DimPick{DimEntityKind::Line, f.lnAB});
    EXPECT_EQ(SketchTool::lineLineDimensionTarget(f.sk, pointPick).kind, LineLineTarget::None);
}

TEST(DimensionLineLine, IdenticalIdsAreTheSameDimensionWhateverThePick) {
    // An existing point-to-line dimension from C to AB and a line-line pick
    // resolving to exactly C and AB measure the same thing: the pick takes it
    // over (the app then adopts the pick's rigidLineId) rather than stacking a
    // second driving constraint on the same point and line.
    DimFixture f(0.0f);
    const PendingDimension pointPick = SketchTool::resolveDimension(
        f.sk, DimPick{DimEntityKind::Point, f.pC}, DimPick{DimEntityKind::Line, f.lnAB});
    const int existing = f.sk.addConstraint(SketchTool::constraintFromPending(pointPick));
    const PendingDimension linePick = SketchTool::resolveDimension(
        f.sk, DimPick{DimEntityKind::Line, f.lnAB}, DimPick{DimEntityKind::Line, f.lnCD});
    ASSERT_EQ(linePick.entityA, f.pC);
    const LineLineTarget t = SketchTool::lineLineDimensionTarget(f.sk, linePick);
    EXPECT_EQ(t.kind, LineLineTarget::Reuse);
    EXPECT_EQ(t.id, existing);
}

TEST(DimensionLineLine, SameLineLineDimensionNeedsMatchingProvenance) {
    DimFixture f(0.0f);
    const PendingDimension fwd = SketchTool::resolveDimension(
        f.sk, DimPick{DimEntityKind::Line, f.lnAB}, DimPick{DimEntityKind::Line, f.lnCD});
    const PendingDimension rev = SketchTool::resolveDimension(
        f.sk, DimPick{DimEntityKind::Line, f.lnCD}, DimPick{DimEntityKind::Line, f.lnAB});
    ASSERT_GE(fwd.rigidLineId, 0);
    ASSERT_GE(rev.rigidLineId, 0);
    const Constraint cFwd = SketchTool::constraintFromPending(fwd);
    EXPECT_TRUE(SketchTool::sameLineLineDimension(f.sk, cFwd, rev)) << "reversed pick";

    // A point-to-line dimension on a corner of the other line is not proven to
    // be that gap: the old membership rule would have said it is.
    const PendingDimension cornerPoint = SketchTool::resolveDimension(
        f.sk, DimPick{DimEntityKind::Point, f.pC}, DimPick{DimEntityKind::Line, f.lnAB});
    const Constraint cCorner = SketchTool::constraintFromPending(cornerPoint);
    EXPECT_FALSE(SketchTool::sameLineLineDimension(f.sk, cCorner, rev));

    // Two constraints from before the field: the old rule still applies.
    Constraint legacy = cCorner;  // (C, AB), no provenance
    PendingDimension legacyPick = rev;
    legacyPick.rigidLineId = -1;  // (A-end, CD), no provenance
    EXPECT_TRUE(SketchTool::sameLineLineDimension(f.sk, legacy, legacyPick));
}

TEST(DimensionLineLine, PruningDropsADimensionWhoseLineIsGone) {
    DimFixture f(0.0f);
    const int pX = f.sk.addPoint({0.0f, 9.0f});
    f.sk.addLine(f.pC, pX);  // keeps C alive once CD is gone
    const int pY = f.sk.addPoint({3.0f, 2.0f});
    const int keepLine = f.sk.addLine(pY, f.sk.addPoint({3.0f, 7.0f}));
    const PendingDimension pd = SketchTool::resolveDimension(
        f.sk, DimPick{DimEntityKind::Line, f.lnAB}, DimPick{DimEntityKind::Line, f.lnCD});
    ASSERT_EQ(pd.entityA, f.pC);
    const int rigid = f.sk.addConstraint(SketchTool::constraintFromPending(pd));
    Constraint pointLine = makeDPL(f.pC, f.lnAB, 5.0);  // same point, no provenance
    const int plain = f.sk.addConstraint(pointLine);
    Constraint eq{};  // an Equal carrying a stale rigidLineId must not be touched
    eq.type = ConstraintType::Equal;
    eq.entityA = f.lnAB;
    eq.entityB = keepLine;
    eq.rigidLineId = f.lnCD;
    const int equal = f.sk.addConstraint(eq);

    f.sk.removeElement(f.lnCD);
    f.sk.pruneOrphanPoints();
    bool haveRigid = false, havePlain = false, haveEqual = false;
    for (const auto& c : f.sk.getConstraints()) {
        haveRigid |= c.id == rigid;
        havePlain |= c.id == plain;
        haveEqual |= c.id == equal;
    }
    EXPECT_FALSE(haveRigid) << "its line is gone";
    EXPECT_TRUE(havePlain) << "a point-to-line dimension on a surviving point stays";
    EXPECT_TRUE(haveEqual) << "the field means nothing outside DistancePointLine";
}

TEST(DimensionLineLine, RigidLineIdRoundTripsThroughEveryWriter) {
    DimFixture f(0.0f);
    const PendingDimension pd = SketchTool::resolveDimension(
        f.sk, DimPick{DimEntityKind::Line, f.lnAB}, DimPick{DimEntityKind::Line, f.lnCD});
    f.sk.addConstraint(SketchTool::constraintFromPending(pd));
    auto rigidOf = [](const Sketch& sk) {
        for (const auto& c : sk.getConstraints())
            if (c.type == ConstraintType::DistancePointLine) return c.rigidLineId;
        return -99;
    };

    // writeSketchBody (the helper also used for snapshots) and back.
    std::stringstream ss;
    materializr::ProjectIO::writeSketchBody(ss, f.sk);
    Sketch back;
    materializr::ProjectIO::parseSketchBody(ss, back, "SKETCH_END");
    EXPECT_EQ(rigidOf(back), f.lnCD);

    // Whole-project save/load.
    Document doc;
    auto live = std::make_shared<Sketch>(f.sk);
    const int sid = doc.addSketch(live, "ll");
    const std::string path = tmpProjectPath("dim_rigid_roundtrip.mzr");
    ASSERT_TRUE(ProjectIO::save(path, doc).success);
    Document loaded;
    ASSERT_TRUE(ProjectIO::load(path, loaded).success);
    std::remove(path.c_str());
    ASSERT_EQ(loaded.getAllSketchIds().size(), 1u);
    EXPECT_EQ(rigidOf(*loaded.getSketch(loaded.getAllSketchIds()[0])), f.lnCD);

    // SketchEditOp's own snapshot writer (undo history in a saved project).
    auto before = std::make_shared<Sketch>(f.sk);
    auto after = std::make_shared<Sketch>(f.sk);
    SketchEditOp op(live, before, after);
    const std::string blob = op.serializeWithDocument(doc);
    ASSERT_FALSE(blob.empty());
    ASSERT_NE(sid, -1);
    const size_t at = blob.rfind("SKETCH_START");
    ASSERT_NE(at, std::string::npos);
    std::istringstream afterBlock(blob.substr(at));
    Sketch fromOp;
    materializr::ProjectIO::parseSketchBody(afterBlock, fromOp, "SKETCH_END");
    EXPECT_EQ(rigidOf(fromOp), f.lnCD);
}

TEST(DimensionLineLine, LegacyElevenFieldKLineHasNoProvenance) {
    std::string body =
        "PLANE 0 0 0 0 0 1 1 0 0 0 1 0\n"
        "POINT_COUNT 3\n"
        "P 1 0 0 0 0\n"
        "P 2 10 0 0 0\n"
        "P 4 5 3 0 0\n"
        "LINE_COUNT 1\n"
        "L 3 1 2 0 0\n"
        "CIRCLE_COUNT 0\n"
        "ARC_COUNT 0\n"
        "SPLINE_COUNT 0\n"
        "POLYGON_COUNT 0\n"
        "CONSTRAINT_COUNT 1\n"
        "K 5 12 4 3 3 0 0 0 1 1 0\n"
        "SKETCH_END\n";
    std::istringstream is(body);
    Sketch sk;
    materializr::ProjectIO::parseSketchBody(is, sk, "SKETCH_END");
    ASSERT_EQ(sk.getConstraints().size(), 1u);
    EXPECT_EQ(sk.getConstraints()[0].type, ConstraintType::DistancePointLine);
    EXPECT_EQ(sk.getConstraints()[0].rigidLineId, -1);
}

TEST(DimensionLineLine, CombineRemapsTheRigidLine) {
    Document doc;
    auto target = std::make_shared<Sketch>();
    target->addLine(target->addPoint({50.0f, 50.0f}), target->addPoint({60.0f, 50.0f}));
    DimFixture f(0.0f);
    const PendingDimension pd = SketchTool::resolveDimension(
        f.sk, DimPick{DimEntityKind::Line, f.lnAB}, DimPick{DimEntityKind::Line, f.lnCD});
    f.sk.addConstraint(SketchTool::constraintFromPending(pd));
    auto other = std::make_shared<Sketch>(f.sk);
    const int idA = doc.addSketch(target, "A");
    const int idB = doc.addSketch(other, "B");

    CombineSketchesOp op;
    op.setTarget(idA, *target);
    op.addOther(idB, *other, "B", true);
    ASSERT_TRUE(op.execute(doc));
    auto merged = doc.getSketch(idA);
    ASSERT_TRUE(merged);

    auto lineAt = [&](glm::vec2 a, glm::vec2 b) {
        for (const auto& l : merged->getLines()) {
            const glm::vec2 s = merged->getPoint(l.startPointId)->pos;
            const glm::vec2 e = merged->getPoint(l.endPointId)->pos;
            if (glm::length(s - a) < 1e-4f && glm::length(e - b) < 1e-4f) return l.id;
        }
        return -1;
    };
    const int mAB = lineAt({0.0f, 0.0f}, {10.0f, 0.0f});
    const int mCD = lineAt({0.0f, 5.0f}, {10.0f, 5.0f});
    ASSERT_GE(mAB, 0);
    ASSERT_GE(mCD, 0);
    bool found = false;
    for (const auto& c : merged->getConstraints()) {
        if (c.type != ConstraintType::DistancePointLine) continue;
        found = true;
        EXPECT_EQ(c.entityB, mAB);
        EXPECT_EQ(c.rigidLineId, mCD);
        EXPECT_LT(glm::length(merged->getPoint(c.entityA)->pos - glm::vec2(0.0f, 5.0f)), 1e-4f);
    }
    EXPECT_TRUE(found);
}

// Combine Sketches keyed its id map by the NEW ids (`id[p.id] = p.id = next++`
// evaluates the right side first), so the absorbed sketch's elements landed on
// the target's own points and its constraints were dropped or misattached.
TEST(DimensionLineLine, CombineKeepsTheAbsorbedSketchsGeometry) {
    Document doc;
    auto target = std::make_shared<Sketch>();  // ids 1..3, overlapping the source's
    target->addLine(target->addPoint({50.0f, 50.0f}), target->addPoint({60.0f, 50.0f}));

    auto src = std::make_shared<Sketch>();
    const int l0 = src->addPoint({0.0f, 0.0f}), l1 = src->addPoint({4.0f, 0.0f});
    const int line = src->addLine(l0, l1);
    const int cc = src->addPoint({10.0f, 10.0f});
    const int circle = src->addCircle(cc, 2.0);
    const int ac = src->addPoint({20.0f, 0.0f});
    const int as = src->addPoint({23.0f, 0.0f});
    const int ae = src->addPoint({20.0f, 3.0f});
    const int arc = src->addArc(ac, as, ae, 3.0);
    const int s0 = src->addPoint({30.0f, 0.0f}), s1 = src->addPoint({32.0f, 2.0f}),
              s2 = src->addPoint({34.0f, 0.0f});
    src->addSpline({s0, s1, s2});
    auto add = [&](ConstraintType t, int ent, double v) {
        Constraint k{};
        k.type = t;
        k.entityA = ent;
        k.value = v;
        src->addConstraint(k);
    };
    add(ConstraintType::Horizontal, line, 0.0);
    add(ConstraintType::Radius, circle, 2.0);
    add(ConstraintType::Radius, arc, 3.0);

    const int idA = doc.addSketch(target, "A");
    const int idB = doc.addSketch(src, "B");
    CombineSketchesOp op;
    op.setTarget(idA, *target);
    op.addOther(idB, *src, "B", true);
    ASSERT_TRUE(op.execute(doc));
    auto m = doc.getSketch(idA);
    ASSERT_TRUE(m);
    auto at = [&](int pt, glm::vec2 want) {
        const auto* p = m->getPoint(pt);
        return p && glm::length(p->pos - want) < 1e-4f;
    };

    // Point map: every absorbed element sits on the source's coordinates.
    int mLine = -1, mCircle = -1, mArc = -1;
    for (const auto& l : m->getLines())
        if (at(l.startPointId, {0.0f, 0.0f}) && at(l.endPointId, {4.0f, 0.0f})) mLine = l.id;
    for (const auto& c : m->getCircles())
        if (at(c.centerPointId, {10.0f, 10.0f})) mCircle = c.id;
    for (const auto& a : m->getArcs())
        if (at(a.centerPointId, {20.0f, 0.0f}) && at(a.startPointId, {23.0f, 0.0f}) &&
            at(a.endPointId, {20.0f, 3.0f})) mArc = a.id;
    EXPECT_GE(mLine, 0) << "the absorbed line kept its endpoints";
    EXPECT_GE(mCircle, 0) << "the absorbed circle kept its centre";
    EXPECT_GE(mArc, 0) << "the absorbed arc kept its points";
    bool splineOk = false;
    for (const auto& sp : m->getSplines())
        splineOk |= sp.controlPointIds.size() == 3 && at(sp.controlPointIds[0], {30.0f, 0.0f}) &&
                    at(sp.controlPointIds[1], {32.0f, 2.0f}) && at(sp.controlPointIds[2], {34.0f, 0.0f});
    EXPECT_TRUE(splineOk) << "the absorbed spline kept its control points";

    // Element maps: the constraints came across and point at those elements.
    bool horiz = false, rCircle = false, rArc = false;
    for (const auto& k : m->getConstraints()) {
        if (k.type == ConstraintType::Horizontal && k.entityA == mLine) horiz = true;
        if (k.type == ConstraintType::Radius && k.entityA == mCircle) rCircle = true;
        if (k.type == ConstraintType::Radius && k.entityA == mArc) rArc = true;
    }
    EXPECT_TRUE(horiz) << "the line's Horizontal is on the merged line";
    EXPECT_TRUE(rCircle) << "the circle's Radius is on the merged circle";
    EXPECT_TRUE(rArc) << "the arc's Radius is on the merged arc";
}
