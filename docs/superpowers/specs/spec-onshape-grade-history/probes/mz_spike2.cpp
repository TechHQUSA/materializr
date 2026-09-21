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

#include <functional>
extern std::function<void(Document&, int, ExtrudeOp&)> g_extrudeHook;
struct HostRef { int kind = 0; int hostSketch = -1; int side = 1; double capH0 = 0, off0 = 0; FaceAnchor::Anchor a; };
struct M { Document doc; History hist; int s1 = -1, s2 = -1, s3 = -1, s4 = -1, sb = -1, bid = -1; std::string buildErr, note; std::map<int, HostRef> hosts; };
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
static void moveX(M& m, double from, double to) { auto sk = m.doc.getSketch(m.s1); for (auto& pt : std::vector<SketchPoint>(sk->getPoints())) if (std::abs(pt.pos.x - from) < 1e-6) sk->movePoint(pt.id, glm::vec2((float)to, pt.pos.y)); }
// ===================== SPIKE 2: design-B stress cases U1..U8 (real in-loop hook) =====================
#include "modeling/FaceLineage.h"
#include "modeling/SketchTransformOp.h"
#include "modeling/TransformOp.h"
#include <BRepClass_FaceClassifier.hxx>
#include <BRepGProp_Face.hxx>
#include <fstream>
#include <gp_Trsf.hxx>

// ---- hook plumbing ----
static M* g_m = nullptr;
static int g_mode = 1;   // 0 off (today), 1 composed (recommended), 2 naive (spike-1 formula), 3 composed w/o profile rebuild
static std::string g_note;

static ExtrudeOp* enabledExtrudeOfSketch(M& m, int sid) {
    for (int i = 0; i < m.hist.stepCount(); ++i) { auto* e = dynamic_cast<ExtrudeOp*>(const_cast<Operation*>(m.hist.getStep(i))); if (e && e->isEnabled() && e->getSketchId() == sid) return e; }
    return nullptr;
}
static double capH(const ExtrudeOp& e, int side) {   // cap height along the host sketch axis, relative to host plane
    double d = e.getDistance();
    if (e.getDirection() == ExtrudeDirection::Symmetric) return side ? d / 2 : -d / 2;
    return side ? d : 0.0;
}
static double along(const gp_Pnt& p, const gp_Dir& n) { return gp_Vec(gp_Pnt(0, 0, 0), p).Dot(gp_Vec(n)); }

static void hook(Document& doc, int sid, ExtrudeOp& op) {
    if (!g_m || g_mode == 0) return;
    M& m = *g_m; auto it = m.hosts.find(sid); if (it == m.hosts.end()) return;
    HostRef& r = it->second; auto sk = doc.getSketch(sid); if (!sk || sk->isDetachedFromBody()) return;
    auto hs = doc.getSketch(r.hostSketch); if (!hs) return;
    gp_Vec shift; char b[160];
    if (r.kind == 0) {
        ExtrudeOp* he = enabledExtrudeOfSketch(m, r.hostSketch); if (!he) { g_note += " [host suppressed: skipped]"; return; }
        gp_Dir n = hs->getPlane().Axis().Direction(); double delta;
        if (g_mode == 2) delta = capH(*he, r.side) - r.capH0;
        else delta = (along(hs->getPlane().Location(), n) + capH(*he, r.side) + r.off0) - along(sk->getPlane().Location(), n);
        shift = gp_Vec(n) * delta;
    } else {   // kind 1: FaceAnchor wall, resolved for real against the body as it is at this point of the replay
        std::vector<FaceAnchor::SketchRef> sks{{r.hostSketch, hs.get()}}; std::vector<FaceAnchor::Anchor> as{r.a}; std::vector<TopoDS_Face> out;
        TopoDS_Shape body = doc.getBody(m.bid);
        if (!FaceAnchor::resolve(as, sks, body, out) || out.empty()) { g_note += " [wall anchor: resolve FAILED]"; return; }
        gp_Pln np = planeFromPickedFace(out[0], body); gp_Dir n = sk->getPlane().Axis().Direction();
        if (std::abs(n.Dot(np.Axis().Direction())) < 0.999) { g_note += " [wall resolved to non-parallel face]"; return; }
        shift = gp_Vec(n) * gp_Vec(sk->getPlane().Location(), np.Location()).Dot(gp_Vec(n));
    }
    if (shift.Magnitude() < 1e-9) return;
    sk->setPlane(sk->getPlane().Translated(shift)); sk->setSourceFace(TopoDS_Face()); ensureSourceFace(doc, sid);
    if (g_mode != 3) op.rebuildProfileFromSketch(doc);
    std::snprintf(b, sizeof b, " [S%d moved %+.3f]", sid, shift.Magnitude() * (shift.Z() < 0 ? -1 : 1)); g_note += b;
}

// ---- model builder ----
enum Host { TOP, CHAMFERONLY, CHAMFER, WALL, FLOOR, UNION, BOSSCHAIN, TWOSK };
struct Q { double W = 40, T = 10, H = 30, R = 3, draft = 0, tB = 10; ExtrudeDirection dir = ExtrudeDirection::Normal; bool fillet = false; Host host = TOP; bool move = false; };

static TopoDS_Face faceAtPoint(const TopoDS_Shape& body, const gp_Pnt& p, gp_Dir* nHint = nullptr) {
    for (TopExp_Explorer ex(body, TopAbs_FACE); ex.More(); ex.Next()) {
        TopoDS_Face f = TopoDS::Face(ex.Current()); BRepAdaptor_Surface s(f); if (s.GetType() != GeomAbs_Plane) continue;
        gp_Pln pl = s.Plane(); if (std::abs(gp_Vec(pl.Location(), p).Dot(gp_Vec(pl.Axis().Direction()))) > 1e-5) continue;
        if (nHint && std::abs(pl.Axis().Direction().Dot(*nHint)) < 0.99) continue;
        BRepClass_FaceClassifier c(f, p, 1e-6); if (c.State() == TopAbs_IN || c.State() == TopAbs_ON) return f;
    }
    return TopoDS_Face();
}

static int addRect(M& m, double x0, double y0, double x1, double y1, const char* nm) {
    auto s = std::make_shared<Sketch>(); s->setPlane(gp_Pln(gp_Ax3(gp_Pnt(0, 0, 0), gp_Dir(0, 0, 1), gp_Dir(1, 0, 0)))); s->addRectangle(glm::vec2((float)x0, (float)y0), glm::vec2((float)x1, (float)y1));
    return m.doc.addSketch(s, nm);
}
static ExtrudeOp* pushPad(M& m, int sid, double d, ExtrudeMode md, const Q& q, glm::vec2 pick) {
    auto s = m.doc.getSketch(sid); auto e = std::make_unique<ExtrudeOp>(); e->setProfile(regionAt(*s, pick.x, pick.y)); e->setDistance(d); e->setDirection(q.dir); e->setDraftAngle(q.draft); e->setMode(md);
    if (md != ExtrudeMode::NewBody) e->setTargetBody(m.bid);
    e->setSketchSource(sid); ExtrudeOp* p = e.get(); if (!m.hist.pushOperation(std::move(e), m.doc)) { m.buildErr = "pad failed"; return nullptr; }
    if (md == ExtrudeMode::NewBody) m.bid = p->createdBodyId(); return p;
}

// Sketch a circle on `face` (world centre wx,wy,wz), pocket `depth` into the body; registers the host reference (design B) when hostSk>=0.
static int sketchOnFace(M& m, const TopoDS_Face& face, int hostSk, int kind, double wx, double wy, double wz, double r, double depth, const char* nm) {
    Document& doc = m.doc; TopoDS_Shape body = doc.getBody(m.bid); gp_Pln pl = planeFromPickedFace(face, body);
    auto s = std::make_shared<Sketch>(); s->setPlane(pl); s->setSourceBody(m.bid); s->setSourceFace(face);
    HostRef ref; ref.kind = kind; ref.hostSketch = hostSk;
    if (hostSk >= 0 && kind == 0) {
        auto hs = doc.getSketch(hostSk); ExtrudeOp* he = enabledExtrudeOfSketch(m, hostSk); gp_Dir n = hs->getPlane().Axis().Direction();
        double base = along(hs->getPlane().Location(), n), w0 = along(pl.Location(), n);
        ref.side = std::abs(w0 - (base + capH(*he, 1))) < std::abs(w0 - (base + capH(*he, 0))) ? 1 : 0; ref.capH0 = capH(*he, ref.side); ref.off0 = w0 - (base + ref.capH0);
    } else if (hostSk >= 0 && kind == 1) {
        auto hs = doc.getSketch(hostSk); TopTools_IndexedMapOfShape fm; TopExp::MapShapes(body, TopAbs_FACE, fm); std::vector<TopoDS_Face> faces; int idx = -1;
        for (int i = 1; i <= fm.Extent(); ++i) { faces.push_back(TopoDS::Face(fm(i))); if (fm(i).IsSame(face)) idx = i - 1; }
        std::vector<FaceAnchor::SketchRef> sks{{hostSk, hs.get()}}; auto an = FaceAnchor::compute(faces, sks); if (idx >= 0) ref.a = an[idx];
        const char* kn[] = {"None", "Wall", "Cyl", "CurveWall", "Cap"}; m.note += std::string(" anchorKind=") + kn[(int)ref.a.kind];
    }
    glm::vec2 lc = toLocal(pl, wx, wy, wz); int c = s->addPoint(lc); s->addCircle(c, r);
    int sid = doc.addSketch(s, nm); if (hostSk >= 0) m.hosts[sid] = ref;
    TopoDS_Face rf = regionAt(*s, lc.x, lc.y); double sgn = -1;   // ExtrudeOp sweeps along the PROFILE FACE normal; pick the sign that goes into the body
    { BRepGProp_Face prop(rf); double u1, u2, v1, v2; prop.Bounds(u1, u2, v1, v2); gp_Pnt cc; gp_Vec nn; prop.Normal((u1 + u2) * 0.5, (v1 + v2) * 0.5, cc, nn); sgn = nn.Dot(gp_Vec(pl.Axis().Direction())) > 0 ? -1 : 1; }
    auto e = std::make_unique<ExtrudeOp>(); e->setProfile(rf); e->setDistance(sgn * depth); e->setMode(ExtrudeMode::Subtract); e->setTargetBody(m.bid); e->setSketchSource(sid);
    if (!m.hist.pushOperation(std::move(e), doc)) m.buildErr = std::string("pocket on ") + nm + " failed";
    return sid;
}

static std::unique_ptr<M> build(const Q& q) {
    auto m = std::make_unique<M>(); g_m = m.get(); M& M_ = *m; Document& doc = M_.doc;
    const double W = q.W, T = q.T, H = q.H, zt = q.dir == ExtrudeDirection::Symmetric ? T / 2 : T;
    M_.s1 = addRect(M_, 0, 0, W, H, "S1"); ExtrudeOp* pad = pushPad(M_, M_.s1, T, ExtrudeMode::NewBody, q, {5, 5}); if (!pad) return m;
    if (q.host == UNION) { M_.sb = addRect(M_, 30, 10, 60, 25, "SB"); if (!pushPad(M_, M_.sb, q.tB, ExtrudeMode::Union, q, {45, 17})) return m; }
    if (q.fillet) {
        std::vector<TopoDS_Edge> picks;
        for (TopExp_Explorer ex(doc.getBody(M_.bid), TopAbs_EDGE); ex.More(); ex.Next()) {
            TopoDS_Edge e = TopoDS::Edge(ex.Current()); BRepAdaptor_Curve c(e); if (c.GetType() != GeomAbs_Line) continue;
            gp_Pnt a = c.Value(c.FirstParameter()), b = c.Value(c.LastParameter());
            if (std::abs(a.X() - W) < 1e-6 && std::abs(b.X() - W) < 1e-6 && std::abs(a.Y() - b.Y()) < 1e-6 && std::abs(std::abs(a.Z() - b.Z()) - T) < 1e-6 && (std::abs(a.Y()) < 1e-6 || std::abs(a.Y() - H) < 1e-6)) { bool dup = false; for (auto& p : picks) if (p.IsSame(e)) dup = true; if (!dup) picks.push_back(e); }
        }
        if (picks.size() != 2) { M_.buildErr = "fillet picks=" + std::to_string(picks.size()); return m; }
        auto f = std::make_unique<FilletOp>(); f->setBody(M_.bid); f->setEdges(picks); f->setRadius(q.R); f->setSourceSketch(M_.s1);
        if (!M_.hist.pushOperation(std::move(f), doc)) { M_.buildErr = "fillet failed"; return m; }
    }
    if (q.host == CHAMFER || q.host == CHAMFERONLY) {
        std::vector<TopoDS_Edge> picks;
        for (TopExp_Explorer ex(doc.getBody(M_.bid), TopAbs_EDGE); ex.More(); ex.Next()) {
            TopoDS_Edge e = TopoDS::Edge(ex.Current()); BRepAdaptor_Curve c(e); if (c.GetType() != GeomAbs_Line) continue;
            gp_Pnt a = c.Value(c.FirstParameter()), b = c.Value(c.LastParameter());
            if (std::abs(a.X() - W) < 1e-6 && std::abs(b.X() - W) < 1e-6 && std::abs(a.Z() - zt) < 1e-6 && std::abs(b.Z() - zt) < 1e-6 && std::abs(std::abs(a.Y() - b.Y()) - H) < 1e-6) { bool dup = false; for (auto& p : picks) if (p.IsSame(e)) dup = true; if (!dup) picks.push_back(e); }
        }
        if (picks.size() != 1) { M_.buildErr = "chamfer picks=" + std::to_string(picks.size()); return m; }
        auto c = std::make_unique<ChamferOp>(); c->setBody(M_.bid); c->setEdges(picks); c->setDistance(6.0); c->setSourceSketch(M_.s1);
        if (!M_.hist.pushOperation(std::move(c), doc)) { M_.buildErr = "chamfer failed"; return m; }
    }
    auto face = [&](double x, double y, double z, gp_Dir* n = nullptr) { return faceAtPoint(doc.getBody(M_.bid), gp_Pnt(x, y, z), n); };
    gp_Dir up(0, 0, 1), east(1, 0, 0);
    switch (q.host) {
    case TOP: case UNION: case TWOSK: {
        TopoDS_Face f = face(10, 15, zt, &up); if (f.IsNull()) { M_.buildErr = "no top face"; return m; }
        M_.s2 = sketchOnFace(M_, f, M_.s1, 0, 10, 15, zt, 4, 5, "S2");
        if (q.host == TWOSK) { TopoDS_Face f2 = face(25, 20, zt, &up); if (f2.IsNull()) { M_.buildErr = "no top face 2"; return m; } M_.s4 = sketchOnFace(M_, f2, M_.s1, 0, 25, 20, zt, 3, 3, "S2b"); }
        break; }
    case CHAMFERONLY: break;
    case CHAMFER: {
        TopoDS_Face f = face(W - 3, 15, zt - 3); if (f.IsNull()) { M_.buildErr = "no chamfer face"; return m; }
        M_.s2 = sketchOnFace(M_, f, -1, 0, W - 3, 15, zt - 3, 1.5, 2, "S2"); break; }
    case WALL: {
        TopoDS_Face f = face(W, 15, 5, &east); if (f.IsNull()) { M_.buildErr = "no wall face"; return m; }
        M_.s2 = sketchOnFace(M_, f, M_.s1, 1, W, 15, 5, 3, 4, "S2"); break; }
    case FLOOR: {
        TopoDS_Face f = face(10, 15, zt, &up); if (f.IsNull()) { M_.buildErr = "no top face"; return m; }
        M_.s2 = sketchOnFace(M_, f, M_.s1, 0, 10, 15, zt, 4, 5, "S2");
        TopoDS_Face fl = face(10, 15, zt - 5, &up); if (fl.IsNull()) { M_.buildErr = "no pocket floor"; return m; }
        M_.s4 = sketchOnFace(M_, fl, M_.s2, 0, 10, 15, zt - 5, 1.5, 2, "S4"); break; }
    case BOSSCHAIN: {
        TopoDS_Face f = face(10, 15, zt, &up); if (f.IsNull()) { M_.buildErr = "no top face"; return m; }
        // boss sketch on the pad top, pad it 4 (Union); host = S1's end cap
        gp_Pln pl = planeFromPickedFace(f, doc.getBody(M_.bid)); auto s = std::make_shared<Sketch>(); s->setPlane(pl); s->setSourceBody(M_.bid); s->setSourceFace(f);
        glm::vec2 a = toLocal(pl, 25, 10, zt), b = toLocal(pl, 35, 20, zt); s->addRectangle(a, b); M_.sb = doc.addSketch(s, "SB");
        HostRef ref; ref.hostSketch = M_.s1; { auto hs = doc.getSketch(M_.s1); gp_Dir n = hs->getPlane().Axis().Direction(); double base = along(hs->getPlane().Location(), n), w0 = along(pl.Location(), n); ref.side = 1; ref.capH0 = capH(*pad, 1); ref.off0 = w0 - (base + ref.capH0); }
        M_.hosts[M_.sb] = ref;
        auto e = std::make_unique<ExtrudeOp>(); e->setProfile(regionAt(*s, (a.x + b.x) / 2, (a.y + b.y) / 2)); e->setDistance(4); e->setMode(ExtrudeMode::Union); e->setTargetBody(M_.bid); e->setSketchSource(M_.sb);
        if (!M_.hist.pushOperation(std::move(e), doc)) { M_.buildErr = "boss failed"; return m; }
        TopoDS_Face f2 = face(10, 15, zt, &up); M_.s2 = sketchOnFace(M_, f2, M_.s1, 0, 10, 15, zt, 4, 5, "S2");
        TopoDS_Face bt = face(30, 15, zt + 4, &up); if (bt.IsNull()) { M_.buildErr = "no boss top"; return m; }
        M_.s3 = sketchOnFace(M_, bt, M_.sb, 0, 30, 15, zt + 4, 2, 2, "S3"); break; }
    }
    if (q.move && M_.buildErr.empty()) {
        gp_Trsf t; t.SetTranslation(gp_Vec(100, 50, 0));
        auto tr = std::make_unique<TransformOp>(); tr->setBodyId(M_.bid); tr->setType(TransformType::Translate); tr->setTranslation(100, 50, 0);
        if (!M_.hist.pushOperation(std::move(tr), doc)) { M_.buildErr = "body move failed"; return m; }
        for (int sid : {M_.s1, M_.s2}) { auto st = std::make_unique<SketchTransformOp>(); st->setSketch(sid); st->setTransform(t); if (!M_.hist.pushOperation(std::move(st), doc)) { M_.buildErr = "sketch move failed"; return m; } }
    }
    return m;
}

// ---- judge ----
struct Row { std::string cas, mode, res, note; };
static std::vector<Row> g_rows;
static const char* MODES[] = {"off(today)", "B-composed(real hook)", "B-naive(spike1 formula)", "B-composed,no profile rebuild"};

static bool judge(const std::string& tag, M& m, M* ref, bool replayOk, std::string& detail) {
    int b = topBody(m.doc); TopoDS_Shape s = m.doc.getBody(b); char buf[400]; bool ok = replayOk;
    bool valid = BRepCheck_Analyzer(s).IsValid(); int sol = cnt(s, TopAbs_SOLID), sh = cnt(s, TopAbs_SHELL);
    double v = vol(s), rv = ref ? vol(ref->doc.getBody(topBody(ref->doc))) : -1; double err = rv > 0 ? 100 * std::abs(v - rv) / rv : -1;
    bool ce = ref ? cylEq(cylList(s), cylList(ref->doc.getBody(topBody(ref->doc)))) : false;
    ok = ok && valid && sol == 1 && sh == 1 && err >= 0 && err < 0.1 && ce;
    std::snprintf(buf, sizeof buf, "replayOk=%d valid=%d solids=%d shells=%d vol=%.3f fresh=%.3f err=%.4f%% cylEq=%d", (int)replayOk, (int)valid, sol, sh, v, rv, err, (int)ce); detail = buf;
    if (!ce && ref) detail += "\n        got   " + fmtCyl(cylList(s)) + "\n        fresh " + fmtCyl(cylList(ref->doc.getBody(topBody(ref->doc))));
    std::printf("---- %s -> %s\n        %s\n", tag.c_str(), ok ? "PASS" : "FAIL", detail.c_str()); return ok;
}

using Edit = std::function<bool(M&)>;
static Edit setT(double T) { return [T](M& m) { dynamic_cast<ExtrudeOp*>(const_cast<Operation*>(m.hist.getStep(0)))->setDistance(T); return m.hist.editStep(0, m.doc, true); }; }
static Edit setDraft(double a) { return [a](M& m) { dynamic_cast<ExtrudeOp*>(const_cast<Operation*>(m.hist.getStep(0)))->setDraftAngle(a); return m.hist.editStep(0, m.doc, true); }; }
static Edit setW(double from, double to) { return [from, to](M& m) { moveX(m, from, to); CascadeResult cr = cascade(m, m.s1); return cr.ok && cr.disabled == 0; }; }

static bool runCase(const std::string& cas, int mode, const Q& base, const Q& fin, const Edit& edit, const std::function<void(M&)>& pre = nullptr) {
    g_mode = mode; g_note.clear(); g_extrudeHook = hook;
    auto m = build(base); if (!m->buildErr.empty()) { std::printf("%s SKIP(base) %s\n", cas.c_str(), m->buildErr.c_str()); g_rows.push_back({cas, MODES[mode], "SKIP", m->buildErr}); return false; }
    auto ref = build(fin); if (!ref->buildErr.empty()) { std::printf("%s SKIP(fresh) %s\n", cas.c_str(), ref->buildErr.c_str()); g_rows.push_back({cas, MODES[mode], "SKIP", ref->buildErr}); return false; }
    g_m = m.get(); if (pre) pre(*m); g_note.clear();
    bool ok = edit(*m); double z2 = m->doc.getSketch(m->s2)->getPlane().Location().Z();
    std::string tag = cas + " [" + MODES[mode] + "]", d; char n[100]; std::snprintf(n, sizeof n, "S2 plane z=%.3f", z2);
    bool pass = judge(tag + "  " + n + g_note, *m, ref.get(), ok, d);
    g_rows.push_back({cas, MODES[mode], pass ? "PASS" : "FAIL", std::string(n) + g_note + " | " + d}); return pass;
}

int main(int argc, char** argv) {
    setvbuf(stdout, nullptr, _IONBF, 0);
    if (argc > 1) { g_mode = 0; g_extrudeHook = hook; for (double T : {10.0, 15.0, 20.0}) { Q c; c.host = CHAMFER; c.T = T; auto m = build(c); std::printf("DBG chamfer-host T=%.0f err='%s' steps=%d bodyVol=%.3f cylFaces=%zu S2 plane loc=(%.2f,%.2f,%.2f) n=(%.2f,%.2f,%.2f) note=%s\n", T, m->buildErr.c_str(), m->hist.stepCount(), vol(m->doc.getBody(m->bid)), cylList(m->doc.getBody(m->bid)).size(), m->doc.getSketch(m->s2)->getPlane().Location().X(), m->doc.getSketch(m->s2)->getPlane().Location().Y(), m->doc.getSketch(m->s2)->getPlane().Location().Z(), m->doc.getSketch(m->s2)->getPlane().Axis().Direction().X(), m->doc.getSketch(m->s2)->getPlane().Axis().Direction().Y(), m->doc.getSketch(m->s2)->getPlane().Axis().Direction().Z(), m->note.c_str()); } return 0; }
    Q b, f;
    // ---------------- U1: extrude directions ----------------
    Q sb; sb.dir = ExtrudeDirection::Symmetric; Q sf = sb; sf.T = 20;
    for (int md : {0, 1, 3}) runCase("U1a Symmetric pad 10->20, sketch on +cap", md, sb, sf, setT(20));
    { Q cn; cn.dir = ExtrudeDirection::Custom; auto a = build(cn); Q nn; auto c = build(nn); std::printf("---- U1b Custom direction: pad volume %.3f vs Normal %.3f (equal => Custom == Normal today; ExtrudeOp has no custom vector)\n", vol(a->doc.getBody(a->bid)), vol(c->doc.getBody(c->bid))); g_rows.push_back({"U1b Custom direction", "-", "N-A", "Custom==Normal in ExtrudeOp::execute; no vector API"}); }
    // ---------------- U2: draft ----------------
    Q db; db.draft = 5; Q df = db; df.T = 20; Q da = db; da.draft = 10;
    for (int md : {0, 1}) runCase("U2a draft 5deg pad 10->20", md, db, df, setT(20));
    for (int md : {0, 1}) runCase("U2b edit draft 5->10deg (cap must not move)", md, db, da, setDraft(10));
    // ---------------- U3: chamfer-face host ----------------
    Q cb; cb.host = CHAMFER; Q cf = cb; cf.T = 20;
    for (int md : {0, 1}) runCase("U3 sketch on CHAMFER face, pad 10->20", md, cb, cf, setT(20));
    { Q c15 = cb; c15.T = 15; for (int md : {0, 1}) runCase("U3d sketch on CHAMFER face, pad 10->15 (no chamfer migration)", md, cb, c15, setT(15)); }
    {   const double u3T = std::getenv("U3B_T") ? std::atof(std::getenv("U3B_T")) : 20.0;
    // what could name the chamfer face?
        g_mode = 0; auto m = build(cb); if (m->buildErr.empty()) {
            Operation* pkop = const_cast<Operation*>(m->hist.getStep(m->hist.currentStep())); m->doc.setReplaying(true); pkop->undo(m->doc);
            TopoDS_Shape body = m->doc.getBody(m->bid); TopTools_IndexedMapOfShape fm; TopExp::MapShapes(body, TopAbs_FACE, fm); std::vector<TopoDS_Face> faces; for (int i = 1; i <= fm.Extent(); ++i) faces.push_back(TopoDS::Face(fm(i)));
            TopoDS_Face cf0 = m->doc.getSketch(m->s2)->getSourceFace(); auto s1 = m->doc.getSketch(m->s1); std::vector<FaceAnchor::SketchRef> sks{{m->s1, s1.get()}}; auto an = FaceAnchor::compute(faces, sks);
            const char* kn[] = {"None", "Wall", "Cyl", "CurveWall", "Cap"}; int idx = -1; for (int i = 1; i <= fm.Extent(); ++i) if (fm(i).IsSame(cf0)) idx = i - 1;
            int ids = 0; std::string idlist; if (auto* map = m->doc.bodyFaceIds(m->bid)) { auto* v = materializr::topo::idsFor(*map, cf0); if (v) { ids = (int)v->size(); for (int x : *v) idlist += std::to_string(x) + ","; } }
            std::printf("---- U3b naming the chamfer face: FaceAnchor kind=%s ; face-lineage ids on that face = %d [%s]\n", idx >= 0 ? kn[(int)an[idx].kind] : "?", ids, idlist.c_str());
            // stability of that id across an upstream edit (real replay), in a scratch copy
            pkop->execute(m->doc); m->doc.setReplaying(false);
            g_extrudeHook = hook; g_mode = 0; g_m = m.get(); bool ok = setT(u3T)(*m); std::string after; int found = 0;
            if (auto* map = m->doc.bodyFaceIds(m->bid)) for (TopExp_Explorer ex(m->doc.getBody(m->bid), TopAbs_FACE); ex.More(); ex.Next()) { auto* v = materializr::topo::idsFor(*map, ex.Current()); if (v && !idlist.empty()) for (int x : *v) if (std::to_string(x) + "," == idlist.substr(0, idlist.find(',') + 1)) { ++found; BRepAdaptor_Surface s(TopoDS::Face(ex.Current())); gp_Dir nn = s.Plane().Axis().Direction(); GProp_GProps gg; BRepGProp::SurfaceProperties(ex.Current(), gg); gp_Pnt cg = gg.CentreOfMass(); char t[200]; std::snprintf(t, sizeof t, "id %d -> planar face normal(%.2f,%.2f,%.2f) centroid(%.2f,%.2f,%.2f) x+z=%.2f", x, nn.X(), nn.Y(), nn.Z(), cg.X(), cg.Y(), cg.Z(), cg.X() + cg.Z()); after = t; } }
            { Q cfx = cb; cfx.T = u3T; auto fr = build(cfx); gp_Pnt c2(0,0,0); if (fr->buildErr.empty()) { Operation* pk2 = const_cast<Operation*>(fr->hist.getStep(fr->hist.currentStep())); fr->doc.setReplaying(true); pk2->undo(fr->doc); TopoDS_Face f2 = faceAtPoint(fr->doc.getBody(fr->bid), gp_Pnt(cfx.W - 3, 15, cfx.T - 3)); GProp_GProps g2; BRepGProp::SurfaceProperties(f2, g2); c2 = g2.CentreOfMass(); std::printf("        fresh chamfer face centroid(%.2f,%.2f,%.2f) x+z=%.2f\n", c2.X(), c2.Y(), c2.Z(), c2.X() + c2.Z()); } }
            std::printf("        after pad 10->T replay(ok=%d): faces carrying the first id = %d  %s\n", (int)ok, found, after.c_str());
            g_rows.push_back({"U3b chamfer-face naming", "-", "INFO", std::string("FaceAnchor=") + (idx >= 0 ? kn[(int)an[idx].kind] : "?") + " lineageIds=" + idlist + " after edit: " + after}); } }
    {   // U3c side finding: chamfer on the TOP rim edge, pad length edited (EdgeAnchor Rim = nearest h). Expected chamfer-face centroid z = T-1.
        std::string line;
        for (double T2 : {12.0, 15.0, 19.0, 20.0, 25.0}) {
            g_mode = 0; g_extrudeHook = hook; Q c0; c0.host = CHAMFERONLY; auto m = build(c0); if (!m->buildErr.empty()) continue;
            g_m = m.get(); bool ok = setT(T2)(*m); double cz = -1;
            for (TopExp_Explorer ex(m->doc.getBody(m->bid), TopAbs_FACE); ex.More(); ex.Next()) { BRepAdaptor_Surface sf(TopoDS::Face(ex.Current())); if (sf.GetType() != GeomAbs_Plane) continue; gp_Dir nn = sf.Plane().Axis().Direction(); if (std::abs(std::abs(nn.X()) - 0.7071) < 0.01 && std::abs(std::abs(nn.Z()) - 0.7071) < 0.01) { GProp_GProps g; BRepGProp::SurfaceProperties(ex.Current(), g); cz = g.CentreOfMass().Z(); } }
            char t[120]; std::snprintf(t, sizeof t, " T=%.0f: chamfer face z=%.2f (expected %.2f) %s;", T2, cz, T2 - 3, std::abs(cz - (T2 - 3)) < 0.01 ? "ok" : "MIGRATED"); line += t; (void)ok;
        }
        std::printf("---- U3c chamfer on TOP rim edge, pad 10->T (real editStep, no host hook involved):%s\n", line.c_str()); g_rows.push_back({"U3c top-rim chamfer follows pad length", "-", "INFO", line}); }
    // ---------------- U4: wall host ----------------
    Q wb; wb.host = WALL; Q wf = wb; wf.W = 60;
    for (int md : {0, 1}) runCase("U4 sketch on WALL x=W, width 40->60", md, wb, wf, setW(40, 60));
    // ---------------- U5: pocket floor / boolean ----------------
    Q fb; fb.host = FLOOR; Q ff = fb; ff.T = 20;
    for (int md : {0, 1, 2}) runCase("U5a sketch on POCKET FLOOR (2-level chain), pad 10->20", md, fb, ff, setT(20));
    Q ub; ub.host = UNION; Q uf = ub; uf.T = 20; uf.tB = 10;
    for (int md : {0, 1}) runCase("U5b sketch on face of UNION of two pads, edit pad A 10->20 (B stays 10)", md, ub, uf, [](M& m) { dynamic_cast<ExtrudeOp*>(const_cast<Operation*>(m.hist.getStep(0)))->setDistance(20); return m.hist.editStep(0, m.doc, true); });
    // ---------------- U6: chains ----------------
    Q bc; bc.host = BOSSCHAIN; Q bcf = bc; bcf.T = 20;
    for (int md : {0, 2, 1}) runCase("U6a boss chain: S3 on boss top on pad top, pad 10->20", md, bc, bcf, setT(20));
    Q tw; tw.host = TWOSK; Q twf = tw; twf.T = 20;
    for (int md : {0, 1}) runCase("U6b two sketches on the same host cap, pad 10->20", md, tw, twf, setT(20));
    {   // U6c suppress then re-enable the boss
        g_mode = 1; g_extrudeHook = hook; g_note.clear(); auto m = build(bc); auto ref = build(bc); g_m = m.get();
        int bossIdx = -1; for (int i = 0; i < m->hist.stepCount(); ++i) { auto* e = dynamic_cast<ExtrudeOp*>(const_cast<Operation*>(m->hist.getStep(i))); if (e && e->getSketchId() == m->sb) bossIdx = i; }
        double zS3a = m->doc.getSketch(m->s3)->getPlane().Location().Z();
        bool sup = m->hist.setStepEnabled(bossIdx, false, m->doc); double vSup = vol(m->doc.getBody(topBody(m->doc)));
        bool en = m->hist.setStepEnabled(bossIdx, true, m->doc); std::string d; bool pass = judge("U6c suppress boss then re-enable (compare to untouched build)  S3 z " + std::to_string(zS3a) + "->" + std::to_string(m->doc.getSketch(m->s3)->getPlane().Location().Z()) + g_note, *m, ref.get(), en, d);
        char t[200]; std::snprintf(t, sizeof t, "suppress ok=%d volume while suppressed=%.3f (full model %.3f); re-enable ok=%d | %s", (int)sup, vSup, vol(ref->doc.getBody(topBody(ref->doc))), (int)en, d.c_str()); g_rows.push_back({"U6c suppress+re-enable host of S3", MODES[1], pass ? "PASS" : "FAIL", t}); }
    // ---------------- U7: move / detach ----------------
    Q mv; mv.move = true; Q mvf = mv; mvf.T = 20;
    for (int md : {0, 1}) runCase("U7a body moved (TransformOp + SketchTransformOp) then pad 10->20", md, mv, mvf, setT(20));
    {   // U7b rigid-motion invariance of the composed formula, real hook called directly on rotated+translated planes
        g_mode = 1; g_extrudeHook = hook; auto m = build(b); g_m = m.get(); gp_Trsf t; t.SetRotation(gp_Ax1(gp_Pnt(3, 4, 5), gp_Dir(1, 2, 3)), 0.9); gp_Trsf tt; tt.SetTranslation(gp_Vec(7, -2, 11)); t = tt * t;
        for (int sid : {m->s1, m->s2}) { auto sk = m->doc.getSketch(sid); gp_Pln p = sk->getPlane(); p.Transform(t); sk->setPlane(p); }
        gp_Pnt before = m->doc.getSketch(m->s2)->getPlane().Location(); g_note.clear();
        auto* pk = dynamic_cast<ExtrudeOp*>(const_cast<Operation*>(m->hist.getStep(m->hist.stepCount() - 1))); hook(m->doc, m->s2, *pk); bool noMove = g_note.empty() && before.Distance(m->doc.getSketch(m->s2)->getPlane().Location()) < 1e-9;
        auto* pad = dynamic_cast<ExtrudeOp*>(const_cast<Operation*>(m->hist.getStep(0))); pad->setDistance(20); hook(m->doc, m->s2, *pk);
        gp_Pnt exp = gp_Pnt(10, 15, 20); exp.Transform(t); gp_Pln np = m->doc.getSketch(m->s2)->getPlane(); double dn = std::abs(gp_Vec(exp, np.Location()).Dot(gp_Vec(np.Axis().Direction())));
        std::printf("---- U7b rigid-motion invariance (real hook, rotated+translated S1/S2): no-op when unchanged=%d ; after pad 10->20 plane offset from expected = %.2e along its normal\n", (int)noMove, dn);
        g_rows.push_back({"U7b rigid-motion invariance", MODES[1], (noMove && dn < 1e-6) ? "PASS" : "FAIL", "unchanged=>no-op:" + std::to_string(noMove) + " err=" + std::to_string(dn)}); }
    {   g_mode = 1; g_extrudeHook = hook; g_note.clear(); auto m = build(b); g_m = m.get(); m->doc.getSketch(m->s2)->setDetachedFromBody(true); g_note.clear(); bool ok = setT(20)(*m);
        double z = m->doc.getSketch(m->s2)->getPlane().Location().Z(); bool skipped = g_note.empty() && std::abs(z - 10) < 1e-9;
        std::printf("---- U7c DETACHED S2, pad 10->20 (real hook): replayOk=%d S2 plane z=%.3f hook notes='%s' -> %s (detached sketch left alone = today's behaviour by design)\n", (int)ok, z, g_note.c_str(), skipped ? "PASS (hook skipped)" : "FAIL");
        g_rows.push_back({"U7c detached sketch ignored by hook", MODES[1], skipped ? "PASS" : "FAIL", "plane z=" + std::to_string(z)}); }
    {   // U8: real forward-compat check. The CURRENT reader plays the role of an "older reader" meeting a file written by the new code with an extra HOST line inside the sketch block.
        g_mode = 0; g_extrudeHook = nullptr; auto m = build(b); g_m = m.get();
        const std::string path = "/private/tmp/claude-501/-Users-laptop-Documents-Coding-projects-EasyCad/66eff2f3-0d62-4068-892a-b27c38e705e6/scratchpad/spike2_u8.mzr";
        ProjectHistory ph = captureHist(*m); auto sres = ProjectIO::save(path, m->doc, &ph); bool saved = sres.success;
        std::system(("gunzip -c '" + path + "' > '" + path + ".txt'").c_str()); std::ifstream in(path + ".txt"); std::string all((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>()); in.close();
        std::string startTok = "SKETCH_START " + std::to_string(m->s2) + " "; size_t a = all.find(startTok), pl = a == std::string::npos ? a : all.find("\nPLANE ", a), eol = pl == std::string::npos ? pl : all.find('\n', pl + 1);
        bool inserted = eol != std::string::npos; if (inserted) all.insert(eol + 1, "HOST 0 1 1 10 0 HOSTFUTURE_EXTRA_FIELD\n");
        std::string p2 = path + ".host"; { std::ofstream out(p2 + ".txt"); out << all; } std::system(("gzip -c '" + p2 + ".txt' > '" + p2 + "'").c_str());
        auto loadOne = [&](const std::string& f, std::string& d) { auto m2 = std::make_unique<M>(); ProjectHistory lh; auto lr = ProjectIO::load(f, m2->doc, &lh); int baked = 0; if (lr.success) { rebuildHist(*m2, lh, baked); for (int sid : m2->doc.getAllSketchIds()) ensureSourceFace(m2->doc, sid); }
            char t[300]; auto sk = lr.success ? m2->doc.getSketch(m->s2) : nullptr; std::snprintf(t, sizeof t, "load.success=%d sketches=%zu S2.plane.z=%.3f S2.points=%zu historySteps=%zu bakedSteps=%d bodyVol=%.3f", (int)lr.success, m2->doc.getAllSketchIds().size(), sk ? sk->getPlane().Location().Z() : -1.0, sk ? sk->getPoints().size() : 0, lh.steps.size(), baked, lr.success && !m2->doc.getAllBodyIds().empty() ? vol(m2->doc.getBody(topBody(m2->doc))) : -1.0); d = t; return lr.success; };
        std::string d0, d1; bool ok0 = loadOne(path, d0), ok1 = inserted && loadOne(p2, d1);
        std::printf("---- U8 forward-compat (file written with an extra HOST line inside S2's sketch block, read by today's reader): saved=%d inserted=%d\n        no-HOST file : %s\n        with-HOST    : %s\n", (int)saved, (int)inserted, d0.c_str(), d1.c_str());
        g_rows.push_back({"U8 unknown HOST line ignored by current reader", "-", (ok0 && ok1 && d0 == d1) ? "PASS" : "FAIL", d1}); }
    // ---------------- summary ----------------
    std::printf("\n=== SUMMARY ===\n"); for (auto& r : g_rows) std::printf("%-78s %-30s %s\n", r.cas.c_str(), r.mode.c_str(), r.res.c_str());
    return 0;
}
