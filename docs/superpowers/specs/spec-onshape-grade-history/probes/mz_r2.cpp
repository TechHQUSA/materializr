// ROUND 2 torture test (H1..H7) for Materializr. Out-of-tree; links libmaterializr_core.a.
// Headless copy of the app's commit/cascade/save/load paths (Application::cascadeFromSketchEdit,
// captureProjectHistory, rebuildHistoryFromProject, ensureSketchSourceFace, enterSketchOnFace plane logic).
#include "core/Document.h"
#include "core/History.h"
#include "io/ProjectIO.h"
#include "modeling/Sketch.h"
#include "modeling/SketchPlaneAxis.h"
#include "modeling/ExtrudeOp.h"
#include "modeling/FilletOp.h"
#include "modeling/ChamferOp.h"
#include "modeling/ReplayOp.h"
#include "modeling/OperationFactory.h"
#include <BRepAdaptor_Curve.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRepBndLib.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepClass3d_SolidClassifier.hxx>
#include <BRepGProp.hxx>
#include <BRepTools.hxx>
#include <BRep_Tool.hxx>
#include <Bnd_Box.hxx>
#include <GProp_GProps.hxx>
#include <Geom_Plane.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <gp_Ax3.hxx>
#include <gp_Pln.hxx>
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <memory>
#include <string>
#include <vector>
using namespace materializr;

// Headless copy of materializr::refreshAllEdgeOpFaces (src/app/EdgeOpController.cpp; that TU is UI-bound, not in the core lib).
static void refreshAllEdgeOpFacesLocal(History& hist, Document& doc) {
    for (int i = 0; i < hist.stepCount(); ++i) {
        const Operation* op = hist.getStep(i);
        if (!op || !op->isEnabled()) continue;
        auto* f = const_cast<FilletOp*>(dynamic_cast<const FilletOp*>(op));
        auto* c = const_cast<ChamferOp*>(dynamic_cast<const ChamferOp*>(op));
        if (!f && !c) continue;
        const int bodyId = f ? f->getBodyId() : c->getBodyId();
        auto refresh = [&](const TopoDS_Shape& s, int id) { if (f) f->refreshGeneratedFaces(s, doc.bodyFaceIds(id)); else c->refreshGeneratedFaces(s, doc.bodyFaceIds(id)); };
        TopoDS_Shape own; try { own = doc.getBody(bodyId); } catch (...) {}
        if (!own.IsNull()) { try { refresh(own, bodyId); } catch (...) {} }
        else for (int b : doc.getAllBodyIds()) { try { TopoDS_Shape bs = doc.getBody(b); if (!bs.IsNull()) refresh(bs, b); } catch (...) {} }
    }
}

static const double POCKET_R = 4, POCKET_D = 5;

struct P { double W = 40, T = 10, H = 30, R = 3; bool notch = false, boss = false, fillet = true, faithful = true; };

struct M {
    Document doc; History hist;
    int s1 = -1, s2 = -1, s3 = -1, bid = -1;
    std::string buildErr;
    P p;
};

static double vol(const TopoDS_Shape& s) { if (s.IsNull()) return -1; GProp_GProps g; BRepGProp::VolumeProperties(s, g); return g.Mass(); }
static double area(const TopoDS_Shape& s) { GProp_GProps g; BRepGProp::SurfaceProperties(s, g); return g.Mass(); }
static int topBody(Document& d) { int b = -1; double bv = -1; for (int id : d.getAllBodyIds()) { double v = vol(d.getBody(id)); if (v > bv) { bv = v; b = id; } } return b; }
static int cnt(const TopoDS_Shape& s, TopAbs_ShapeEnum t) { int n = 0; for (TopExp_Explorer e(s, t); e.More(); e.Next()) ++n; return n; }
static bool inAt(const TopoDS_Shape& s, double x, double y, double z) { BRepClass3d_SolidClassifier c(s, gp_Pnt(x, y, z), 1e-7); return c.State() == TopAbs_IN; }
static double nowMs() { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

static TopoDS_Face regionAt(const Sketch& sk, float x, float y) {
    TopoDS_Face best; double ba = 1e30;
    for (auto& r : sk.buildRegions()) { if (!sk.isPointInRegion(r, glm::vec2(x, y))) continue; double a = area(r.face); if (a < ba) { ba = a; best = r.face; } }
    return best;
}

// Mirrors Application::enterSketchOnFace's plane derivation (Geom_Plane surface, REVERSED flip, solid-classifier flip, sketchPlaneXDirection).
static gp_Pln planeFromPickedFace(const TopoDS_Face& face, const TopoDS_Shape& body) {
    gp_Pln pln = Handle(Geom_Plane)::DownCast(BRep_Tool::Surface(face))->Pln();
    { const gp_Ax3& cur = pln.Position(); gp_Dir x = materializr::sketchPlaneXDirection(face, cur.Direction(), cur.XDirection()); pln = gp_Pln(gp_Ax3(cur.Location(), cur.Direction(), x)); }
    if (face.Orientation() == TopAbs_REVERSED) { gp_Ax3 ax = pln.Position(); ax.ZReverse(); pln = gp_Pln(ax); }
    Bnd_Box bb; BRepBndLib::Add(face, bb); double x0, y0, z0, x1, y1, z1; bb.Get(x0, y0, z0, x1, y1, z1);
    gp_Pnt c((x0 + x1) / 2, (y0 + y1) / 2, (z0 + z1) / 2); gp_Dir nd = pln.Position().Direction();
    BRepClass3d_SolidClassifier f(body, gp_Pnt(c.X() + nd.X(), c.Y() + nd.Y(), c.Z() + nd.Z()), 1e-6), b(body, gp_Pnt(c.X() - nd.X(), c.Y() - nd.Y(), c.Z() - nd.Z()), 1e-6);
    if (f.State() == TopAbs_IN && b.State() != TopAbs_IN) { gp_Ax3 ax = pln.Position(); ax.ZReverse(); pln = gp_Pln(ax); }
    return pln;
}
static glm::vec2 toLocal(const gp_Pln& pl, double x, double y, double z) {
    gp_Vec v(pl.Location(), gp_Pnt(x, y, z)); return glm::vec2((float)v.Dot(gp_Vec(pl.Position().XDirection())), (float)v.Dot(gp_Vec(pl.Position().YDirection())));
}

static std::unique_ptr<M> build(const P& p) {
    auto m = std::make_unique<M>(); m->p = p;
    Document& doc = m->doc; History& hist = m->hist;
    const double W = p.W, T = p.T, H = p.H;
    auto s1 = std::make_shared<Sketch>();
    s1->setPlane(gp_Pln(gp_Ax3(gp_Pnt(0, 0, 0), gp_Dir(0, 0, 1), gp_Dir(1, 0, 0))));
    if (!p.notch) s1->addRectangle(glm::vec2(0, 0), glm::vec2((float)W, (float)H));
    else {
        glm::vec2 q[8] = {{0, 0}, {(float)W, 0}, {(float)W, (float)H}, {25, (float)H}, {25, (float)H - 5}, {15, (float)H - 5}, {15, (float)H}, {0, (float)H}};
        int id[8]; for (int i = 0; i < 8; ++i) id[i] = s1->addPoint(q[i]);
        for (int i = 0; i < 8; ++i) s1->addLine(id[i], id[(i + 1) % 8]);
    }
    m->s1 = doc.addSketch(s1, "S1");
    auto e1 = std::make_unique<ExtrudeOp>();
    e1->setProfile(regionAt(*s1, 5, 5)); e1->setDistance(T); e1->setMode(ExtrudeMode::NewBody); e1->setSketchSource(m->s1);
    ExtrudeOp* e1p = e1.get();
    if (!hist.pushOperation(std::move(e1), doc)) { m->buildErr = "pad failed"; return m; }
    m->bid = e1p->createdBodyId();

    if (p.boss) {
        auto s3 = std::make_shared<Sketch>();
        s3->setPlane(gp_Pln(gp_Ax3(gp_Pnt(0, 0, T), gp_Dir(0, 0, 1), gp_Dir(1, 0, 0))));
        s3->addRectangle(glm::vec2(25, 10), glm::vec2(35, 20));
        m->s3 = doc.addSketch(s3, "S3");
        auto e3 = std::make_unique<ExtrudeOp>();
        e3->setProfile(regionAt(*s3, 30, 15)); e3->setDistance(4); e3->setMode(ExtrudeMode::Union); e3->setTargetBody(m->bid); e3->setSketchSource(m->s3);
        if (!hist.pushOperation(std::move(e3), doc)) { m->buildErr = "boss failed"; return m; }
    }

    if (p.fillet) {
        std::vector<TopoDS_Edge> picks;
        for (TopExp_Explorer ex(doc.getBody(m->bid), TopAbs_EDGE); ex.More(); ex.Next()) {
            TopoDS_Edge e = TopoDS::Edge(ex.Current()); BRepAdaptor_Curve c(e); if (c.GetType() != GeomAbs_Line) continue;
            gp_Pnt a = c.Value(c.FirstParameter()), b = c.Value(c.LastParameter());
            if (std::abs(a.X() - W) < 1e-6 && std::abs(b.X() - W) < 1e-6 && std::abs(a.Y() - b.Y()) < 1e-6 && std::abs(std::abs(a.Z() - b.Z()) - T) < 1e-6 && (std::abs(a.Y()) < 1e-6 || std::abs(a.Y() - H) < 1e-6))
                { bool dup = false; for (auto& q : picks) if (q.IsSame(e)) dup = true; if (!dup) picks.push_back(e); }
        }
        if (picks.size() != 2) { m->buildErr = "fillet picks=" + std::to_string(picks.size()); return m; }
        auto f = std::make_unique<FilletOp>(); f->setBody(m->bid); f->setEdges(picks); f->setRadius(p.R); f->setSourceSketch(m->s1);
        if (!hist.pushOperation(std::move(f), doc)) { m->buildErr = "fillet failed"; return m; }
    }

    auto s2 = std::make_shared<Sketch>();
    const TopoDS_Shape body = doc.getBody(m->bid);
    TopoDS_Face top;
    for (TopExp_Explorer ex(body, TopAbs_FACE); ex.More(); ex.Next()) {
        BRepAdaptor_Surface s(TopoDS::Face(ex.Current()));
        if (s.GetType() == GeomAbs_Plane && std::abs(s.Plane().Axis().Direction().Z()) > 0.999 && std::abs(s.Plane().Location().Z() - T) < 1e-6) {
            // the ORIGINAL top face (largest), not the boss top (also z=T+4 so excluded) - pick by z only
            top = TopoDS::Face(ex.Current()); break;
        }
    }
    if (top.IsNull()) { m->buildErr = "no top face"; return m; }
    gp_Pln pl = p.faithful ? planeFromPickedFace(top, body) : gp_Pln(gp_Ax3(gp_Pnt(0, 0, T), gp_Dir(0, 0, 1), gp_Dir(1, 0, 0)));
    s2->setPlane(pl); s2->setSourceBody(m->bid); s2->setSourceFace(top);
    glm::vec2 lc = toLocal(pl, 10, 15, T);
    int c2 = s2->addPoint(lc); s2->addCircle(c2, POCKET_R);
    m->s2 = doc.addSketch(s2, "S2");
    auto e2 = std::make_unique<ExtrudeOp>();
    e2->setProfile(regionAt(*s2, lc.x, lc.y)); e2->setDistance(-POCKET_D); e2->setMode(ExtrudeMode::Subtract); e2->setTargetBody(m->bid); e2->setSketchSource(m->s2);
    if (!hist.pushOperation(std::move(e2), doc)) { m->buildErr = "pocket failed"; return m; }
    return m;
}

struct CascadeResult { bool ok; int disabled; int failStep; int earliest; };
static CascadeResult cascade(M& m, int sid) {
    Document& doc = m.doc; History& hist = m.hist; int earliest = -1;
    for (int i = 0; i < hist.stepCount(); ++i) {
        Operation* op = const_cast<Operation*>(hist.getStep(i));
        if (!op || !op->isEnabled()) continue;
        if (auto* e = dynamic_cast<ExtrudeOp*>(op)) { if (e->getSketchId() != sid) continue; if (e->rebuildProfileFromSketch(doc) && earliest < 0) earliest = i; }
    }
    if (earliest < 0) return {false, 0, -1, -1};
    if (auto sk = doc.getSketch(sid)) doc.setCascadeSketchOverride(sid, std::make_shared<Sketch>(*sk));
    bool ok = hist.editStep(earliest, doc, true);
    std::vector<int> dis;
    while (!ok && hist.lastEditFailStep() >= 0 && dis.size() < 8) {
        int bad = hist.lastEditFailStep(); if (!hist.getStep(bad)) break;
        hist.setStepEnabled(bad, false, doc); dis.push_back(bad); ok = hist.editStep(earliest, doc, true);
    }
    int failStep = hist.lastEditFailStep();
    if (!ok && !dis.empty()) { for (int i : dis) hist.setStepEnabled(i, true, doc); dis.clear(); }
    doc.clearCascadeSketchOverrides();
    return {ok, (int)dis.size(), failStep, earliest};
}

// ---- persistence: headless copies of Application::captureProjectHistory / rebuildHistoryFromProject / ensureSketchSourceFace ----
static ProjectHistory captureHist(M& m) {
    ProjectHistory h; int n = m.hist.currentStep() + 1; if (n <= 0) return h;
    std::map<int, TopoDS_Shape> cur; for (int id : m.doc.getAllBodyIds()) cur[id] = m.doc.getBody(id);
    std::vector<ProjectHistoryStep> steps(n);
    for (int i = n - 1; i >= 0; --i) {
        const Operation* op = m.hist.getStep(i); if (!op) continue;
        steps[i].typeId = op->typeId(); steps[i].name = op->name(); steps[i].description = op->description(); steps[i].enabled = op->isEnabled();
        steps[i].params = op->serializeParams();
        steps[i].timestampUnix = std::chrono::duration_cast<std::chrono::seconds>(op->timestamp().time_since_epoch()).count();
        if (!op->isEnabled()) continue;
        OperationDiff d = op->captureDiff();
        for (const auto& [id, before] : d.modifiedBefore) { auto it = cur.find(id); if (it != cur.end()) steps[i].changed.push_back({id, it->second}); cur[id] = before; }
        for (int id : d.created) { auto it = cur.find(id); if (it != cur.end()) steps[i].changed.push_back({id, it->second}); cur.erase(id); }
        for (const auto& [id, before] : d.deletedBefore) { steps[i].deleted.push_back(id); cur[id] = before; }
    }
    h.present = true; for (const auto& [id, s] : cur) h.initialState.push_back({id, s}); h.steps = std::move(steps); return h;
}
static void rebuildHist(M& m, const ProjectHistory& hist, int& baked) {
    baked = 0; m.hist.clear(); if (!hist.present) return;
    std::map<int, TopoDS_Shape> running; for (const auto& [id, s] : hist.initialState) running[id] = s;
    auto toVec = [](const std::map<int, TopoDS_Shape>& mm) { ReplayOp::BodyState v; for (const auto& [id, s] : mm) v.push_back({id, s}); return v; };
    for (const auto& st : hist.steps) {
        ReplayOp::BodyState before = toVec(running);
        Operation::ReloadState reload;
        for (const auto& [id, shape] : st.changed) {
            if (running.find(id) == running.end()) { reload.created.push_back(id); reload.createdAfter.push_back({id, shape}); }
            else { reload.modifiedBefore.push_back({id, running[id]}); reload.modifiedAfter.push_back({id, shape}); }
        }
        for (int id : st.deleted) { auto it = running.find(id); if (it != running.end()) reload.deletedBefore.push_back({id, it->second}); }
        for (const auto& [id, shape] : st.changed) running[id] = shape;
        for (int id : st.deleted) running.erase(id);
        ReplayOp::BodyState after = toVec(running);
        std::unique_ptr<Operation> op;
        if (!st.params.empty()) {
            auto cand = OperationFactory::create(st.typeId);
            if (cand && cand->deserializeParams(st.params) && cand->rehydrateFromReload(reload, m.doc)) op = std::move(cand);
        }
        if (!op) { ++baked; op = std::make_unique<ReplayOp>(st.typeId, st.name, st.description, std::move(before), std::move(after)); if (!st.params.empty()) static_cast<ReplayOp*>(op.get())->setStoredParams(st.params); }
        op->setEnabled(st.enabled);
        m.hist.pushExecuted(std::move(op), m.doc);
    }
    refreshAllEdgeOpFacesLocal(m.hist, m.doc);
}
static void ensureSourceFace(Document& d, int sid) {
    auto sk = d.getSketch(sid); if (!sk || !sk->getSourceFace().IsNull() || sk->isDetachedFromBody()) return;
    int bid = sk->getSourceBody(); if (bid < 0) return;
    TopoDS_Shape body = d.getBody(bid); if (body.IsNull()) return;
    gp_Pnt sO = sk->getPlane().Location(); gp_Dir sN = sk->getPlane().Axis().Direction();
    auto pass = [&](bool holes) -> TopoDS_Face {
        for (TopExp_Explorer ex(body, TopAbs_FACE); ex.More(); ex.Next()) {
            TopoDS_Face f = TopoDS::Face(ex.Current()); Handle(Geom_Plane) g = Handle(Geom_Plane)::DownCast(BRep_Tool::Surface(f)); if (g.IsNull()) continue;
            gp_Pln fp = g->Pln(); if (std::abs(sN.Dot(fp.Axis().Direction())) < 0.9999) continue;
            if (std::abs(gp_Vec(fp.Location(), sO).Dot(gp_Vec(fp.Axis().Direction()))) > 0.05) continue;
            if (holes) { int w = 0; for (TopExp_Explorer we(f, TopAbs_WIRE); we.More(); we.Next()) ++w; if (w < 2) continue; }
            return f;
        }
        return TopoDS_Face();
    };
    TopoDS_Face f = pass(true); if (f.IsNull()) f = pass(false); if (!f.IsNull()) sk->setSourceFace(f);
}

// ---- oracle ----
using Cyl = std::array<double, 5>;
static std::vector<Cyl> cylList(const TopoDS_Shape& s) {
    std::vector<Cyl> v;
    for (TopExp_Explorer ex(s, TopAbs_FACE); ex.More(); ex.Next()) {
        BRepAdaptor_Surface sf(TopoDS::Face(ex.Current())); if (sf.GetType() != GeomAbs_Cylinder) continue;
        gp_Cylinder c = sf.Cylinder(); Bnd_Box b; BRepBndLib::Add(ex.Current(), b); double x0, y0, z0, x1, y1, z1; b.Get(x0, y0, z0, x1, y1, z1);
        v.push_back({c.Radius(), c.Location().X(), c.Location().Y(), z0, z1});
    }
    std::sort(v.begin(), v.end()); return v;
}
static std::string fmtCyl(const std::vector<Cyl>& v) { std::string s; char t[100]; for (auto& c : v) { std::snprintf(t, sizeof t, "[r%.2f@(%.1f,%.1f) z%.1f..%.1f]", c[0], c[1], c[2], c[3], c[4]); s += t; } return s; }
static bool cylEq(const std::vector<Cyl>& a, const std::vector<Cyl>& b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) for (int k = 0; k < 5; ++k) if (std::abs(a[i][k] - b[i][k]) > 1e-3) return false;
    return true;
}
static double analytic(const P& p) {
    double v = (p.W * p.H - (p.notch ? 50 : 0)) * p.T - (p.fillet ? 2 * (p.R * p.R - M_PI * p.R * p.R / 4) * p.T : 0) + (p.boss ? 400 : 0) - M_PI * POCKET_R * POCKET_R * POCKET_D;
    return v;
}
static int g_fail;
static void chk(const char* what, bool ok, const std::string& d = "") { std::printf("    [%s] %s %s\n", ok ? "ok" : "FAIL", what, d.c_str()); if (!ok) ++g_fail; }

// ref = fresh build with the same final params. Returns true if all checks pass.
static bool analyze(const char* tag, M& m, const CascadeResult* cr, const P& fp, M* ref) {
    g_fail = 0; std::printf("== %s\n", tag);
    if (cr) { std::printf("    cascade: ok=%d disabledSteps=%d lastFailStep=%d earliest=%d replayFailure=%d bodies=%zu\n", cr->ok, cr->disabled, cr->failStep, cr->earliest, m.hist.lastReplayFailure(), m.doc.getAllBodyIds().size());
        chk("history replayed with no failed/disabled step", cr->ok && cr->disabled == 0 && m.hist.lastReplayFailure() < 0); }
    int b = topBody(m.doc); TopoDS_Shape s = m.doc.getBody(b); char buf[300];
    std::snprintf(buf, sizeof buf, "(solids=%d shells=%d)", cnt(s, TopAbs_SOLID), cnt(s, TopAbs_SHELL));
    chk("BRepCheck valid, 1 solid, 1 shell", BRepCheck_Analyzer(s).IsValid() && cnt(s, TopAbs_SOLID) == 1 && cnt(s, TopAbs_SHELL) == 1, buf);
    { Bnd_Box bx; BRepBndLib::Add(s, bx); double a0,b0,c0,a1,b1,c1; bx.Get(a0,b0,c0,a1,b1,c1); std::printf("    result bbox[%.1f..%.1f,%.1f..%.1f,%.1f..%.1f] faces=%d\n", a0,a1,b0,b1,c0,c1, cnt(s, TopAbs_FACE)); }
    double v = vol(s), a = analytic(fp);
    std::snprintf(buf, sizeof buf, "got %.3f analytic %.3f err %.4f%%", v, a, 100 * std::abs(v - a) / a);
    chk("volume within 0.1% of analytic", std::abs(v - a) / a < 1e-3, buf);
    if (ref && ref->buildErr.empty()) {
        double rv = vol(ref->doc.getBody(topBody(ref->doc)));
        std::snprintf(buf, sizeof buf, "got %.3f fresh %.3f err %.4f%%", v, rv, 100 * std::abs(v - rv) / rv);
        chk("volume within 0.1% of fresh build", std::abs(v - rv) / rv < 1e-3, buf);
        auto c1 = cylList(s), c2 = cylList(ref->doc.getBody(topBody(ref->doc)));
        chk("cylinder faces == fresh build", cylEq(c1, c2), fmtCyl(c1) + " vs fresh " + fmtCyl(c2));
    } else std::printf("    (fresh reference build failed: %s)\n", ref ? ref->buildErr.c_str() : "-");
    bool pk = !inAt(s, 10, 15, fp.T - 0.1) && !inAt(s, 10, 15, fp.T - POCKET_D + 0.1) && inAt(s, 10, 15, fp.T - POCKET_D - 0.1);
    chk("pocket open at top, floor at z=T-5 at (10,15)", pk);
    return g_fail == 0;
}

static std::vector<std::pair<std::string, std::string>> g_results;
static void record(const char* n, bool ok) { g_results.push_back({n, ok ? "PASS" : "FAIL"}); }
static void moveX(M& m, double from, double to) { auto sk = m.doc.getSketch(m.s1); for (auto& pt : std::vector<SketchPoint>(sk->getPoints())) if (std::abs(pt.pos.x - from) < 1e-6) sk->movePoint(pt.id, glm::vec2((float)to, pt.pos.y)); }
static void moveY(M& m, double from, double to) { auto sk = m.doc.getSketch(m.s1); for (auto& pt : std::vector<SketchPoint>(sk->getPoints())) if (std::abs(pt.pos.y - from) < 1e-6) sk->movePoint(pt.id, glm::vec2(pt.pos.x, (float)to)); }
static void stepDump(M& m) {
    for (int i = 0; i < m.hist.stepCount(); ++i) { const Operation* o = m.hist.getStep(i); std::printf("      step %d: %s '%s' enabled=%d real=%d\n", i, o->typeId().c_str(), o->name().c_str(), (int)o->isEnabled(), (int)(dynamic_cast<const ReplayOp*>(o) == nullptr)); }
}

int main(int argc, char** argv) {
    setvbuf(stdout, nullptr, _IONBF, 0); std::string only = argc > 1 ? argv[1] : "";
    auto want = [&](const char* n) { return only.empty() || only == n; };
    { auto m = build(P{}); std::printf("BASE err='%s'\n", m->buildErr.c_str()); if (m->buildErr.empty()) { P p; record("BASE(faithful plane)", analyze("BASE W40 T10 (faithful sketch-on-face plane)", *m, nullptr, p, nullptr)); stepDump(*m); } }

    if (want("E2")) {   // retest round-1 E2 with the app-faithful sketch-on-face path (and the round-1 origin path for comparison)
        for (int faithful = 1; faithful >= 0; --faithful) {
            P p; p.faithful = faithful; auto m = build(p); if (!m->buildErr.empty()) { std::printf("E2 SKIP %s\n", m->buildErr.c_str()); continue; }
            P fp = p; fp.T = 20; auto ref = build(fp);
            auto sk2 = m->doc.getSketch(m->s2);
            std::printf("E2[%s] S2 plane origin z before=%.3f sourceBody=%d hasSourceFace=%d\n", faithful ? "faithful" : "round1", sk2->getPlane().Location().Z(), sk2->getSourceBody(), (int)!sk2->getSourceFace().IsNull());
            ExtrudeOp* e0 = dynamic_cast<ExtrudeOp*>(const_cast<Operation*>(m->hist.getStep(0))); e0->setDistance(20);
            bool ok = m->hist.editStep(0, m->doc, true); CascadeResult cr{ok, 0, m->hist.lastEditFailStep(), 0};
            std::printf("E2[%s] S2 plane origin z after =%.3f (expect 20 if it followed the face)\n", faithful ? "faithful" : "round1", m->doc.getSketch(m->s2)->getPlane().Location().Z());
            record(faithful ? "E2 pad 10->20 (faithful path)" : "E2 pad 10->20 (round-1 path)", analyze(faithful ? "E2 pad 10->20 (faithful path)" : "E2 pad 10->20 (round-1 path)", *m, &cr, fp, ref.get()));
        }
    }
    if (want("H1")) {
        auto m = build(P{}); if (!m->buildErr.empty()) { std::printf("H1 SKIP %s\n", m->buildErr.c_str()); } else {
            const std::string path = "/private/tmp/claude-501/-Users-laptop-Documents-Coding-projects-EasyCad/66eff2f3-0d62-4068-892a-b27c38e705e6/scratchpad/h1.mzr";
            ProjectHistory ph = captureHist(*m);
            auto sr = ProjectIO::save(path, m->doc, &ph); std::printf("H1 save ok=%d %s (steps captured=%zu)\n", (int)sr.success, sr.errorMessage.c_str(), ph.steps.size());
            auto m2 = std::make_unique<M>(); m2->p = P{};
            ProjectHistory lh; auto lr = ProjectIO::load(path, m2->doc, &lh);
            std::printf("H1 load ok=%d %s bodies=%d histSteps=%zu\n", (int)lr.success, lr.errorMessage.c_str(), lr.bodiesLoaded, lh.steps.size());
            int baked = 0; rebuildHist(*m2, lh, baked);
            for (int sid : m2->doc.getAllSketchIds()) ensureSourceFace(m2->doc, sid);
            m2->s1 = m->s1; m2->s2 = m->s2; m2->bid = m->bid;
            std::printf("H1 reloaded: baked(non-editable) steps=%d sketches=%zu S1 present=%d S2 present=%d\n", baked, m2->doc.getAllSketchIds().size(), (int)(bool)m2->doc.getSketch(m2->s1), (int)(bool)m2->doc.getSketch(m2->s2));
            stepDump(*m2);
            if (auto* f = dynamic_cast<FilletOp*>(const_cast<Operation*>(m2->hist.getStep(1)))) std::printf("H1 reloaded fillet sourceSketch=%d radius=%.2f\n", f->getSourceSketch(), f->getRadius());
            if (auto* e = dynamic_cast<ExtrudeOp*>(const_cast<Operation*>(m2->hist.getStep(0)))) std::printf("H1 reloaded pad sketchId=%d\n", e->getSketchId());
            auto bboxStr = [&](M& mm) { TopoDS_Shape sh = mm.doc.getBody(topBody(mm.doc)); Bnd_Box bx; BRepBndLib::Add(sh, bx); double a0,b0,c0,a1,b1,c1; bx.Get(a0,b0,c0,a1,b1,c1); char t[200]; std::snprintf(t, sizeof t, "vol=%.3f bbox[%.1f..%.1f,%.1f..%.1f,%.1f..%.1f] shells=%d", vol(sh), a0,a1,b0,b1,c0,c1, cnt(sh, TopAbs_SHELL)); return std::string(t); };
            std::printf("H1 diag original body : %s\n", bboxStr(*m).c_str());
            std::printf("H1 diag reloaded body : %s\n", bboxStr(*m2).c_str());
            { auto a = m->doc.getSketch(m->s1)->getPlane(); auto b = m2->doc.getSketch(m2->s1)->getPlane(); std::printf("H1 diag S1 plane orig n=(%.2f,%.2f,%.2f) reloaded n=(%.2f,%.2f,%.2f)\n", a.Axis().Direction().X(), a.Axis().Direction().Y(), a.Axis().Direction().Z(), b.Axis().Direction().X(), b.Axis().Direction().Y(), b.Axis().Direction().Z()); }
            if (getenv("H1_RETROFIT") && *getenv("H1_RETROFIT")) {   // emulate the app's post-load retrofit (sketch link derived from body links, then ensureAnchors)
                for (int i = 0; i < m2->hist.stepCount(); ++i) if (auto* f = dynamic_cast<FilletOp*>(const_cast<Operation*>(m2->hist.getStep(i)))) { if (f->getSourceSketch() < 0) f->setSourceSketch(m2->s1); f->ensureAnchors(m2->doc); }
            }
            { CascadeResult c0 = {false,0,-1,-1}; (void)c0; bool okNoop = m2->hist.editStep(0, m2->doc, true); std::printf("H1 diag no-op replay after reload: ok=%d %s\n", (int)okNoop, bboxStr(*m2).c_str()); }
            double h1w = getenv("H1_W") ? atof(getenv("H1_W")) : 60; P fp; fp.W = h1w; auto ref = build(fp);
            if (m2->doc.getSketch(m2->s1)) {
                moveX(*m2, 40, h1w); auto cr = cascade(*m2, m2->s1);
                record("H1 save/load then width 40->60", analyze("H1 save/load then S1 width 40->60", *m2, &cr, fp, ref.get()));
            } else { std::printf("H1 FAIL: S1 missing after load\n"); record("H1 save/load then width 40->60", false); }
        }
    }
    if (want("H2")) {
        auto m = build(P{}); if (!m->buildErr.empty()) { std::printf("H2 SKIP %s\n", m->buildErr.c_str()); } else {
            P fp; fp.notch = true; auto ref = build(fp);
            auto sk = m->doc.getSketch(m->s1);
            int topLine = -1, a = -1, b = -1; for (auto& l : sk->getLines()) { auto* pa = sk->getPoint(l.startPointId); auto* pb = sk->getPoint(l.endPointId); if (std::abs(pa->pos.y - 30) < 1e-6 && std::abs(pb->pos.y - 30) < 1e-6) { topLine = l.id; a = l.startPointId; b = l.endPointId; } }
            auto* pa = sk->getPoint(a); auto* pb = sk->getPoint(b); int hi = pa->pos.x > pb->pos.x ? a : b, lo = pa->pos.x > pb->pos.x ? b : a;   // hi = (40,30), lo = (0,30)
            sk->removeElement(topLine);
            int n1 = sk->addPoint(glm::vec2(25, 30)), n2 = sk->addPoint(glm::vec2(25, 25)), n3 = sk->addPoint(glm::vec2(15, 25)), n4 = sk->addPoint(glm::vec2(15, 30));
            sk->addLine(hi, n1); sk->addLine(n1, n2); sk->addLine(n2, n3); sk->addLine(n3, n4); sk->addLine(n4, lo);
            auto cr = cascade(*m, m->s1);
            record("H2 notch in profile", analyze("H2 notch cut into S1 top edge", *m, &cr, fp, ref.get()));
        }
    }
    if (want("H3")) {
        auto m = build(P{}); if (!m->buildErr.empty()) { std::printf("H3 SKIP %s\n", m->buildErr.c_str()); } else {
            P fp; fp.boss = true; auto ref = build(fp);
            auto s3 = std::make_shared<Sketch>(); s3->setPlane(gp_Pln(gp_Ax3(gp_Pnt(0, 0, 10), gp_Dir(0, 0, 1), gp_Dir(1, 0, 0)))); s3->addRectangle(glm::vec2(25, 10), glm::vec2(35, 20));
            int sid3 = m->doc.addSketch(s3, "S3");
            auto e3 = std::make_unique<ExtrudeOp>(); e3->setProfile(regionAt(*s3, 30, 15)); e3->setDistance(4); e3->setMode(ExtrudeMode::Union); e3->setTargetBody(m->bid); e3->setSketchSource(sid3);
            bool ok = m->hist.insertStepAndReplay(1, std::move(e3), m->doc);
            std::printf("H3 insertStepAndReplay(1) -> %d, steps now=%d\n", (int)ok, m->hist.stepCount()); stepDump(*m);
            CascadeResult cr{ok, 0, -1, 1};
            record("H3 insert boss between pad and fillet", analyze("H3 insert boss step between Pad and Fillet", *m, &cr, fp, ref.get()));
        }
    }
    if (want("H4")) {
        auto m = build(P{}); if (!m->buildErr.empty()) { std::printf("H4 SKIP %s\n", m->buildErr.c_str()); } else {
            P fp; fp.fillet = false; auto ref = build(fp);
            bool ok = m->hist.setStepEnabled(1, false, m->doc);
            std::printf("H4 setStepEnabled(fillet,false) -> %d\n", (int)ok); stepDump(*m);
            CascadeResult cr{ok, 0, -1, 1};
            record("H4 suppress fillet", analyze("H4 suppress Fillet step", *m, &cr, fp, ref.get()));
            // also: delete the fillet step entirely
            auto m2 = build(P{}); bool ok2 = m2->hist.removeStep(1, m2->doc);
            std::printf("H4b removeStep(fillet) -> %d steps now=%d\n", (int)ok2, m2->hist.stepCount()); CascadeResult cr2{ok2, 0, -1, 1};
            record("H4b delete fillet", analyze("H4b delete Fillet step", *m2, &cr2, fp, ref.get()));
        }
    }
    if (want("H5")) {
        auto m = build(P{}); if (!m->buildErr.empty()) { std::printf("H5 SKIP %s\n", m->buildErr.c_str()); } else {
            P fp; fp.R = 8; auto ref = build(fp);
            auto* f = dynamic_cast<FilletOp*>(const_cast<Operation*>(m->hist.getStep(1))); f->setRadius(8);
            bool ok = m->hist.editStep(1, m->doc, true); CascadeResult cr{ok, 0, m->hist.lastEditFailStep(), 1};
            record("H5 fillet radius 3->8", analyze("H5 fillet radius 3->8", *m, &cr, fp, ref.get()));
        }
    }
    if (want("H6")) {
        auto m = build(P{}); if (!m->buildErr.empty()) { std::printf("H6 SKIP %s\n", m->buildErr.c_str()); } else {
            double v0 = vol(m->doc.getBody(m->bid));
            moveY(*m, 30, 4); auto cr = cascade(*m, m->s1);
            int b = topBody(m->doc); TopoDS_Shape s = m->doc.getBody(b); Bnd_Box bb; BRepBndLib::Add(s, bb); double x0, y0, z0, x1, y1, z1; bb.Get(x0, y0, z0, x1, y1, z1);
            std::printf("== H6 impossible edit: S1 height 30->4 (r3 fillets need 6mm)\n");
            std::printf("    cascade: ok=%d disabledSteps=%d lastFailStep=%d earliest=%d replayFailure=%d bodies=%zu\n", cr.ok, cr.disabled, cr.failStep, cr.earliest, m->hist.lastReplayFailure(), m->doc.getAllBodyIds().size());
            std::printf("    model after: vol=%.3f (was %.3f) bbox[%.1f..%.1f,%.1f..%.1f,%.1f..%.1f] valid=%d solids=%d shells=%d cyl=%s\n", vol(s), v0, x0, x1, y0, y1, z0, z1, (int)BRepCheck_Analyzer(s).IsValid(), cnt(s, TopAbs_SOLID), cnt(s, TopAbs_SHELL), fmtCyl(cylList(s)).c_str());
            for (int i = 0; i < m->hist.stepCount(); ++i) std::printf("      step %d '%s' enabled=%d\n", i, m->hist.getStep(i)->name().c_str(), (int)m->hist.getStep(i)->isEnabled());
            std::printf("    sketch S1 height now: %.1f (moved points persist in sketch even if replay was reverted)\n", [&] { double mx = 0; for (auto& pt : m->doc.getSketch(m->s1)->getPoints()) mx = std::max<double>(mx, pt.pos.y); return mx; }());
            // expected outcome A: fillet step disabled + toast; B: whole edit reverted + toast. Silent wrong = neither flagged yet geometry changed inconsistently.
            double expectNoFillet = 40 * 4 * 10;  // pocket at y=15 is outside the 4mm-tall body -> removes nothing
            std::printf("    reference: body without fillets, pocket now outside body: vol=%.3f\n", expectNoFillet);
            g_results.push_back({"H6 impossible edit", cr.ok ? (cr.disabled ? "FLAGGED (step disabled, app shows toast)" : "APPLIED with no flag") : "REVERTED (app shows toast)"});
        }
    }
    if (want("H7")) {
        auto m = build(P{}); if (!m->buildErr.empty()) { std::printf("H7 SKIP\n"); } else {
            double t0 = nowMs(); bool ok = m->hist.editStep(0, m->doc, false); double t1 = nowMs();
            std::printf("H7 full replay (editStep(0), 3 steps: pad+fillet+pocket): %.1f ms ok=%d\n", t1 - t0, (int)ok);
            double best = 1e9; for (int i = 0; i < 5; ++i) { double a = nowMs(); m->hist.editStep(0, m->doc, false); best = std::min(best, nowMs() - a); }
            std::printf("H7 full replay best of 5: %.1f ms\n", best);
            moveX(*m, 40, 60); double a = nowMs(); auto cr = cascade(*m, m->s1); double b = nowMs();
            std::printf("H7 E1 cascade (width 40->60, transactional): %.1f ms ok=%d\n", b - a, (int)cr.ok);
        }
    }
    std::printf("\n=== SUMMARY ===\n"); for (auto& r : g_results) std::printf("%-45s %s\n", r.first.c_str(), r.second.c_str());
    return 0;
}
