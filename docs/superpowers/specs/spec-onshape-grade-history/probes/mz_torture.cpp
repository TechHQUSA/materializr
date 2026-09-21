// Torture test: sketch->pad->fillet(2 vertical edges)->sketch-on-top-face->pocket, then edit upstream.
// Drives materializr core the same way the app does (ExtrudeController/EdgeOpController commit paths
// + Application::cascadeFromSketchEdit). Out-of-tree; links libmaterializr_core.a.
#include "core/Document.h"
#include "core/History.h"
#include "modeling/Sketch.h"
#include "modeling/ExtrudeOp.h"
#include "modeling/FilletOp.h"
#include "modeling/ChamferOp.h"
#include "modeling/SketchSolver.h"
#include <BRepAdaptor_Curve.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRepBndLib.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepClass3d_SolidClassifier.hxx>
#include <BRepGProp.hxx>
#include <Bnd_Box.hxx>
#include <GProp_GProps.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <gp_Ax3.hxx>
#include <gp_Pln.hxx>
#include <cmath>
#include <cstdlib>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>
using namespace materializr;

static const double H = 30, R = 3, POCKET_R = 4, POCKET_D = 5, HOLE_R = 3;

struct M {
    Document doc; History hist;
    int s1 = -1, s2 = -1, bid = -1;
    bool chamferOk = true; std::string buildErr;
};

static double vol(const TopoDS_Shape& s) { if (s.IsNull()) return -1; GProp_GProps g; BRepGProp::VolumeProperties(s, g); return g.Mass(); }
static double area(const TopoDS_Shape& s) { GProp_GProps g; BRepGProp::SurfaceProperties(s, g); return g.Mass(); }
static int topBody(Document& d) { int b = -1; double bv = -1; for (int id : d.getAllBodyIds()) { double v = vol(d.getBody(id)); if (v > bv) { bv = v; b = id; } } return b; }
static int cnt(const TopoDS_Shape& s, TopAbs_ShapeEnum t) { int n = 0; for (TopExp_Explorer e(s, t); e.More(); e.Next()) ++n; return n; }

// The user taps a point inside the region they want; pick the SMALLEST region containing it (sketch-on-face sketches
// also carry the host face's outline as a region, which is not what the user tapped for a hole/circle).
static TopoDS_Face regionAt(const Sketch& sk, float x, float y) {
    TopoDS_Face best; double ba = 1e30;
    for (auto& r : sk.buildRegions()) { if (!sk.isPointInRegion(r, glm::vec2(x, y))) continue; double a = area(r.face); if (a < ba) { ba = a; best = r.face; } }
    return best;
}
static void dbg(M& m, const char* what) {
    if (!getenv("MZ_DBG")) return;
    TopoDS_Shape s = m.doc.getBody(topBody(m.doc)); Bnd_Box b; BRepBndLib::Add(s, b); double x0,y0,z0,x1,y1,z1; b.Get(x0,y0,z0,x1,y1,z1);
    std::printf("  [dbg] after %s: bodies=%zu vol=%.3f bbox[%.2f..%.2f, %.2f..%.2f, %.2f..%.2f] faces=%d\n", what, m.doc.getAllBodyIds().size(), vol(s), x0,x1,y0,y1,z0,z1, cnt(s, TopAbs_FACE));
}
static void dumpFaces(const TopoDS_Shape& s) {
    for (TopExp_Explorer ex(s, TopAbs_FACE); ex.More(); ex.Next()) {
        const TopoDS_Face& f = TopoDS::Face(ex.Current()); BRepAdaptor_Surface sf(f); Bnd_Box b; BRepBndLib::Add(f, b); double x0,y0,z0,x1,y1,z1; b.Get(x0,y0,z0,x1,y1,z1);
        std::printf("      face type=%d area=%.2f orient=%d bbox[%.1f..%.1f,%.1f..%.1f,%.1f..%.1f]\n",(int)sf.GetType(),area(f),(int)f.Orientation(),x0,x1,y0,y1,z0,z1);
    }
}
static std::unique_ptr<M> build(double W, double T, bool chamfer, bool hole3FromStart) {
    auto m = std::make_unique<M>();
    Document& doc = m->doc; History& hist = m->hist;
    // S1
    auto s1 = std::make_shared<Sketch>();
    s1->setPlane(gp_Pln(gp_Ax3(gp_Pnt(0, 0, 0), gp_Dir(0, 0, 1), gp_Dir(1, 0, 0))));
    s1->addRectangle(glm::vec2(0, 0), glm::vec2((float)W, (float)H));
    if (hole3FromStart) { int c = s1->addPoint(glm::vec2(30, 15)); s1->addCircle(c, HOLE_R); }
    m->s1 = doc.addSketch(s1, "S1");
    auto e1 = std::make_unique<ExtrudeOp>();
    e1->setProfile(regionAt(*s1, 5, 5)); e1->setDistance(T); e1->setMode(ExtrudeMode::NewBody); e1->setSketchSource(m->s1);
    ExtrudeOp* e1p = e1.get();
    if (!m->hist.pushOperation(std::move(e1), doc)) { m->buildErr = "pad failed"; return m; }
    m->bid = e1p->createdBodyId(); dbg(*m, "pad");

    // F1: pick the two vertical edges at x=W (corners (W,0) and (W,H)), as a user pick yields TopoDS_Edges of the live body.
    std::vector<TopoDS_Edge> picks;
    for (TopExp_Explorer ex(doc.getBody(m->bid), TopAbs_EDGE); ex.More(); ex.Next()) {
        TopoDS_Edge e = TopoDS::Edge(ex.Current());
        BRepAdaptor_Curve c(e); if (c.GetType() != GeomAbs_Line) continue;
        gp_Pnt a = c.Value(c.FirstParameter()), b = c.Value(c.LastParameter());
        if (std::abs(a.X() - W) < 1e-6 && std::abs(b.X() - W) < 1e-6 && std::abs(a.Y() - b.Y()) < 1e-6 && std::abs(std::abs(a.Z() - b.Z()) - T) < 1e-6
            && (std::abs(a.Y()) < 1e-6 || std::abs(a.Y() - H) < 1e-6)) { bool dup=false; for (auto& q: picks) if (q.IsSame(e)) dup=true; if(!dup) picks.push_back(e); }
    }
    if (picks.size() != 2) { m->buildErr = "fillet picks=" + std::to_string(picks.size()); return m; }
    if (getenv("MZ_NOFILLET")) return m;
    auto f = std::make_unique<FilletOp>();
    f->setBody(m->bid); f->setEdges(picks); f->setRadius(R); f->setSourceSketch(m->s1);
    if (!hist.pushOperation(std::move(f), doc)) { m->buildErr = "fillet failed"; return m; }
    dbg(*m, "fillet");

    if (getenv("MZ_NOPOCKET")) return m;
    // S2 on top face z=T, sourceBody/sourceFace set like a sketch-on-face session.
    auto s2 = std::make_shared<Sketch>();
    s2->setPlane(gp_Pln(gp_Ax3(gp_Pnt(0, 0, T), gp_Dir(0, 0, 1), gp_Dir(1, 0, 0))));
    s2->setSourceBody(m->bid);
    for (TopExp_Explorer ex(doc.getBody(m->bid), TopAbs_FACE); ex.More(); ex.Next()) {
        BRepAdaptor_Surface s(TopoDS::Face(ex.Current()));
        if (s.GetType() == GeomAbs_Plane && std::abs(s.Plane().Axis().Direction().Z()) > 0.999 && std::abs(s.Plane().Location().Z() - T) < 1e-6)
            { s2->setSourceFace(TopoDS::Face(ex.Current())); break; }
    }
    int c2 = s2->addPoint(glm::vec2(10, 15)); s2->addCircle(c2, POCKET_R);
    m->s2 = doc.addSketch(s2, "S2");
    auto e2 = std::make_unique<ExtrudeOp>();
    e2->setProfile(regionAt(*s2, 10, 15)); e2->setDistance(-POCKET_D); e2->setMode(ExtrudeMode::Subtract); e2->setTargetBody(m->bid); e2->setSketchSource(m->s2);
    if (!hist.pushOperation(std::move(e2), doc)) { m->buildErr = "pocket failed"; return m; }
    dbg(*m, "pocket"); if (getenv("MZ_DBG2")) dumpFaces(m->doc.getBody(m->bid));

    if (chamfer) {   // chamfer d=1 on the top edge y=0 (x 0..W-R) that runs into the fillet
        TopoDS_Edge ce;
        for (TopExp_Explorer ex(doc.getBody(m->bid), TopAbs_EDGE); ex.More(); ex.Next()) {
            TopoDS_Edge e = TopoDS::Edge(ex.Current());
            BRepAdaptor_Curve c(e); if (c.GetType() != GeomAbs_Line) continue;
            gp_Pnt a = c.Value(c.FirstParameter()), b = c.Value(c.LastParameter());
            if (std::abs(a.Y()) < 1e-6 && std::abs(b.Y()) < 1e-6 && std::abs(a.Z() - T) < 1e-6 && std::abs(b.Z() - T) < 1e-6) { ce = e; break; }
        }
        if (ce.IsNull()) { m->chamferOk = false; m->buildErr = "chamfer edge not found"; return m; }
        auto ch = std::make_unique<ChamferOp>();
        ch->setBody(m->bid); ch->setEdges({ce}); ch->setDistance(1.0); ch->setSourceSketch(m->s1);
        if (!hist.pushOperation(std::move(ch), doc)) { m->chamferOk = false; m->buildErr = "chamfer push failed"; }
    }
    return m;
}

// Application::cascadeFromSketchEdit, headless.
struct CascadeResult { bool ok; int disabled; int failStep; int earliest; };
static CascadeResult cascade(M& m, int sid) {
    std::printf("  [step] cascade(sid=%d) begin\n", sid);
    Document& doc = m.doc; History& hist = m.hist;
    int earliest = -1;
    for (int i = 0; i < hist.stepCount(); ++i) {
        Operation* op = const_cast<Operation*>(hist.getStep(i));
        if (!op || !op->isEnabled()) continue;
        if (auto* e = dynamic_cast<ExtrudeOp*>(op)) {
            if (e->getSketchId() != sid) continue;
            if (e->rebuildProfileFromSketch(doc) && earliest < 0) earliest = i;
        }
    }
    std::printf("  [step] earliest=%d, editStep...\n", earliest);
    if (earliest < 0) return {false, 0, -1, -1};
    if (auto sk = doc.getSketch(sid)) doc.setCascadeSketchOverride(sid, std::make_shared<Sketch>(*sk));
    bool ok = hist.editStep(earliest, doc, true);
    std::printf("  [step] editStep -> %d\n", (int)ok);
    std::vector<int> dis;
    while (!ok && hist.lastEditFailStep() >= 0 && dis.size() < 8) {
        int bad = hist.lastEditFailStep(); if (!hist.getStep(bad)) break;
        hist.setStepEnabled(bad, false, doc); dis.push_back(bad);
        ok = hist.editStep(earliest, doc, true);
    }
    int failStep = hist.lastEditFailStep();
    if (!ok && !dis.empty()) { for (int i : dis) hist.setStepEnabled(i, true, doc); dis.clear(); }
    doc.clearCascadeSketchOverrides();
    return {ok, (int)dis.size(), failStep, earliest};
}

struct Expect { double W, T; bool hole3; bool chamferRef; double refVol; };
static double analytic(double W, double T, bool hole3) {
    double v = W * H * T - 2 * (R * R - M_PI * R * R / 4) * T - M_PI * POCKET_R * POCKET_R * POCKET_D;
    if (hole3) v -= M_PI * HOLE_R * HOLE_R * T;
    return v;
}
static bool inAt(const TopoDS_Shape& s, double x, double y, double z) { BRepClass3d_SolidClassifier c(s, gp_Pnt(x, y, z), 1e-7); return c.State() == TopAbs_IN; }

static int g_fail = 0;
static void check(const char* what, bool ok, const char* detail = "") { std::printf("    [%s] %s %s\n", ok ? "ok" : "FAIL", what, detail); if (!ok) ++g_fail; }

// returns true when everything passed
static bool analyze(const char* tag, M& m, const CascadeResult* cr, double W, double T, bool hole3, bool chamfer, double refVol) {
    g_fail = 0;
    std::printf("== %s\n", tag);
    if (cr) std::printf("    cascade: ok=%d disabledSteps=%d lastFailStep=%d earliest=%d replayFailure=%d bodies=%zu\n", cr->ok, cr->disabled, cr->failStep, cr->earliest, m.hist.lastReplayFailure(), m.doc.getAllBodyIds().size());
    if (cr) check("history replayed with no failed/disabled step", cr->ok && cr->disabled == 0 && m.hist.lastReplayFailure() < 0);
    int b = topBody(m.doc); TopoDS_Shape s = m.doc.getBody(b);
    char buf[200];
    bool valid = BRepCheck_Analyzer(s).IsValid();
    std::snprintf(buf, sizeof buf, "(solids=%d shells=%d)", cnt(s, TopAbs_SOLID), cnt(s, TopAbs_SHELL));
    check("valid single solid, single shell", valid && cnt(s, TopAbs_SOLID) == 1 && cnt(s, TopAbs_SHELL) == 1, buf);
    double v = vol(s);
    if (!chamfer) {
        double a = analytic(W, T, hole3);
        std::snprintf(buf, sizeof buf, "got %.3f analytic %.3f err %.4f%%", v, a, 100 * std::abs(v - a) / a);
        check("volume within 0.1% of analytic", std::abs(v - a) / a < 1e-3, buf);
    }
    if (refVol > 0) { std::snprintf(buf, sizeof buf, "got %.3f fresh-build %.3f err %.4f%%", v, refVol, 100 * std::abs(v - refVol) / refVol); check("volume matches fresh build of edited params", std::abs(v - refVol) / refVol < 1e-3, buf); }
    // fillets
    bool f1 = false, f2 = false; std::string cyls;
    for (TopExp_Explorer ex(s, TopAbs_FACE); ex.More(); ex.Next()) {
        BRepAdaptor_Surface sf(TopoDS::Face(ex.Current()));
        if (sf.GetType() != GeomAbs_Cylinder) continue;
        gp_Cylinder c = sf.Cylinder(); gp_Pnt l = c.Location();
        if (std::abs(std::abs(c.Axis().Direction().Z()) - 1) > 1e-6) continue;
        char t[80]; std::snprintf(t, sizeof t, "[r%.2f@(%.2f,%.2f)]", c.Radius(), l.X(), l.Y()); cyls += t;
        if (std::abs(c.Radius() - R) < 1e-3 && std::abs(l.X() - (W - R)) < 1e-3) { if (std::abs(l.Y() - R) < 1e-3) f1 = true; if (std::abs(l.Y() - (H - R)) < 1e-3) f2 = true; }
    }
    check("fillets: r3 vertical cyl faces at x=W-3, y=3 and y=27", f1 && f2, cyls.c_str());
    // pocket
    bool pk = !inAt(s, 10, 15, T - POCKET_D + 0.1) && inAt(s, 10, 15, T - POCKET_D - 0.1) && !inAt(s, 10, 15, T - 0.1);
    std::snprintf(buf, sizeof buf, "top-open=%d floor@T-5 air-above=%d solid-below=%d", !inAt(s, 10, 15, T - 0.1), !inAt(s, 10, 15, T - POCKET_D + 0.1), inAt(s, 10, 15, T - POCKET_D - 0.1));
    check("pocket: r4 open at top, floor at z=T-5", pk, buf);
    if (hole3) check("through hole d6 at (30,15) open full height", !inAt(s, 30, 15, 0.1) && !inAt(s, 30, 15, T / 2) && !inAt(s, 30, 15, T - 0.1));
    return g_fail == 0;
}

int main(int argc, char** argv) {
    setvbuf(stdout, nullptr, _IONBF, 0); std::string only = argc > 1 ? argv[1] : "";
    auto want = [&](const char* n) { return only.empty() || only == n; };
    // Baseline
    {
        auto m = build(40, 10, false, false);
        std::printf("BASE build err='%s'\n", m->buildErr.c_str());
        if (m->buildErr.empty()) analyze("BASE W40 T10", *m, nullptr, 40, 10, false, false, -1);
    }
    if (want("E1")) {
        auto m = build(40, 10, false, false);
        if (!m->buildErr.empty()) { std::printf("E1 SKIPPED: baseline build failed: %s\n", m->buildErr.c_str()); } else {
        auto ref = build(60, 10, false, false);
        auto sk = m->doc.getSketch(m->s1);
        for (auto& p : std::vector<SketchPoint>(sk->getPoints())) if (std::abs(p.pos.x - 40) < 1e-6) sk->movePoint(p.id, glm::vec2(60, p.pos.y));
        auto cr = cascade(*m, m->s1);
        analyze("E1 S1 width 40->60", *m, &cr, 60, 10, false, false, ref->buildErr.empty() ? vol(ref->doc.getBody(topBody(ref->doc))) : -1);
    } }
    if (want("E1b")) {   // same as E1 but through real driving dimensions + solver (how a user edits a dimension)
        auto m = build(40, 10, false, false);
        if (!m->buildErr.empty()) { std::printf("E1b SKIPPED: %s\n", m->buildErr.c_str()); } else {
        auto ref = build(60, 10, false, false);
        auto sk = m->doc.getSketch(m->s1);
        auto pAt = [&](float x, float y) { for (auto& p : sk->getPoints()) if (std::abs(p.pos.x - x) < 1e-4 && std::abs(p.pos.y - y) < 1e-4) return p.id; return -1; };
        int did = -1; for (auto& c : sk->getConstraints()) if (c.type == ConstraintType::Distance && std::abs(c.value - 40) < 1e-6) did = c.id;   // rectangle tool's own width dimension
        { int p00 = pAt(0, 0); Constraint fx{}; fx.type = ConstraintType::Fixed; fx.entityA = p00; fx.value = 0; fx.valueY = 0; sk->addConstraint(fx); }   // user pins the origin corner (rect tool leaves it floating)
        std::printf("E1b setup: points=%d lines=%zu constraints=%zu\n", sk->pointCount(), sk->getLines().size(), sk->getConstraints().size());
        for (auto& c : sk->getConstraints()) std::printf("   c id=%d type=%d A=%d B=%d val=%.2f\n", c.id, (int)c.type, c.entityA, c.entityB, c.value);
        SketchSolver solver; bool s0 = solver.solve(*sk);
        for (auto& c : sk->getMutableConstraints()) if (c.id == did) c.value = 60;
        bool s1ok = solver.solve(*sk);
        int extra = 0; while (!s1ok && extra < 40) { s1ok = solver.solve(*sk); ++extra; }   // app re-solves per frame/drag
        std::printf("E1b solver: default-iterations solve calls needed=%d\n", 1 + extra);
        double maxx = 0; for (auto& p : sk->getPoints()) maxx = std::max<double>(maxx, p.pos.x);
        std::printf("E1b solver: initial=%d after-edit=%d state=%d dof=%d maxX=%.3f (expect 60)\n", (int)s0, (int)s1ok, (int)solver.getState(), solver.degreesOfFreedom(), maxx);
        auto cr = cascade(*m, m->s1);
        analyze("E1b S1 width 40->60 via Distance dimension + solver", *m, &cr, 60, 10, false, false, ref->buildErr.empty() ? vol(ref->doc.getBody(topBody(ref->doc))) : -1);
    } }
    if (want("E2")) {
        auto m = build(40, 10, false, false);
        if (!m->buildErr.empty()) { std::printf("E2 SKIPPED: baseline build failed: %s\n", m->buildErr.c_str()); } else {
        auto ref = build(40, 20, false, false);
        ExtrudeOp* e0 = dynamic_cast<ExtrudeOp*>(const_cast<Operation*>(m->hist.getStep(0)));
        e0->setDistance(20);
        bool ok = m->hist.editStep(0, m->doc, true);
        CascadeResult cr{ok, 0, m->hist.lastEditFailStep(), 0};
        analyze("E2 pad length 10->20 (edit step 0, sketch S2 untouched)", *m, &cr, 40, 20, false, false, ref->buildErr.empty() ? vol(ref->doc.getBody(topBody(ref->doc))) : -1);
        // E2b: manual workaround diagnostic - user re-places S2 on the new top face, then S2 edit cascades.
        auto s2 = m->doc.getSketch(m->s2);
        s2->setPlane(gp_Pln(gp_Ax3(gp_Pnt(0, 0, 20), gp_Dir(0, 0, 1), gp_Dir(1, 0, 0))));
        auto cr2 = cascade(*m, m->s2);
        analyze("E2b (diagnostic) after manually moving S2 plane to z=20 + cascade", *m, &cr2, 40, 20, false, false, -1);
    } }
    if (want("E3")) {
        auto m = build(40, 10, false, false);
        if (!m->buildErr.empty()) { std::printf("E3 SKIPPED: baseline build failed: %s\n", m->buildErr.c_str()); } else {
        auto ref = build(40, 10, false, true);
        auto sk = m->doc.getSketch(m->s1);
        int c = sk->addPoint(glm::vec2(30, 15)); sk->addCircle(c, HOLE_R);
        auto cr = cascade(*m, m->s1);
        analyze("E3 add d6 circle at (30,15) to S1", *m, &cr, 40, 10, true, false, ref->buildErr.empty() ? vol(ref->doc.getBody(topBody(ref->doc))) : -1);
    } }
    if (want("E4")) {
        auto m = build(40, 10, true, false);
        std::printf("E4 pre-edit build err='%s' chamferOk=%d\n", m->buildErr.c_str(), (int)m->chamferOk);
        if (m->chamferOk && m->buildErr.empty()) {
            auto ref = build(60, 10, true, false);
            std::printf("E4 fresh-build reference W60 chamfer err='%s'\n", ref->buildErr.c_str());
            double before = vol(m->doc.getBody(topBody(m->doc)));
            std::printf("E4 pre-edit volume %.3f\n", before);
            auto sk = m->doc.getSketch(m->s1);
            for (auto& p : std::vector<SketchPoint>(sk->getPoints())) if (std::abs(p.pos.x - 40) < 1e-6) sk->movePoint(p.id, glm::vec2(60, p.pos.y));
            auto cr = cascade(*m, m->s1);
            analyze("E4 chamfer next to fillet, then S1 width 40->60", *m, &cr, 60, 10, false, true, ref->buildErr.empty() ? vol(ref->doc.getBody(topBody(ref->doc))) : -1);
        }
    }
    return 0;
}
