// ROUND 2 torture test (H1..H7) for Materializr. Out-of-tree; links libmaterializr_core.a.
// Headless copy of the app's commit/cascade/save/load paths (Application::cascadeFromSketchEdit,
// captureProjectHistory, rebuildHistoryFromProject, ensureSketchSourceFace, enterSketchOnFace plane logic).
#include "core/Document.h"
#include "core/History.h"
#include "io/ProjectIO.h"
#include "modeling/Sketch.h"
#include "modeling/SketchPlaneAxis.h"
#include "modeling/ExtrudeOp.h"
#include "modeling/FaceAnchor.h"
#include <TopExp.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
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
#include <functional>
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

struct P { double W = 40, T = 10, H = 30, R = 3; bool notch = false, boss = false, fillet = true, faithful = true, bottom = false; };

struct M {
    Document doc; History hist;
    int s1 = -1, s2 = -1, s3 = -1, bid = -1;
    std::string buildErr;
    P p;
    // host reference captured when S2 was created on the host face
    FaceAnchor::Anchor hostA; int hostSk = -1; int hostSide = 0; double hostCapH0 = 0; double hostSign = 1; double hostOff = 0; bool hostOk = false;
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
        if (s.GetType() == GeomAbs_Plane && std::abs(s.Plane().Axis().Direction().Z()) > 0.999 && std::abs(s.Plane().Location().Z() - (p.bottom ? 0.0 : T)) < 1e-6) {
            // the ORIGINAL top face (largest), not the boss top (also z=T+4 so excluded) - pick by z only
            top = TopoDS::Face(ex.Current()); break;
        }
    }
    if (top.IsNull()) { m->buildErr = "no top face"; return m; }
    gp_Pln pl = p.faithful ? planeFromPickedFace(top, body) : gp_Pln(gp_Ax3(gp_Pnt(0, 0, T), gp_Dir(0, 0, 1), gp_Dir(1, 0, 0)));
    s2->setPlane(pl); s2->setSourceBody(m->bid); s2->setSourceFace(top);
    {   // ---- host reference capture (FaceAnchor + design B) ----
        auto s1p = doc.getSketch(m->s1); const gp_Pln& p1 = s1p->getPlane(); gp_Dir n1 = p1.Axis().Direction();
        std::vector<TopoDS_Face> faces; TopTools_IndexedMapOfShape fm; TopExp::MapShapes(body, TopAbs_FACE, fm);
        int idx = -1; for (int i = 1; i <= fm.Extent(); ++i) { faces.push_back(TopoDS::Face(fm(i))); if (fm(i).IsSame(top)) idx = i - 1; }
        std::vector<FaceAnchor::SketchRef> sks{{m->s1, s1p.get()}};
        auto an = FaceAnchor::compute(faces, sks);
        if (idx >= 0) m->hostA = an[idx];
        gp_Dir fn = BRepAdaptor_Surface(top).Plane().Axis().Direction(); if (top.Orientation() == TopAbs_REVERSED) fn.Reverse();
        m->hostSign = fn.Dot(n1) > 0 ? 1 : -1; m->hostSk = m->s1;
        double h = gp_Vec(p1.Location(), pl.Location()).Dot(gp_Vec(n1));
        m->hostSide = std::abs(h) < 1e-6 ? 0 : 1; m->hostCapH0 = m->hostSide == 0 ? 0 : T; m->hostOff = h - m->hostCapH0; m->hostOk = true;
        m->p.faithful = p.faithful;
    }
    glm::vec2 lc = toLocal(pl, 10, 15, T);
    int c2 = s2->addPoint(lc); s2->addCircle(c2, POCKET_R);
    m->s2 = doc.addSketch(s2, "S2");
    auto e2 = std::make_unique<ExtrudeOp>();
    e2->setProfile(regionAt(*s2, lc.x, lc.y)); e2->setDistance(p.bottom ? POCKET_D : -POCKET_D); e2->setMode(ExtrudeMode::Subtract); e2->setTargetBody(m->bid); e2->setSketchSource(m->s2);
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
    bool pk = fp.bottom ? (!inAt(s, 10, 15, 0.1) && !inAt(s, 10, 15, POCKET_D - 0.1) && inAt(s, 10, 15, POCKET_D + 0.1))
                        : (!inAt(s, 10, 15, fp.T - 0.1) && !inAt(s, 10, 15, fp.T - POCKET_D + 0.1) && inAt(s, 10, 15, fp.T - POCKET_D - 0.1));
    chk(fp.bottom ? "pocket open at bottom, ceiling at z=5 at (10,15)" : "pocket open at top, floor at z=T-5 at (10,15)", pk);
    return g_fail == 0;
}

static void moveX(M& m, double from, double to) { auto sk = m.doc.getSketch(m.s1); for (auto& pt : std::vector<SketchPoint>(sk->getPoints())) if (std::abs(pt.pos.x - from) < 1e-6) sk->movePoint(pt.id, glm::vec2((float)to, pt.pos.y)); }
// ===================== SPIKE: host-reference re-derivation =====================
enum class Mode { NONE, A, A2, B };
static const char* modeName(Mode m) { switch (m) { case Mode::NONE: return "none"; case Mode::A: return "A:FaceAnchor.resolve"; case Mode::A2: return "A2:Cap+sign+centroid"; case Mode::B: return "B:capOfExtrude"; } return "?"; }

static ExtrudeOp* extrudeOfSketch(M& m, int sid) {
    for (int i = 0; i < m.hist.stepCount(); ++i) { auto* e = dynamic_cast<ExtrudeOp*>(const_cast<Operation*>(m.hist.getStep(i))); if (e && e->isEnabled() && e->getSketchId() == sid) return e; }
    return nullptr;
}

// Returns true if plane was re-derived. `log` gets a one-line note.
static bool rederive(M& m, Mode mode, std::string& log) {
    Document& doc = m.doc; auto sk = doc.getSketch(m.s2); auto s1 = doc.getSketch(m.hostSk); if (!sk || !s1) { log = "no sketch"; return false; }
    TopoDS_Shape body = doc.getBody(m.bid); char buf[200];
    if (mode == Mode::B) {
        ExtrudeOp* e = extrudeOfSketch(m, m.hostSk); if (!e) { log = "B: host extrude step missing"; return false; }
        gp_Dir n = s1->getPlane().Axis().Direction();
        double newCapH = m.hostSide == 0 ? 0.0 : e->getDistance();
        double delta = newCapH - m.hostCapH0;      // how far the cap moved along S1's axis
        gp_Pln old = sk->getPlane(); gp_Pln np = old.Translated(gp_Vec(n) * delta); gp_Pnt loc = np.Location();   // translate only: keeps the (possibly left-handed) Ax3 of a flipped-normal plane
        sk->setPlane(np);
        sk->setSourceFace(TopoDS_Face()); ensureSourceFace(doc, m.s2);
        std::snprintf(buf, sizeof buf, "B: cap moved %+.3f -> plane z=%.3f face=%d", delta, loc.Z(), (int)!sk->getSourceFace().IsNull()); log = buf; return true;
    }
    TopoDS_Face face;
    if (mode == Mode::A) {
        std::vector<FaceAnchor::SketchRef> sks{{m.hostSk, s1.get()}}; std::vector<FaceAnchor::Anchor> as{m.hostA}; std::vector<TopoDS_Face> out;
        if (!FaceAnchor::resolve(as, sks, body, out) || out.empty()) { log = "A: resolve failed (anchor kind=" + std::to_string((int)m.hostA.kind) + ")"; return false; }
        face = out[0];
    } else {   // A2: Cap faces on the same outward side, nearest centroid in (u,v), height ignored
        std::vector<FaceAnchor::SketchRef> sks{{m.hostSk, s1.get()}};
        TopTools_IndexedMapOfShape fm; TopExp::MapShapes(body, TopAbs_FACE, fm); std::vector<TopoDS_Face> faces; for (int i = 1; i <= fm.Extent(); ++i) faces.push_back(TopoDS::Face(fm(i)));
        auto an = FaceAnchor::compute(faces, sks); double best = 1e30; int bi = -1;
        for (size_t i = 0; i < faces.size(); ++i) {
            if (an[i].kind != FaceAnchor::Anchor::Cap) continue;
            gp_Dir fn = BRepAdaptor_Surface(faces[i]).Plane().Axis().Direction(); if (faces[i].Orientation() == TopAbs_REVERSED) fn.Reverse();
            if ((fn.Dot(s1->getPlane().Axis().Direction()) > 0 ? 1 : -1) != (int)m.hostSign) continue;
            double sc = std::hypot(an[i].cu - m.hostA.cu, an[i].cv - m.hostA.cv); if (sc < best) { best = sc; bi = (int)i; }
        }
        if (bi < 0) { log = "A2: no cap of that side"; return false; }
        face = faces[bi];
    }
    gp_Pln pl = planeFromPickedFace(face, body);
    // keep the sketch's own in-plane origin/orientation when only the height changed (same rule as old plane) - here we take the face's plane like enterSketchOnFace does
    sk->setPlane(pl); sk->setSourceFace(face);
    std::snprintf(buf, sizeof buf, "%s: resolved face plane z=%.3f", mode == Mode::A ? "A" : "A2", pl.Location().Z()); log = buf; return true;
}

// Probe copy of History::editStep's core loop (undo limit..index, execute index..limit) with a pre-execute hook for the step that consumes S2.
static bool hookedEdit(M& m, int index, Mode mode, std::string& log) {
    Document& doc = m.doc; History& h = m.hist; doc.setReplaying(true);
    int limit = h.currentStep();
    for (int i = limit; i >= index; --i) { Operation* op = const_cast<Operation*>(h.getStep(i)); if (op->isEnabled()) op->undo(doc); }
    bool ok = true;
    for (int i = index; i <= limit; ++i) {
        Operation* op = const_cast<Operation*>(h.getStep(i)); if (!op->isEnabled()) continue;
        auto* e = dynamic_cast<ExtrudeOp*>(op);
        if (mode != Mode::NONE && e && e->getSketchId() == m.s2) { std::string l; rederive(m, mode, l); if (!log.empty()) log += " | "; log += l; e->rebuildProfileFromSketch(doc); }
        if (!op->execute(doc)) { std::printf("      replay FAILED at step %d\n", i); ok = false; break; }
    }
    doc.setReplaying(false); return ok;
}

struct Row { std::string cas, mode, res, note; };
static std::vector<Row> g_rows;

static bool runCase(const std::string& cas, Mode mode, const P& base, const P& fin, const std::function<int(M&)>& edit, const std::function<std::unique_ptr<M>(M&)>& reload = nullptr) {
    auto m = build(base); if (!m->buildErr.empty()) { std::printf("%s SKIP %s\n", cas.c_str(), m->buildErr.c_str()); return false; }
    auto ref = build(fin);
    std::unique_ptr<M> m2; M* t = m.get();
    if (reload) { m2 = reload(*m); t = m2.get(); }
    int idx = edit(*t); std::string log; bool ok = hookedEdit(*t, idx, mode, log);
    double z2 = t->doc.getSketch(t->s2)->getPlane().Location().Z();
    std::string tag = cas + " [" + modeName(mode) + "]";
    std::printf("---- %s   S2 plane z after = %.3f   %s\n", tag.c_str(), z2, log.c_str());
    bool pass = ok && analyze(tag.c_str(), *t, nullptr, fin, ref.get());
    g_rows.push_back({cas, modeName(mode), pass ? "PASS" : "FAIL", log});
    return pass;
}

static std::unique_ptr<M> reloadFrom(M& m) {   // save -> load -> rebuild history (headless copy of the app's path); host refs go through their serialised form
    const std::string path = "/private/tmp/claude-501/-Users-laptop-Documents-Coding-projects-EasyCad/66eff2f3-0d62-4068-892a-b27c38e705e6/scratchpad/spike_reload.mzr";
    ProjectHistory ph = captureHist(m); ProjectIO::save(path, m.doc, &ph);
    auto m2 = std::make_unique<M>(); m2->p = m.p; ProjectHistory lh; auto lr = ProjectIO::load(path, m2->doc, &lh); (void)lr;
    int baked = 0; rebuildHist(*m2, lh, baked); for (int sid : m2->doc.getAllSketchIds()) ensureSourceFace(m2->doc, sid);
    m2->s1 = m.s1; m2->s2 = m.s2; m2->bid = m.bid; m2->hostSk = m.hostSk; m2->hostSide = m.hostSide; m2->hostCapH0 = m.hostCapH0; m2->hostSign = m.hostSign; m2->hostOff = m.hostOff; m2->hostOk = m.hostOk;
    std::vector<FaceAnchor::Anchor> back; FaceAnchor::parse(FaceAnchor::serialize({m.hostA}), back); if (!back.empty()) m2->hostA = back[0];
    std::printf("      [reload] baked(non-editable) steps=%d  serialized host anchor = %s\n", baked, FaceAnchor::serialize({m.hostA}).c_str());
    return m2;
}

static void coverage(const char* label, const P& p) {
    auto m = build(p); if (!m->buildErr.empty()) { std::printf("COVERAGE %s SKIP\n", label); return; }
    // body BEFORE the pocket = state at host-face pick time: replay-free approximation: undo the pocket, inspect, redo.
    Operation* pk = const_cast<Operation*>(m->hist.getStep(m->hist.currentStep())); m->doc.setReplaying(true); pk->undo(m->doc);
    TopoDS_Shape body = m->doc.getBody(m->bid); auto s1 = m->doc.getSketch(m->s1);
    TopTools_IndexedMapOfShape fm; TopExp::MapShapes(body, TopAbs_FACE, fm); std::vector<TopoDS_Face> faces; for (int i = 1; i <= fm.Extent(); ++i) faces.push_back(TopoDS::Face(fm(i)));
    std::vector<FaceAnchor::SketchRef> sks{{m->s1, s1.get()}}; auto an = FaceAnchor::compute(faces, sks);
    const char* kn[] = {"None", "Wall", "Cyl", "CurveWall", "Cap"}; int c[5] = {0, 0, 0, 0, 0};
    std::printf("COVERAGE %s (host body just before S2's pocket, sketches={S1}) faces=%zu\n", label, faces.size());
    for (size_t i = 0; i < faces.size(); ++i) { BRepAdaptor_Surface sf(faces[i]); const char* t = sf.GetType() == GeomAbs_Plane ? "plane" : sf.GetType() == GeomAbs_Cylinder ? "cyl" : "other"; gp_Pnt cg; { GProp_GProps g; BRepGProp::SurfaceProperties(faces[i], g); cg = g.CentreOfMass(); }
        std::printf("    face %zu %-5s kind=%-9s centroid z=%.2f%s\n", i, t, kn[(int)an[i].kind], cg.Z(), fm(i + 1).IsSame(m->doc.getSketch(m->s2)->getSourceFace()) ? "   <== S2 host face" : ""); ++c[(int)an[i].kind]; }
    std::printf("    totals: None=%d Wall=%d Cyl=%d CurveWall=%d Cap=%d ; host anchor kind=%s h=%.3f cu=%.3f cv=%.3f ; serialized=%s\n", c[0], c[1], c[2], c[3], c[4], kn[(int)m->hostA.kind], m->hostA.h, m->hostA.cu, m->hostA.cv, FaceAnchor::serialize({m->hostA}).c_str());
    pk->execute(m->doc); m->doc.setReplaying(false);
}

int main() {
    setvbuf(stdout, nullptr, _IONBF, 0);
    coverage("top-host", P{}); { P b; b.bottom = true; coverage("bottom-host", b); }
    auto E2 = [](double T) { return [T](M& m) { dynamic_cast<ExtrudeOp*>(const_cast<Operation*>(m.hist.getStep(0)))->setDistance(T); return 0; }; };
    auto E1 = [](M& m) { moveX(m, 40, 60); dynamic_cast<ExtrudeOp*>(const_cast<Operation*>(m.hist.getStep(0)))->rebuildProfileFromSketch(m.doc); return 0; };
    auto H2 = [](M& m) {
        auto sk = m.doc.getSketch(m.s1); int topLine = -1, a = -1, b = -1;
        for (auto& l : sk->getLines()) { auto* pa = sk->getPoint(l.startPointId); auto* pb = sk->getPoint(l.endPointId); if (std::abs(pa->pos.y - 30) < 1e-6 && std::abs(pb->pos.y - 30) < 1e-6) { topLine = l.id; a = l.startPointId; b = l.endPointId; } }
        auto* pa = sk->getPoint(a); auto* pb = sk->getPoint(b); int hi = pa->pos.x > pb->pos.x ? a : b, lo = pa->pos.x > pb->pos.x ? b : a; sk->removeElement(topLine);
        int n1 = sk->addPoint(glm::vec2(25, 30)), n2 = sk->addPoint(glm::vec2(25, 25)), n3 = sk->addPoint(glm::vec2(15, 25)), n4 = sk->addPoint(glm::vec2(15, 30));
        sk->addLine(hi, n1); sk->addLine(n1, n2); sk->addLine(n2, n3); sk->addLine(n3, n4); sk->addLine(n4, lo);
        dynamic_cast<ExtrudeOp*>(const_cast<Operation*>(m.hist.getStep(0)))->rebuildProfileFromSketch(m.doc); return 0; };
    auto H3 = [](M& m) {   // real insertStepAndReplay (no hook), THEN we replay from 0 with the hook: tests that re-derivation does not jump to the boss top
        auto s3 = std::make_shared<Sketch>(); s3->setPlane(gp_Pln(gp_Ax3(gp_Pnt(0, 0, 10), gp_Dir(0, 0, 1), gp_Dir(1, 0, 0)))); s3->addRectangle(glm::vec2(25, 10), glm::vec2(35, 20));
        int sid3 = m.doc.addSketch(s3, "S3"); auto e3 = std::make_unique<ExtrudeOp>(); e3->setProfile(regionAt(*s3, 30, 15)); e3->setDistance(4); e3->setMode(ExtrudeMode::Union); e3->setTargetBody(m.bid); e3->setSketchSource(sid3);
        m.hist.insertStepAndReplay(1, std::move(e3), m.doc); return 0; };
    P b; P f20; f20.T = 20; P f25; f25.T = 25; P f8; f8.T = 8; P fw; fw.W = 60; P fn; fn.notch = true; P fb; fb.boss = true; P bb; bb.bottom = true; P bb25 = bb; bb25.T = 25;
    for (Mode md : {Mode::NONE, Mode::A, Mode::A2, Mode::B}) {
        runCase("E2 pad 10->20 (top host)", md, b, f20, E2(20));
        runCase("E2b pad 10->25 (top host)", md, b, f25, E2(25));
        runCase("E2c pad 10->8 (top host)", md, b, f8, E2(8));
        runCase("E1 width 40->60 (plane must not move)", md, b, fw, E1);
        runCase("H2 notch in profile", md, b, fn, H2);
        runCase("H3 boss inserted, re-derive on replay", md, b, fb, H3);
        runCase("Reload then E2 pad 10->20", md, b, f20, E2(20), reloadFrom);
        runCase("Bottom host, pad 10->25 (plane must stay z=0)", md, bb, bb25, E2(25));
    }
    std::printf("\n=== SUMMARY ===\n"); for (auto& r : g_rows) std::printf("%-52s %-24s %s\n", r.cas.c_str(), r.mode.c_str(), r.res.c_str());
    return 0;
}
