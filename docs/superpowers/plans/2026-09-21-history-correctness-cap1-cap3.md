# History Correctness (CAP-1, CAP-2, CAP-3, CAP-7) Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Make an edit to an earlier step (pad length, sketch size) re-resolve every downstream step correctly, also after save/reload, and make any step that cannot follow visibly flagged, guarded by acceptance tests that run in `ctest`.

**Architecture:** Sketches drawn on an extrude cap or side wall remember their host (design B from the spike): the plane is re-derived from the host cap position inside `ExtrudeOp::execute` before the profile is rebuilt. The reload-only saved-footprint fallbacks that misfire on a legitimate resize (ballooned region, partial seed match, no seeds) are confined to the load-time rebuild, and a step whose recorded sketch region is gone from a multi-region sketch keeps its last good profile and is flagged, identically in-session and after reload. `EdgeAnchor` Rim anchors record which side of the sketch plane they sit on so the nearest-height tie can no longer flip to the bottom rim. Degraded steps get a queryable `Operation::status()` shown on the history row.

**Tech Stack:** C++17, OpenCASCADE 7.9/8.0, Google Test via `ctest`, CMake.

**Spec:** `docs/superpowers/specs/spec-onshape-grade-history/SPEC.md` with companions `acceptance-cases.md` and `brownfield.md` (section "CAP-1 spike 2 result" holds the corrected design). Probes that this plan ports: `docs/superpowers/specs/spec-onshape-grade-history/probes/`.

**Scope of this plan.** It covers the history-correctness slice only: CAP-1, CAP-2, CAP-3 and CAP-7. CAP-4 (labeled history), CAP-5 (Onshape-style feature list UI with the draggable rollback bar), CAP-6 (live direct edit) and CAP-8 (version snapshots with history) are independent subsystems and get their own plans later. `PushPullOp` sketch consumption is deliberately NOT changed here (see "Decisions and known gaps" at the end).

## Global Constraints

Copied from the spec's Constraints section and from `_bmad-output/project-context.md`; every task's requirements include this section.

- Replay is deterministic: after reload it must produce the same geometry as in-session. Any "saved footprint" or cached state that changes replay results is out.
- Old `.mzr` and `.materializr` project files keep opening with full editable history; new fields (labels, face attachments) must default sanely when absent.
- A degraded or failed step is never signalled only via stderr or logs; it is visible on the step in the UI and queryable from the core API.
- Follow the C++ rules in `../../../_bmad-output/project-context.md` (OCCT exceptions are not `std::exception`, implicit TShape sharing, four-compiler portability).
- Steps stay serializable and addressable by stable id, so later assemblies, scan reverse-engineering and AI tools can drive the same history.
- C++17 only, portable across GCC, MSVC, AppleClang and NDK clang. Code lives in `namespace materializr`; files PascalCase, types PascalCase, methods and variables camelCase, members `m_`-prefixed. No auto-formatter exists: match the surrounding file's style and comment density.
- OCCT exceptions derive from `Standard_Failure`, not `std::exception`: wrap kernel calls in `catch (...)` or `catch (const Standard_Failure&)`. `TopoDS_Shape` copies share the `TShape`; deep-copy with `BRepBuilderAPI_Copy` before mutating.
- `core/` and `modeling/` must not include ImGui or OpenGL. `ui/` reads modeling state only through its public API.
- Repo gates in `.github/workflows/checks.yml` apply to every file this plan adds or edits: no em-dashes anywhere (use a hyphen), no `Build()` after a two-shape `BRepAlgoAPI_Cut/Fuse/Common` constructor, and no new display-unit sites that `tools/units_audit.py` would report (status strings must not contain formatted lengths).
- Every correctness fix ships with a regression test. `ctest` must pass on every commit.

## Build and test commands (this repo)

The build tree used by the spikes is `build_new` (CMake cache has `BUILD_TESTS=ON`, `CMAKE_BUILD_TYPE=Release`). Test executables land in `build_new/tests/`.

```bash
cd "/Users/laptop/Documents/Coding projects/Materialzr/materializr"
cmake --build build_new -j"$(sysctl -n hw.ncpu)" --target <test_target>   # build one suite
./build_new/tests/<test_target>                                          # run it
./build_new/tests/<test_target> --gtest_filter='Suite.Case'              # run one case
ctest --test-dir build_new --output-on-failure                           # full suite
```

**Stale library warning.** `build_new/tests/libmaterializr_core.a` was found stale (dated before `Document.h` and `Sketch.h` changes) and produced a bogus SIGSEGV in `editStep`. Task 0 rebuilds it. If a suite ever crashes in `editStep` right after a header change, rebuild `materializr_core` first: `cmake --build build_new --target materializr_core`.

New source files must be added to BOTH source lists: the app list in the root `CMakeLists.txt` (next to `src/modeling/FaceAnchor.cpp`, ~line 313) and the `materializr_core` list in `tests/CMakeLists.txt` (next to `${CMAKE_SOURCE_DIR}/src/modeling/FaceAnchor.cpp`, ~line 95).

## File Structure

| File | Responsibility |
|---|---|
| `tests/history_torture.h` (new) | Torture model builder, edit helpers, headless mirrors of `Application` capture/rebuild/cascade, and the fresh-build oracle |
| `tests/test_history_torture.cpp` (new) | Acceptance cases E1, E1c (in-session shrink, checkpoint), E2, E2b, E3, E5, H1 (three widths), H1c (two shrinks), H2, H5 |
| `tests/test_extrude_recovered_profile.cpp` | Balloon, partial seed match and no-seed cases after reload, the existing seed-miss case (H8 after a reload), its in-session twin and the single-region move (CAP-2, CAP-3) |
| `tests/test_sketch_host.cpp` (new) | Host capture/apply, caps registry, bottom cap, symmetric, chain, suppressed and detached hosts, reload, wall host |
| `tests/test_sketch_host_io.cpp` (new) | `HOST` line round trip, old-format compatibility |
| `tests/test_edge_anchor_side.cpp` (new) | Rim anchor side, serialization compatibility |
| `tests/test_history_flags.cpp` (new) | The three step-status flags |
| `src/modeling/SketchHost.h`, `SketchHost.cpp` (new) | `SketchHost` value type, `matchSourceFace` / `bindSketchSourceFace`, `captureSketchHost`, `applySketchHost` |
| `src/modeling/ExtrudeOp.h/.cpp` | Load-time rebuild flag, caps publishing, host hook, status notes |
| `src/modeling/EdgeAnchor.h/.cpp` | Rim `side` |
| `src/modeling/Sketch.h` | `SketchHost m_host` accessors |
| `src/core/Document.h/.cpp` | Transient per-sketch cap registry |
| `src/core/Operation.h` | `status()` / `setStatus()` |
| `src/io/ProjectIO.cpp`, `src/modeling/SketchEditOp.cpp` | `HOST` line in all three sketch writers and the parser |
| `src/app/Application.cpp`, `Application_InteractiveOps.cpp` | Capture on sketch-on-face, shared face matcher, cascade toast |
| `src/ui/HistoryPanel.cpp` | Show `[!]` and tooltip for a step status |

## Task 0: Preflight

**Files:** none modified.

- [ ] **Step 1: Branch off the current HEAD**

```bash
cd "/Users/laptop/Documents/Coding projects/Materialzr/materializr"
git status --short | head        # only untracked dirs expected (build_new, .agents, docs/superpowers, docs/superpowers/specs)
git switch -c feature/history-correctness
```

- [ ] **Step 2: Rebuild the core library and confirm a green baseline**

```bash
cmake --build build_new -j"$(sysctl -n hw.ncpu)"
ctest --test-dir build_new --output-on-failure 2>&1 | tail -15
```

Expected: the suite passes. If any suite fails before you change anything, record the names and do not fix them in this plan; they are the baseline for Task 10.

## Task 1: Acceptance-test scaffold (CAP-7) with the failing cases

Port the probes into gtests. The helper header carries the model builder, the edits, the headless mirrors of the `Application` history functions (those live in the UI-bound `Application` TU that `materializr_core` does not contain; `test_reload_edit.cpp` follows the same convention) and the fresh-build oracle.

**Files:**
- Create: `tests/history_torture.h`
- Create: `tests/test_history_torture.cpp`
- Modify: `tests/CMakeLists.txt` (append at the end of the file)

**Interfaces:**
- Produces (used by every later suite): `torture::Params`, `torture::Model`, `torture::build(const Params&)`, `torture::setWidth(Model&, double)`, `torture::setPadLength(Model&, double)`, `torture::cascadeSketchEdit(Model&, int)`, `torture::saveAndReload(Model&, const std::string& tag)`, `torture::matchesFresh(Model&, const Params&)`, `torture::planeFromPickedFace`, `torture::toLocal`, `torture::regionAt`, `torture::vol`, `torture::inAt`.

- [ ] **Step 1: Create the helper header**

`tests/history_torture.h`:

```cpp
#pragma once
//
// Shared torture-model builder and oracle for the history-correctness suite
// (spec: docs/superpowers/specs/spec-onshape-grade-history/, cases in
// acceptance-cases.md). Included by tests/test_history_torture.cpp and the
// later host / flag / anchor suites.
//
// Application::captureProjectHistory, rebuildHistoryFromProject and
// cascadeFromSketchEdit live in the UI-bound Application TU, which is not in
// materializr_core. Like test_reload_edit.cpp, this header therefore carries
// headless mirrors of them. If one of those Application functions changes,
// update the mirror here in the same commit.

#include "core/Document.h"
#include "core/History.h"
#include "io/ProjectIO.h"
#include "modeling/ChamferOp.h"
#include "modeling/ExtrudeOp.h"
#include "modeling/FilletOp.h"
#include "modeling/OperationFactory.h"
#include "modeling/ReplayOp.h"
#include "modeling/Sketch.h"
#include "modeling/SketchPlaneAxis.h"
#include "test_tmp_path.h"

#include <gtest/gtest.h>
#include <BRepAdaptor_Curve.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRepBndLib.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepClass3d_SolidClassifier.hxx>
#include <BRepGProp.hxx>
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
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace torture {

using namespace materializr;

constexpr double kPocketR = 4.0;
constexpr double kPocketD = 5.0;
constexpr double kPi = 3.14159265358979323846;

// The model: S1 = W x H rectangle (or notched outline), Pad T, optional boss,
// Fillet r=R on the two vertical edges at x=W, optional Chamfer on the top rim
// edge at x=W, S2 = circle dia 8 at (10,15) on the top face, Pocket depth 5.
struct Params {
    double W = 40, T = 10, H = 30, R = 3;
    bool fillet = true;
    bool notch = false;
    bool boss = false;
    bool chamfer = false;       // chamfer on the top rim edge at x=W (distance 6)
    bool hole = false;          // dia 6 through-hole at (30,15) in S1
    bool pocket = true;
};

struct Model {
    Document doc;
    History hist;
    int s1 = -1, s2 = -1, s3 = -1, bid = -1;
    std::string err;
    Params p;
};

inline double vol(const TopoDS_Shape& s) {
    if (s.IsNull()) return -1;
    GProp_GProps g;
    BRepGProp::VolumeProperties(s, g);
    return g.Mass();
}

inline double area(const TopoDS_Shape& s) {
    GProp_GProps g;
    BRepGProp::SurfaceProperties(s, g);
    return g.Mass();
}

inline int count(const TopoDS_Shape& s, TopAbs_ShapeEnum t) {
    int n = 0;
    for (TopExp_Explorer e(s, t); e.More(); e.Next()) ++n;
    return n;
}

inline bool inAt(const TopoDS_Shape& s, double x, double y, double z) {
    BRepClass3d_SolidClassifier c(s, gp_Pnt(x, y, z), 1e-7);
    return c.State() == TopAbs_IN;
}

inline int topBody(Document& d) {
    int best = -1;
    double bv = -1;
    for (int id : d.getAllBodyIds()) {
        double v = vol(d.getBody(id));
        if (v > bv) { bv = v; best = id; }
    }
    return best;
}

inline TopoDS_Face regionAt(const Sketch& sk, float x, float y) {
    TopoDS_Face best;
    double ba = 1e30;
    for (auto& r : sk.buildRegions()) {
        if (!sk.isPointInRegion(r, glm::vec2(x, y))) continue;
        double a = area(r.face);
        if (a < ba) { ba = a; best = r.face; }
    }
    return best;
}

// Mirrors the plane derivation in Application::enterSketchOnFace (surface
// plane, sketchPlaneXDirection, REVERSED flip, solid-classifier outward flip).
inline gp_Pln planeFromPickedFace(const TopoDS_Face& face, const TopoDS_Shape& body) {
    gp_Pln pln = Handle(Geom_Plane)::DownCast(BRep_Tool::Surface(face))->Pln();
    {
        const gp_Ax3& cur = pln.Position();
        gp_Dir x = materializr::sketchPlaneXDirection(face, cur.Direction(), cur.XDirection());
        pln = gp_Pln(gp_Ax3(cur.Location(), cur.Direction(), x));
    }
    if (face.Orientation() == TopAbs_REVERSED) {
        gp_Ax3 ax = pln.Position();
        ax.ZReverse();
        pln = gp_Pln(ax);
    }
    Bnd_Box bb;
    BRepBndLib::Add(face, bb);
    double x0, y0, z0, x1, y1, z1;
    bb.Get(x0, y0, z0, x1, y1, z1);
    gp_Pnt c((x0 + x1) / 2, (y0 + y1) / 2, (z0 + z1) / 2);
    gp_Dir nd = pln.Position().Direction();
    BRepClass3d_SolidClassifier fwd(body, gp_Pnt(c.X() + nd.X(), c.Y() + nd.Y(), c.Z() + nd.Z()), 1e-6);
    BRepClass3d_SolidClassifier back(body, gp_Pnt(c.X() - nd.X(), c.Y() - nd.Y(), c.Z() - nd.Z()), 1e-6);
    if (fwd.State() == TopAbs_IN && back.State() != TopAbs_IN) {
        gp_Ax3 ax = pln.Position();
        ax.ZReverse();
        pln = gp_Pln(ax);
    }
    return pln;
}

inline glm::vec2 toLocal(const gp_Pln& pl, double x, double y, double z) {
    gp_Vec v(pl.Location(), gp_Pnt(x, y, z));
    return glm::vec2((float)v.Dot(gp_Vec(pl.Position().XDirection())),
                     (float)v.Dot(gp_Vec(pl.Position().YDirection())));
}

// Mirror of Application::ensureSketchSourceFace's geometric two-pass match.
// Task 5 replaces this with the core helper it is extracted into.
inline void bindSourceFace(Document& d, int sid) {
    auto sk = d.getSketch(sid);
    if (!sk || !sk->getSourceFace().IsNull() || sk->isDetachedFromBody()) return;
    int bid = sk->getSourceBody();
    if (bid < 0) return;
    TopoDS_Shape body;
    try { body = d.getBody(bid); } catch (...) { return; }
    if (body.IsNull()) return;
    gp_Pnt sO = sk->getPlane().Location();
    gp_Dir sN = sk->getPlane().Axis().Direction();
    auto pass = [&](bool holes) -> TopoDS_Face {
        for (TopExp_Explorer ex(body, TopAbs_FACE); ex.More(); ex.Next()) {
            TopoDS_Face f = TopoDS::Face(ex.Current());
            Handle(Geom_Plane) g = Handle(Geom_Plane)::DownCast(BRep_Tool::Surface(f));
            if (g.IsNull()) continue;
            gp_Pln fp = g->Pln();
            if (std::abs(sN.Dot(fp.Axis().Direction())) < 0.9999) continue;
            if (std::abs(gp_Vec(fp.Location(), sO).Dot(gp_Vec(fp.Axis().Direction()))) > 0.05) continue;
            if (holes) {
                int w = 0;
                for (TopExp_Explorer we(f, TopAbs_WIRE); we.More(); we.Next()) ++w;
                if (w < 2) continue;
            }
            return f;
        }
        return TopoDS_Face();
    };
    TopoDS_Face f = pass(true);
    if (f.IsNull()) f = pass(false);
    if (!f.IsNull()) sk->setSourceFace(f);
}

inline std::unique_ptr<Model> build(const Params& p) {
    auto m = std::make_unique<Model>();
    m->p = p;
    Document& doc = m->doc;
    History& hist = m->hist;
    const double W = p.W, T = p.T, H = p.H;

    auto s1 = std::make_shared<Sketch>();
    s1->setPlane(gp_Pln(gp_Ax3(gp_Pnt(0, 0, 0), gp_Dir(0, 0, 1), gp_Dir(1, 0, 0))));
    if (!p.notch) {
        s1->addRectangle(glm::vec2(0, 0), glm::vec2((float)W, (float)H));
    } else {
        glm::vec2 q[8] = {{0, 0}, {(float)W, 0}, {(float)W, (float)H}, {25, (float)H},
                          {25, (float)H - 5}, {15, (float)H - 5}, {15, (float)H}, {0, (float)H}};
        int id[8];
        for (int i = 0; i < 8; ++i) id[i] = s1->addPoint(q[i]);
        for (int i = 0; i < 8; ++i) s1->addLine(id[i], id[(i + 1) % 8]);
    }
    if (p.hole) {
        int hc = s1->addPoint(glm::vec2(30, 15));
        s1->addCircle(hc, 3.0f);
    }
    m->s1 = doc.addSketch(s1, "S1");

    auto e1 = std::make_unique<ExtrudeOp>();
    e1->setProfile(regionAt(*s1, 5, 5));
    e1->setDistance(T);
    e1->setMode(ExtrudeMode::NewBody);
    e1->setSketchSource(m->s1);
    ExtrudeOp* e1p = e1.get();
    if (!hist.pushOperation(std::move(e1), doc)) { m->err = "pad failed"; return m; }
    m->bid = e1p->createdBodyId();

    if (p.boss) {
        auto s3 = std::make_shared<Sketch>();
        s3->setPlane(gp_Pln(gp_Ax3(gp_Pnt(0, 0, T), gp_Dir(0, 0, 1), gp_Dir(1, 0, 0))));
        s3->addRectangle(glm::vec2(25, 10), glm::vec2(35, 20));
        m->s3 = doc.addSketch(s3, "S3");
        auto e3 = std::make_unique<ExtrudeOp>();
        e3->setProfile(regionAt(*s3, 30, 15));
        e3->setDistance(4);
        e3->setMode(ExtrudeMode::Union);
        e3->setTargetBody(m->bid);
        e3->setSketchSource(m->s3);
        if (!hist.pushOperation(std::move(e3), doc)) { m->err = "boss failed"; return m; }
    }

    if (p.fillet) {
        std::vector<TopoDS_Edge> picks;
        for (TopExp_Explorer ex(doc.getBody(m->bid), TopAbs_EDGE); ex.More(); ex.Next()) {
            TopoDS_Edge e = TopoDS::Edge(ex.Current());
            BRepAdaptor_Curve c(e);
            if (c.GetType() != GeomAbs_Line) continue;
            gp_Pnt a = c.Value(c.FirstParameter()), b = c.Value(c.LastParameter());
            if (std::abs(a.X() - W) < 1e-6 && std::abs(b.X() - W) < 1e-6 &&
                std::abs(a.Y() - b.Y()) < 1e-6 && std::abs(std::abs(a.Z() - b.Z()) - T) < 1e-6 &&
                (std::abs(a.Y()) < 1e-6 || std::abs(a.Y() - H) < 1e-6)) {
                bool dup = false;
                for (auto& q : picks) if (q.IsSame(e)) dup = true;
                if (!dup) picks.push_back(e);
            }
        }
        if (picks.size() != 2) { m->err = "fillet picks=" + std::to_string(picks.size()); return m; }
        auto f = std::make_unique<FilletOp>();
        f->setBody(m->bid);
        f->setEdges(picks);
        f->setRadius(p.R);
        f->setSourceSketch(m->s1);
        if (!hist.pushOperation(std::move(f), doc)) { m->err = "fillet failed"; return m; }
    }

    if (p.chamfer) {
        std::vector<TopoDS_Edge> picks;
        for (TopExp_Explorer ex(doc.getBody(m->bid), TopAbs_EDGE); ex.More(); ex.Next()) {
            TopoDS_Edge e = TopoDS::Edge(ex.Current());
            BRepAdaptor_Curve c(e);
            if (c.GetType() != GeomAbs_Line) continue;
            gp_Pnt a = c.Value(c.FirstParameter()), b = c.Value(c.LastParameter());
            if (std::abs(a.X() - W) < 1e-6 && std::abs(b.X() - W) < 1e-6 &&
                std::abs(a.Z() - T) < 1e-6 && std::abs(b.Z() - T) < 1e-6 &&
                std::abs(std::abs(a.Y() - b.Y()) - H) < 1e-6) {
                bool dup = false;
                for (auto& q : picks) if (q.IsSame(e)) dup = true;
                if (!dup) picks.push_back(e);
            }
        }
        if (picks.size() != 1) { m->err = "chamfer picks=" + std::to_string(picks.size()); return m; }
        auto c = std::make_unique<ChamferOp>();
        c->setBody(m->bid);
        c->setEdges(picks);
        c->setDistance(6.0);
        c->setSourceSketch(m->s1);
        if (!hist.pushOperation(std::move(c), doc)) { m->err = "chamfer failed"; return m; }
    }

    if (!p.pocket) return m;

    const TopoDS_Shape body = doc.getBody(m->bid);
    TopoDS_Face top;
    for (TopExp_Explorer ex(body, TopAbs_FACE); ex.More(); ex.Next()) {
        BRepAdaptor_Surface s(TopoDS::Face(ex.Current()));
        if (s.GetType() == GeomAbs_Plane && std::abs(s.Plane().Axis().Direction().Z()) > 0.999 &&
            std::abs(s.Plane().Location().Z() - T) < 1e-6) {
            top = TopoDS::Face(ex.Current());
            break;
        }
    }
    if (top.IsNull()) { m->err = "no top face"; return m; }
    auto s2 = std::make_shared<Sketch>();
    gp_Pln pl = planeFromPickedFace(top, body);
    s2->setPlane(pl);
    s2->setSourceBody(m->bid);
    s2->setSourceFace(top);
    glm::vec2 lc = toLocal(pl, 10, 15, T);
    int c2 = s2->addPoint(lc);
    s2->addCircle(c2, (float)kPocketR);
    m->s2 = doc.addSketch(s2, "S2");
    auto e2 = std::make_unique<ExtrudeOp>();
    e2->setProfile(regionAt(*s2, lc.x, lc.y));
    e2->setDistance(-kPocketD);
    e2->setMode(ExtrudeMode::Subtract);
    e2->setTargetBody(m->bid);
    e2->setSketchSource(m->s2);
    if (!hist.pushOperation(std::move(e2), doc)) { m->err = "pocket failed"; return m; }
    return m;
}

// ---- edits (each mirrors what the app does for the same user action) ----

// Mirror of Application::cascadeFromSketchEdit. Returns true when the replay
// applied with no step disabled.
inline bool cascadeSketchEdit(Model& m, int sid) {
    Document& doc = m.doc;
    History& hist = m.hist;
    int earliest = -1;
    for (int i = 0; i < hist.stepCount(); ++i) {
        Operation* op = const_cast<Operation*>(hist.getStep(i));
        if (!op || !op->isEnabled()) continue;
        if (auto* e = dynamic_cast<ExtrudeOp*>(op)) {
            if (e->getSketchId() != sid) continue;
            if (e->rebuildProfileFromSketch(doc) && earliest < 0) earliest = i;
        }
    }
    if (earliest < 0) return false;
    if (auto sk = doc.getSketch(sid))
        doc.setCascadeSketchOverride(sid, std::make_shared<Sketch>(*sk));
    bool ok = hist.editStep(earliest, doc, true);
    doc.clearCascadeSketchOverrides();
    return ok;
}

inline bool setWidth(Model& m, double to) {
    auto sk = m.doc.getSketch(m.s1);
    const double from = m.p.W;
    for (auto& pt : std::vector<SketchPoint>(sk->getPoints()))
        if (std::abs(pt.pos.x - from) < 1e-6)
            sk->movePoint(pt.id, glm::vec2((float)to, pt.pos.y));
    return cascadeSketchEdit(m, m.s1);
}

inline bool setPadLength(Model& m, double T) {
    auto* e = dynamic_cast<ExtrudeOp*>(const_cast<Operation*>(m.hist.getStep(0)));
    if (!e) return false;
    e->setDistance(T);
    return m.hist.editStep(0, m.doc, true);
}

// ---- persistence mirrors ----

inline void refreshEdgeOpFaces(History& hist, Document& doc) {
    for (int i = 0; i < hist.stepCount(); ++i) {
        const Operation* op = hist.getStep(i);
        if (!op || !op->isEnabled()) continue;
        auto* f = const_cast<FilletOp*>(dynamic_cast<const FilletOp*>(op));
        auto* c = const_cast<ChamferOp*>(dynamic_cast<const ChamferOp*>(op));
        if (!f && !c) continue;
        const int bodyId = f ? f->getBodyId() : c->getBodyId();
        auto refresh = [&](const TopoDS_Shape& s, int id) {
            if (f) f->refreshGeneratedFaces(s, doc.bodyFaceIds(id));
            else c->refreshGeneratedFaces(s, doc.bodyFaceIds(id));
        };
        TopoDS_Shape own;
        try { own = doc.getBody(bodyId); } catch (...) {}
        if (!own.IsNull()) { try { refresh(own, bodyId); } catch (...) {} }
        else for (int b : doc.getAllBodyIds()) {
            try { TopoDS_Shape bs = doc.getBody(b); if (!bs.IsNull()) refresh(bs, b); } catch (...) {}
        }
    }
}

// Mirror of Application::captureProjectHistory.
inline ProjectHistory captureHistory(Model& m) {
    ProjectHistory h;
    int n = m.hist.currentStep() + 1;
    if (n <= 0) return h;
    std::map<int, TopoDS_Shape> cur;
    for (int id : m.doc.getAllBodyIds()) cur[id] = m.doc.getBody(id);
    std::vector<ProjectHistoryStep> steps(n);
    for (int i = n - 1; i >= 0; --i) {
        const Operation* op = m.hist.getStep(i);
        if (!op) continue;
        steps[i].typeId = op->typeId();
        steps[i].name = op->name();
        steps[i].description = op->description();
        steps[i].enabled = op->isEnabled();
        steps[i].params = op->serializeParams();
        steps[i].timestampUnix = std::chrono::duration_cast<std::chrono::seconds>(
            op->timestamp().time_since_epoch()).count();
        if (!op->isEnabled()) continue;
        OperationDiff d = op->captureDiff();
        for (const auto& [id, before] : d.modifiedBefore) {
            auto it = cur.find(id);
            if (it != cur.end()) steps[i].changed.push_back({id, it->second});
            cur[id] = before;
        }
        for (int id : d.created) {
            auto it = cur.find(id);
            if (it != cur.end()) steps[i].changed.push_back({id, it->second});
            cur.erase(id);
        }
        for (const auto& [id, before] : d.deletedBefore) {
            steps[i].deleted.push_back(id);
            cur[id] = before;
        }
    }
    h.present = true;
    for (const auto& [id, s] : cur) h.initialState.push_back({id, s});
    h.steps = std::move(steps);
    return h;
}

// Mirror of Application::rebuildHistoryFromProject (real ops where the op
// rehydrates, baked ReplayOps otherwise). Returns the count of baked steps.
inline int rebuildHistory(Model& m, const ProjectHistory& hist) {
    int baked = 0;
    m.hist.clear();
    if (!hist.present) return 0;
    std::map<int, TopoDS_Shape> running;
    for (const auto& [id, s] : hist.initialState) running[id] = s;
    auto toVec = [](const std::map<int, TopoDS_Shape>& mm) {
        ReplayOp::BodyState v;
        for (const auto& [id, s] : mm) v.push_back({id, s});
        return v;
    };
    for (const auto& st : hist.steps) {
        ReplayOp::BodyState before = toVec(running);
        Operation::ReloadState reload;
        for (const auto& [id, shape] : st.changed) {
            if (running.find(id) == running.end()) {
                reload.created.push_back(id);
                reload.createdAfter.push_back({id, shape});
            } else {
                reload.modifiedBefore.push_back({id, running[id]});
                reload.modifiedAfter.push_back({id, shape});
            }
        }
        for (int id : st.deleted) {
            auto it = running.find(id);
            if (it != running.end()) reload.deletedBefore.push_back({id, it->second});
        }
        for (const auto& [id, shape] : st.changed) running[id] = shape;
        for (int id : st.deleted) running.erase(id);
        ReplayOp::BodyState after = toVec(running);
        std::unique_ptr<Operation> op;
        if (!st.params.empty()) {
            auto cand = OperationFactory::create(st.typeId);
            if (cand && cand->deserializeParams(st.params) && cand->rehydrateFromReload(reload, m.doc))
                op = std::move(cand);
        }
        if (!op) {
            ++baked;
            op = std::make_unique<ReplayOp>(st.typeId, st.name, st.description,
                                            std::move(before), std::move(after));
            if (!st.params.empty()) static_cast<ReplayOp*>(op.get())->setStoredParams(st.params);
        }
        op->setEnabled(st.enabled);
        m.hist.pushExecuted(std::move(op), m.doc);
    }
    refreshEdgeOpFaces(m.hist, m.doc);
    return baked;
}

// Save `m` to a project file and load it into a brand-new Model (the state a
// user is in after reopening the project).
inline std::unique_ptr<Model> saveAndReload(Model& m, const std::string& tag) {
    ProjectHistory ph = captureHistory(m);
    const std::string path = mzrtest::tmpPath("torture_" + tag + ".materializr");
    auto sr = ProjectIO::save(path, m.doc, &ph);
    EXPECT_TRUE(sr.success) << sr.errorMessage;
    auto m2 = std::make_unique<Model>();
    m2->p = m.p;
    m2->s1 = m.s1; m2->s2 = m.s2; m2->s3 = m.s3;
    ProjectHistory lh;
    auto lr = ProjectIO::load(path, m2->doc, &lh);
    EXPECT_TRUE(lr.success) << lr.errorMessage;
    rebuildHistory(*m2, lh);
    for (int sid : m2->doc.getAllSketchIds()) bindSourceFace(m2->doc, sid);
    m2->bid = topBody(m2->doc);
    return m2;
}

// ---- oracle ----

using Cyl = std::array<double, 5>;

inline std::vector<Cyl> cylList(const TopoDS_Shape& s) {
    std::vector<Cyl> v;
    for (TopExp_Explorer ex(s, TopAbs_FACE); ex.More(); ex.Next()) {
        BRepAdaptor_Surface sf(TopoDS::Face(ex.Current()));
        if (sf.GetType() != GeomAbs_Cylinder) continue;
        gp_Cylinder c = sf.Cylinder();
        Bnd_Box b;
        BRepBndLib::Add(ex.Current(), b);
        double x0, y0, z0, x1, y1, z1;
        b.Get(x0, y0, z0, x1, y1, z1);
        v.push_back({c.Radius(), c.Location().X(), c.Location().Y(), z0, z1});
    }
    std::sort(v.begin(), v.end());
    return v;
}

inline std::string fmtCyl(const std::vector<Cyl>& v) {
    std::string s;
    char t[100];
    for (auto& c : v) {
        std::snprintf(t, sizeof t, "[r%.2f@(%.1f,%.1f) z%.1f..%.1f]", c[0], c[1], c[2], c[3], c[4]);
        s += t;
    }
    return s;
}

inline bool cylEq(const std::vector<Cyl>& a, const std::vector<Cyl>& b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i)
        for (int k = 0; k < 5; ++k)
            if (std::abs(a[i][k] - b[i][k]) > 1e-3) return false;
    return true;
}

// z of the centroid of the 45-degree planar face a chamfer leaves, or -1.
inline double chamferFaceZ(const TopoDS_Shape& s) {
    for (TopExp_Explorer ex(s, TopAbs_FACE); ex.More(); ex.Next()) {
        BRepAdaptor_Surface sf(TopoDS::Face(ex.Current()));
        if (sf.GetType() != GeomAbs_Plane) continue;
        gp_Dir n = sf.Plane().Axis().Direction();
        if (std::abs(std::abs(n.X()) - 0.7071) < 0.01 && std::abs(std::abs(n.Z()) - 0.7071) < 0.01) {
            GProp_GProps g;
            BRepGProp::SurfaceProperties(ex.Current(), g);
            return g.CentreOfMass().Z();
        }
    }
    return -1;
}

inline double analyticVolume(const Params& p) {
    const double rr = p.R * p.R - kPi * p.R * p.R / 4;
    return (p.W * p.H - (p.notch ? 50 : 0)) * p.T - (p.fillet ? 2 * rr * p.T : 0) +
           (p.boss ? 400 : 0) - (p.hole ? kPi * 9 * p.T : 0) - (p.pocket ? kPi * kPocketR * kPocketR * kPocketD : 0);
}

// Oracle from acceptance-cases.md: the edited model must equal a fresh build
// with the same FINAL parameters (volume within 0.1%, valid single solid and
// shell, same cylinder faces, chamfer face position, pocket floor), and the
// history must not have suspended a step. Volume alone is NOT enough: the E2
// failure keeps the right volume with the pocket buried as an internal void.
inline ::testing::AssertionResult matchesFresh(Model& m, const Params& fp) {
    if (m.hist.lastReplayFailure() >= 0)
        return ::testing::AssertionFailure() << "history suspended at step " << m.hist.lastReplayFailure();
    int b = topBody(m.doc);
    if (b < 0) return ::testing::AssertionFailure() << "no body";
    TopoDS_Shape s = m.doc.getBody(b);
    auto ref = build(fp);
    if (!ref->err.empty()) return ::testing::AssertionFailure() << "fresh build failed: " << ref->err;
    TopoDS_Shape r = ref->doc.getBody(topBody(ref->doc));
    if (!BRepCheck_Analyzer(s).IsValid()) return ::testing::AssertionFailure() << "BRepCheck invalid";
    if (count(s, TopAbs_SOLID) != 1 || count(s, TopAbs_SHELL) != 1)
        return ::testing::AssertionFailure() << "solids=" << count(s, TopAbs_SOLID) << " shells=" << count(s, TopAbs_SHELL);
    const double v = vol(s), rv = vol(r);
    if (std::abs(v - rv) / rv > 1e-3)
        return ::testing::AssertionFailure() << "volume " << v << " vs fresh " << rv;
    if (!cylEq(cylList(s), cylList(r)))
        return ::testing::AssertionFailure() << "cylinders " << fmtCyl(cylList(s)) << " vs fresh " << fmtCyl(cylList(r));
    if (fp.chamfer && std::abs(chamferFaceZ(s) - chamferFaceZ(r)) > 1e-3)
        return ::testing::AssertionFailure() << "chamfer face z " << chamferFaceZ(s) << " vs fresh " << chamferFaceZ(r);
    if (fp.pocket &&
        !(!inAt(s, 10, 15, fp.T - 0.1) && !inAt(s, 10, 15, fp.T - kPocketD + 0.1) &&
          inAt(s, 10, 15, fp.T - kPocketD - 0.1)))
        return ::testing::AssertionFailure() << "pocket is not open at the top with its floor at z=T-5";
    return ::testing::AssertionSuccess();
}

} // namespace torture
```

- [ ] **Step 2: Create the test file (all cases, red and green)**

`tests/test_history_torture.cpp`:

```cpp
// Acceptance suite for the history-correctness slice of the Onshape-grade
// history spec (docs/superpowers/specs/spec-onshape-grade-history/). Every case
// builds the torture model, applies ONE edit the way the app does, and
// compares the result with a fresh build at the final parameters. See
// history_torture.h for the model and the oracle.

#include "history_torture.h"

using namespace torture;

TEST(HistoryTorture, BaseModelMatchesAnalyticVolume) {
    auto m = build(Params{});
    ASSERT_TRUE(m->err.empty()) << m->err;
    const double v = vol(m->doc.getBody(topBody(m->doc)));
    EXPECT_NEAR(v, analyticVolume(Params{}), 1e-3 * analyticVolume(Params{}));
    EXPECT_NEAR(v, 11710.044, 0.01);
    EXPECT_TRUE(matchesFresh(*m, Params{}));
}

// ---- cases that pass today: they guard the fixes against regressions ----

TEST(HistoryTorture, E1_WidthEditInSession) {
    auto m = build(Params{});
    ASSERT_TRUE(m->err.empty()) << m->err;
    ASSERT_TRUE(setWidth(*m, 60));
    Params fp; fp.W = 60;
    EXPECT_TRUE(matchesFresh(*m, fp));
}

TEST(HistoryTorture, E3_HoleAddedToBaseSketch) {
    auto m = build(Params{});
    ASSERT_TRUE(m->err.empty()) << m->err;
    auto sk = m->doc.getSketch(m->s1);
    int hc = sk->addPoint(glm::vec2(30, 15));
    sk->addCircle(hc, 3.0f);
    ASSERT_TRUE(cascadeSketchEdit(*m, m->s1));
    Params fp; fp.hole = true;
    EXPECT_TRUE(matchesFresh(*m, fp));
}

TEST(HistoryTorture, H2_NotchChangesTopFaceOutline) {
    // The notched profile is built fresh; the reference notch edit itself is
    // covered by the probe. Here the notched model must simply be self-consistent.
    Params fp; fp.notch = true;
    auto m = build(fp);
    ASSERT_TRUE(m->err.empty()) << m->err;
    EXPECT_TRUE(matchesFresh(*m, fp));
    EXPECT_NEAR(vol(m->doc.getBody(topBody(m->doc))), 11210.044, 0.01);
}

TEST(HistoryTorture, H5_FilletRadiusEdit) {
    auto m = build(Params{});
    ASSERT_TRUE(m->err.empty()) << m->err;
    auto* f = dynamic_cast<FilletOp*>(const_cast<Operation*>(m->hist.getStep(1)));
    ASSERT_NE(f, nullptr);
    f->setRadius(8.0);
    ASSERT_TRUE(m->hist.editStep(1, m->doc, true));
    Params fp; fp.R = 8;
    EXPECT_TRUE(matchesFresh(*m, fp));
}

// Checkpoint for Task 2: an IN-SESSION shrink already follows the sketch (the
// partial seed match reaches `kept > 0` because no saved footprint exists), so
// these pass at HEAD. If either fails, Task 2's premise is wrong: stop and also
// refresh the recorded seeds after a successful rebuild.
TEST(HistoryTorture, E1c_WidthShrinkInSession_40To30) {
    auto m = build(Params{});
    ASSERT_TRUE(m->err.empty()) << m->err;
    ASSERT_TRUE(setWidth(*m, 30));
    Params fp; fp.W = 30;
    EXPECT_TRUE(matchesFresh(*m, fp));
}

TEST(HistoryTorture, E1c_WidthShrinkInSession_40To20) {
    auto m = build(Params{});
    ASSERT_TRUE(m->err.empty()) << m->err;
    ASSERT_TRUE(setWidth(*m, 20));
    Params fp; fp.W = 20;
    EXPECT_TRUE(matchesFresh(*m, fp));
}

// ---- cases that FAIL today (see acceptance-cases.md); the fix tasks turn them green ----

// CAP-1: the pocket sketch stores an absolute plane, so a longer pad leaves it at z=10.
TEST(HistoryTorture, E2_PadLength10To20_SketchOnTopFaceFollows) {
    auto m = build(Params{});
    ASSERT_TRUE(m->err.empty()) << m->err;
    ASSERT_TRUE(setPadLength(*m, 20));
    Params fp; fp.T = 20;
    EXPECT_TRUE(matchesFresh(*m, fp));
}

TEST(HistoryTorture, E2b_PadLength10To25) {
    auto m = build(Params{});
    ASSERT_TRUE(m->err.empty()) << m->err;
    ASSERT_TRUE(setPadLength(*m, 25));
    Params fp; fp.T = 25;
    EXPECT_TRUE(matchesFresh(*m, fp));
    EXPECT_NEAR(vol(m->doc.getBody(topBody(m->doc))), 29652.102, 0.05);
}

// CAP-2: after save/reload the "ballooned region" guard swaps in the saved footprint.
TEST(HistoryTorture, H1_ReloadThenWidth40To60) {
    auto m = build(Params{});
    ASSERT_TRUE(m->err.empty()) << m->err;
    auto r = saveAndReload(*m, "h1_60");
    ASSERT_TRUE(r->err.empty());
    ASSERT_TRUE(setWidth(*r, 60));
    Params fp; fp.W = 60;
    EXPECT_TRUE(matchesFresh(*r, fp));
}

TEST(HistoryTorture, H1_ReloadThenWidth40To80) {
    auto m = build(Params{});
    ASSERT_TRUE(m->err.empty()) << m->err;
    auto r = saveAndReload(*m, "h1_80");
    ASSERT_TRUE(setWidth(*r, 80));
    Params fp; fp.W = 80;
    EXPECT_TRUE(matchesFresh(*r, fp));
}

// Growth that used to pass must keep passing after reload.
TEST(HistoryTorture, H1_ReloadThenWidth40To50) {
    auto m = build(Params{});
    ASSERT_TRUE(m->err.empty()) << m->err;
    auto r = saveAndReload(*m, "h1_50");
    ASSERT_TRUE(setWidth(*r, 50));
    Params fp; fp.W = 50;
    EXPECT_TRUE(matchesFresh(*r, fp));
}

// CAP-2 (case H1c): after save/reload, SHRINKING also swept the saved footprint
// (log: "only 10/12 recorded region points found"): both give 11961.372 at HEAD.
TEST(HistoryTorture, H1c_ShrinkAfterReload_40To30) {
    auto m = build(Params{});
    ASSERT_TRUE(m->err.empty()) << m->err;
    auto r = saveAndReload(*m, "h1c_30");
    ASSERT_TRUE(r->err.empty());
    ASSERT_TRUE(setWidth(*r, 30));
    Params fp; fp.W = 30;
    EXPECT_TRUE(matchesFresh(*r, fp));                       // 8710.044
}

TEST(HistoryTorture, H1c_ShrinkAfterReload_40To20) {
    auto m = build(Params{});
    ASSERT_TRUE(m->err.empty()) << m->err;
    auto r = saveAndReload(*m, "h1c_20");
    ASSERT_TRUE(r->err.empty());
    ASSERT_TRUE(setWidth(*r, 20));
    Params fp; fp.W = 20;
    EXPECT_TRUE(matchesFresh(*r, fp));                       // 5710.044
}

// CAP-1 (EdgeAnchor): a chamfer on the top rim silently moves to the bottom rim at 2x growth.
TEST(HistoryTorture, E5_TopRimChamferFollowsPadLength) {
    for (double T : {12.0, 15.0, 19.0, 20.0, 25.0}) {
        Params p0; p0.fillet = false; p0.chamfer = true; p0.pocket = false;
        auto m = build(p0);
        ASSERT_TRUE(m->err.empty()) << m->err;
        ASSERT_TRUE(setPadLength(*m, T)) << "T=" << T;
        Params fp = p0; fp.T = T;
        EXPECT_TRUE(matchesFresh(*m, fp)) << "T=" << T;
    }
}
```

- [ ] **Step 3: Register the suite**

Append to `tests/CMakeLists.txt`:

```cmake

# test_history_torture - acceptance cases for the history-correctness spec
add_executable(test_history_torture test_history_torture.cpp)
target_link_libraries(test_history_torture PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_history_torture COMMAND test_history_torture)
```

- [ ] **Step 4: Build and run; confirm the expected red/green pattern**

```bash
cmake -B build_new && cmake --build build_new -j"$(sysctl -n hw.ncpu)" --target test_history_torture
./build_new/tests/test_history_torture 2>&1 | grep -aE "OK \]|FAILED|PASSED|Actual"
```

Expected (this exact pattern was reproduced out-of-tree against HEAD `9112369`):

```
[       OK ] HistoryTorture.BaseModelMatchesAnalyticVolume
[       OK ] HistoryTorture.E1_WidthEditInSession
[       OK ] HistoryTorture.E3_HoleAddedToBaseSketch
[       OK ] HistoryTorture.H2_NotchChangesTopFaceOutline
[       OK ] HistoryTorture.H5_FilletRadiusEdit
[       OK ] HistoryTorture.E1c_WidthShrinkInSession_40To30
[       OK ] HistoryTorture.E1c_WidthShrinkInSession_40To20
[  FAILED  ] HistoryTorture.E2_PadLength10To20_SketchOnTopFaceFollows      Actual: false (solids=1 shells=2)
[  FAILED  ] HistoryTorture.E2b_PadLength10To25                           Actual: false (solids=1 shells=2)
[  FAILED  ] HistoryTorture.H1_ReloadThenWidth40To60                      Actual: false (volume 11961.37... vs fresh 17710.04...)
[  FAILED  ] HistoryTorture.H1_ReloadThenWidth40To80                      Actual: false (volume 11961.37... vs fresh 23710.04...)
[       OK ] HistoryTorture.H1_ReloadThenWidth40To50
[  FAILED  ] HistoryTorture.H1c_ShrinkAfterReload_40To30                  Actual: false (volume 11961.37... vs fresh 8710.04...)
[  FAILED  ] HistoryTorture.H1c_ShrinkAfterReload_40To20                  Actual: false (volume 11961.37... vs fresh 5710.04...)
[  FAILED  ] HistoryTorture.E5_TopRimChamferFollowsPadLength              Actual: false (chamfer face z 3 vs fresh 17)   (and vs fresh 22)
```

Seven failures, eight passes. The original eleven cases were reproduced out-of-tree against HEAD `9112369` (five failures, six passes); the two `E1c_*` passes and the two `H1c_*` failures were added after the H1c probe run (11961.372 for both shrinks) and are reasoned from that run, not compiled in the planning session. The seven failures are exactly the acceptance cases that fail today; if the pattern differs, stop and reconcile before continuing. In particular, if an `E1c_*` case fails, do not proceed to Task 2 (see the checkpoint comment in the test). The in-session twin for case H8 lives in Task 2's suite (`test_extrude_recovered_profile`), not here, so this suite's count stays at seven failures.

- [ ] **Step 5: Commit**

```bash
git add tests/history_torture.h tests/test_history_torture.cpp tests/CMakeLists.txt
git commit -m "tests: history torture acceptance suite (7 known failures E2, E2b, H1 x2, H1c x2, E5)"
```

Note for reviewers: this commit intentionally leaves `test_history_torture` red. If the branch must stay green per commit, squash Tasks 1 to 3 before opening a PR.

## Task 2: CAP-2 and CAP-3, confine the resize-misfiring saved-footprint fallbacks to the load-time rebuild and keep the last good profile when the region is gone

**Analysis (verified against the code).** `ExtrudeOp::rehydrateFromReload` populates `m_recoveredProfile` from the saved body's footprint (`src/modeling/ExtrudeOp.cpp` ~690-780). The member then lives on the op for the rest of the session, and `Application::cascadeFromSketchEdit` (`src/app/Application_InteractiveOps.cpp` ~1158) calls the same `rebuildProfileFromSketch` for every later sketch edit. That function has FOUR branches that swap the saved footprint in for the sketch's own region: (1) the "ballooned region" guard (`aKeep > aOrig * 1.5`, ~205-222), (2) the partial seed match (`only n/m recorded region points found`, ~223-231), (3) recorded regions missing, that is `kept == 0` (~236-243), (4) no recorded seeds at all (`else if`, ~247-253). In-session `m_recoveredProfile` is null, so none of the four can fire; that is the reload-only divergence.

**Evidence.** H1 (growth after reload, acceptance case H1) hits branch 1: 40 to 60 gives 11961.372 instead of 17710.044. H1c (SHRINK after reload, found later by the H1c probe run) hits branch 2: 40 to 30 and 40 to 20 both give 11961.372 instead of 8710.044 and 5710.044, with `[Extrude] only 10/12 recorded region points found` and `only 5/12`. The seeds come from `pointsInsideFace`, which samples the UV grid at fractions {0.5, 0.25, 0.75, 0.125, 0.875} of the face bounds and keeps the first 12 points: for a 40 wide face that is x = 20 (5 points), 10 (5 points) and 30 (2 points). Shrinking to 30 puts the two x = 30 seeds on the new boundary (not `IN`), shrinking to 20 also loses the x = 30 and x = 20 seeds.

**What in-session does (read, not assumed).** `execute` records the same up to 12 seeds with the same `pointsInsideFace` (`ExtrudeOp.cpp` ~332-349). So an in-session shrink is ALSO a partial seed match, but with `m_recoveredProfile` null it skips branch 2, reaches `if (kept > 0)` and keeps the surviving region, which is the correct 8710.044. Gating the branches therefore makes a post-reload edit follow exactly the in-session path; no seed re-derivation is needed. Task 1 adds the in-session shrink cases (`E1c_*`) as a checkpoint: they must PASS at HEAD; if they fail, the assumption is wrong and this task must also refresh the seeds after a successful rebuild.

**What changes in each of the four branches (after this task no saved footprint is consulted after a load; all four are load-time only).**
- Branches 1 and 2 misfire on a legitimate resize: a region that still exists but changed size looks the same as "boundary lines were deleted". They are gated behind `m_loadTimeRebuild`, where they still protect a saved sketch that is ahead of or behind the saved body.
- Branch 4 (no seeds: only regions the sampling grid cannot hit, for example a thin frame) ignored every edit after reload. It is gated behind `m_loadTimeRebuild`; in-session such a sketch sweeps the sketch profile.
- Branch 3 (recorded regions missing, `kept == 0`) is REPLACED by the CAP-3 rule from the spec (memlog decision 2026-09-21): when a step's recorded sketch region is gone from a sketch that still has other regions, the step KEEPS THE PROFILE IT ALREADY HOLDS (its last good profile) and is flagged (Task 9). It never sweeps the other regions (#53) and never consults the saved footprint after a load. The saved footprint survives only as the load-time answer for a step that holds no profile yet (`m_profile` null inside `rehydrateFromReload`). Why the existing test stays green without a carve-out: `SeedMissFallsBackToFootprintNotAllRegions` edits AFTER a reload; the reloaded op already rebuilt `m_profile` (region A at its old place) inside `rehydrateFromReload`, so keeping it gives volume 500, as the saved footprint did. In-session at HEAD the same edit finds no saved footprint and sweeps every region (volume 1000), so the twin test `RegionMovedAwayKeepsLastGoodProfileInSession` fails first and turns green here.
- One deliberate exception, single-region sketches. When the sketch has exactly one region, "all regions" is that region: a whole-sketch move, or a shrink past every recorded seed (40 wide to 4 wide leaves none of the seeds x = 5, 10, 20, 30 inside), is a legitimate edit that follows the sketch in-session today. The keep-last-good rule therefore applies only when the sketch profile has more than one face. Without the exception the H6-style scenario in Task 9 and any drag of a whole single-region sketch would freeze the body and flag it. See "Decisions and known gaps" item 4; dropping the `sketchFaces > 1` condition gives the strict form.

The op object is not cloned on undo/redo (`cloneForBody` is only used by the thread-reflow path), so a transient flag set only around the load-time call is sufficient.

**Files:**
- Modify: `src/modeling/ExtrudeOp.h` (private member)
- Modify: `src/modeling/ExtrudeOp.cpp` (`rebuildProfileFromSketch` ~165-258, `rehydrateFromReload` ~778)
- Test: `tests/test_extrude_recovered_profile.cpp`

**Interfaces:**
- Produces: private `bool ExtrudeOp::m_loadTimeRebuild`.

- [ ] **Step 1: Write the failing unit tests**

In `tests/test_extrude_recovered_profile.cpp` add `#include <cmath>`, `#include <functional>`, `#include <string>`, `#include <Bnd_Box.hxx>` and `#include <BRepBndLib.hxx>` to the include list, then append the balloon test (branch 1; this one was compiled and run out-of-tree against HEAD):

```cpp

// CAP-2, branch 1: the "ballooned region" guard protects only the LOAD-TIME rebuild (a
// saved sketch that is ahead of the saved body). A later user edit must follow
// the sketch exactly as it does in-session; before the fix the guard also fired
// on every post-reload cascade and swept the stale saved footprint.
TEST(ExtrudeRecoveredProfile, LoadTimeBalloonKeepsFootprintButLaterEditsFollowTheSketch) {
    Document doc;
    auto sk = std::make_shared<Sketch>();
    sk->setPlane(gp_Pln(gp_Ax3(gp_Pnt(0, 0, 0), gp_Dir(0, 0, 1), gp_Dir(1, 0, 0))));
    sk->addRectangle(glm::vec2(0, 0), glm::vec2(10, 10));   // area 100
    int sid = doc.addSketch(sk, "Sketch 1");

    auto op = std::make_unique<ExtrudeOp>();
    op->setSketchSource(sid);
    op->deserializeParams(
        "sketch=1;dist=5;dir=0;mode=0;target=-1;draft=0;regions=5.0:5.0");
    ASSERT_TRUE(op->rebuildProfileFromSketch(doc));
    op->setDistance(5.0);
    op->setMode(ExtrudeMode::NewBody);
    ASSERT_TRUE(op->execute(doc));
    int bid = -1;
    for (int id : doc.getAllBodyIds()) bid = id;
    ASSERT_GE(bid, 0);
    const TopoDS_Shape savedBody = doc.getBody(bid);   // 10x10x5 = 500

    auto widen = [&](float from, float to) {
        std::vector<int> ids;
        for (const auto& p : sk->getPoints())
            if (std::abs(p.pos.x - from) < 1e-4f) ids.push_back(p.id);
        ASSERT_EQ(ids.size(), 2u);
        for (int id : ids) {
            const SketchPoint* p = sk->getPoint(id);
            sk->movePoint(id, glm::vec2(to, p->pos.y));
        }
    };
    // The saved sketch is AHEAD of the saved body: region now 20x10 = 200 > 1.5 x 100.
    widen(10.0f, 20.0f);

    auto rop = std::make_unique<ExtrudeOp>();
    ASSERT_TRUE(rop->deserializeParams(
        "sketch=1;dist=5;dir=0;mode=0;target=-1;draft=0;regions=5.0:5.0"));
    rop->setSketchSource(sid);
    Operation::ReloadState rs;
    rs.created.push_back(bid);
    rs.createdAfter.push_back({bid, savedBody});
    ASSERT_TRUE(rop->rehydrateFromReload(rs, doc));
    ASSERT_TRUE(rop->execute(doc));
    int rbid = -1;
    for (int id : doc.getAllBodyIds()) rbid = id;
    EXPECT_NEAR(vol(doc.getBody(rbid)), 500.0, 5.0)
        << "load-time rebuild must keep the saved footprint";

    // A user edit AFTER the reload: widen again. The body must follow the sketch.
    widen(20.0f, 30.0f);
    ASSERT_TRUE(rop->rebuildProfileFromSketch(doc));
    ASSERT_TRUE(rop->execute(doc));
    rbid = -1;
    for (int id : doc.getAllBodyIds()) rbid = id;
    EXPECT_NEAR(vol(doc.getBody(rbid)), 1500.0, 15.0)
        << "post-reload edit was swallowed by the balloon guard";
}
```

Then append a fixture, the tests for branches 2 and 4, and two tests for branch 3 (case H8 in-session, and the single-region exception). Branch 3 after a reload is covered by the EXISTING `SeedMissFallsBackToFootprintNotAllRegions`, which keeps its name and body and must keep passing. These new tests are reasoned from the code and were NOT compiled in the planning session: if a first assertion of a test fails at Step 2, the geometry assumption is wrong; fix the test, not the product code.

```cpp

namespace {
double xMin(const TopoDS_Shape& s) {
    Bnd_Box b;
    BRepBndLib::Add(s, b);
    double x0, y0, z0, x1, y1, z1;
    b.Get(x0, y0, z0, x1, y1, z1);
    return x0;
}

void movePointsAtX(Sketch& sk, float from, float to) {
    std::vector<int> ids;
    for (const auto& p : sk.getPoints())
        if (std::abs(p.pos.x - from) < 1e-4f) ids.push_back(p.id);
    for (int id : ids) {
        const SketchPoint* p = sk.getPoint(id);
        sk.movePoint(id, glm::vec2(to, p->pos.y));
    }
}

// A sketch, the NewBody extrude made from it (5 mm), then a second op rehydrated
// from the saved parameters and the saved body, as a project load does.
// `savedAhead` edits the sketch between the two (a sketch saved AHEAD of its
// body); `edit()` is a user edit after the reload.
struct ReloadFixture {
    Document doc;
    std::shared_ptr<Sketch> sk;
    int sid = -1;
    std::unique_ptr<ExtrudeOp> rop;

    ReloadFixture(const std::function<void(Sketch&)>& draw, const std::string& params,
                  const std::function<void(Sketch&)>& savedAhead) {
        sk = std::make_shared<Sketch>();
        sk->setPlane(gp_Pln(gp_Ax3(gp_Pnt(0, 0, 0), gp_Dir(0, 0, 1), gp_Dir(1, 0, 0))));
        draw(*sk);
        sid = doc.addSketch(sk, "Sketch 1");
        auto op = std::make_unique<ExtrudeOp>();
        op->setSketchSource(sid);
        op->deserializeParams(params);
        EXPECT_TRUE(op->rebuildProfileFromSketch(doc));
        op->setDistance(5.0);
        op->setMode(ExtrudeMode::NewBody);
        EXPECT_TRUE(op->execute(doc));
        int bid = -1;
        for (int id : doc.getAllBodyIds()) bid = id;
        const TopoDS_Shape savedBody = doc.getBody(bid);
        if (savedAhead) savedAhead(*sk);
        rop = std::make_unique<ExtrudeOp>();
        EXPECT_TRUE(rop->deserializeParams(params));
        rop->setSketchSource(sid);
        Operation::ReloadState rs;
        rs.created.push_back(bid);
        rs.createdAfter.push_back({bid, savedBody});
        EXPECT_TRUE(rop->rehydrateFromReload(rs, doc));
        EXPECT_TRUE(rop->execute(doc));
    }
    double bodyVolume() {
        int bid = -1;
        for (int id : doc.getAllBodyIds()) bid = id;
        return bid < 0 ? -1.0 : vol(doc.getBody(bid));
    }
    bool edit(const std::function<void(Sketch&)>& f) {
        f(*sk);
        return rop->rebuildProfileFromSketch(doc) && rop->execute(doc);
    }
};
} // namespace

// CAP-2, branch 2 (found by the H1c probe): a SHRINK after reload leaves some of
// the 12 recorded seeds outside the region; the partial-match fallback then swept
// the saved footprint and ignored the edit. In-session the same shrink keeps the
// surviving region.
TEST(ExtrudeRecoveredProfile, PartialSeedMatchAfterReloadFollowsTheSketchLikeInSession) {
    auto draw = [](Sketch& s) { s.addRectangle(glm::vec2(0, 0), glm::vec2(10, 10)); };
    const std::string params =
        "sketch=1;dist=5;dir=0;mode=0;target=-1;draft=0;regions=2.0:5.0,8.0:5.0";
    {   // load time: the saved sketch differs from the saved body (6 wide vs 10): seed 8.0 misses
        ReloadFixture f(draw, params, [](Sketch& s) { movePointsAtX(s, 10.0f, 6.0f); });
        EXPECT_NEAR(f.bodyVolume(), 500.0, 5.0) << "load time keeps the saved footprint";
    }
    {   // after a clean load the user shrinks the sketch: the body must follow it
        ReloadFixture f(draw, params, nullptr);
        EXPECT_NEAR(f.bodyVolume(), 500.0, 5.0);
        ASSERT_TRUE(f.edit([](Sketch& s) { movePointsAtX(s, 10.0f, 6.0f); }));
        EXPECT_NEAR(f.bodyVolume(), 300.0, 3.0)
            << "shrink after reload was swallowed by the saved footprint";
    }
}

// CAP-2, branch 4: a region no seed can be recorded for (a thin frame: none of the
// sampling-grid points falls inside the ring). After reload every edit was ignored;
// in-session the extrude follows the sketch profile.
TEST(ExtrudeRecoveredProfile, RegionWithoutSeedsFollowsTheSketchAfterReload) {
    auto draw = [](Sketch& s) {
        s.addRectangle(glm::vec2(0, 0), glm::vec2(10, 10));         // outer
        s.addRectangle(glm::vec2(0.5f, 0.5f), glm::vec2(9.5f, 9.5f)); // hole: ring 0.5 wide
    };
    const std::string params = "sketch=1;dist=5;dir=0;mode=0;target=-1;draft=0";
    ReloadFixture f(draw, params, nullptr);
    EXPECT_NEAR(f.bodyVolume(), 95.0, 1.0) << "(100 - 81) x 5";
    ASSERT_TRUE(f.edit([](Sketch& s) { movePointsAtX(s, 10.0f, 20.0f); }));   // outer 20 wide
    EXPECT_NEAR(f.bodyVolume(), 595.0, 6.0)
        << "(200 - 81) x 5; the no-seed fallback swept the stale footprint instead";
}

// CAP-2 / CAP-3, case H8, in-session twin of SeedMissFallsBackToFootprintNotAllRegions:
// the recorded region is moved away from a sketch that has an unrelated second
// region. The step keeps its last good profile (region A at its old place, volume
// 500) instead of sweeping every region. At HEAD, with no saved footprint in-session,
// the fallback sweeps A' and B together (volume 1000, the #53 catastrophe).
TEST(ExtrudeRecoveredProfile, RegionMovedAwayKeepsLastGoodProfileInSession) {
    Document doc;
    auto sk = std::make_shared<Sketch>();
    sk->setPlane(gp_Pln(gp_Ax3(gp_Pnt(0, 0, 0), gp_Dir(0, 0, 1), gp_Dir(1, 0, 0))));
    sk->addRectangle(glm::vec2(0, 0), glm::vec2(10, 10));   // A, area 100
    sk->addRectangle(glm::vec2(20, 0), glm::vec2(30, 10));  // B, area 100
    int sid = doc.addSketch(sk, "Sketch 1");

    auto op = std::make_unique<ExtrudeOp>();
    op->setSketchSource(sid);
    op->deserializeParams(
        "sketch=1;dist=5;dir=0;mode=0;target=-1;draft=0;regions=5.0:5.0");
    ASSERT_TRUE(op->rebuildProfileFromSketch(doc));
    op->setDistance(5.0);
    op->setMode(ExtrudeMode::NewBody);
    ASSERT_TRUE(op->execute(doc));

    // Move region A (+40 in x) so the recorded seed (5,5) lands in no face.
    std::vector<int> aCorners;
    for (const auto& p : sk->getPoints())
        if (p.pos.x <= 10.5f && p.pos.y <= 10.5f) aCorners.push_back(p.id);
    ASSERT_EQ(aCorners.size(), 4u);
    for (int id : aCorners) {
        const SketchPoint* p = sk->getPoint(id);
        sk->movePoint(id, glm::vec2(p->pos.x + 40.0f, p->pos.y));
    }

    // What the sketch-edit cascade does to this step: undo, re-derive, re-execute.
    ASSERT_TRUE(op->undo(doc));
    ASSERT_TRUE(op->rebuildProfileFromSketch(doc));
    ASSERT_TRUE(op->execute(doc));
    int bid = -1;
    for (int id : doc.getAllBodyIds()) bid = id;
    ASSERT_GE(bid, 0);
    EXPECT_NEAR(vol(doc.getBody(bid)), 500.0, 5.0)
        << "in-session seed miss swept the wrong regions (ALL-regions catastrophe): "
           "body volume " << vol(doc.getBody(bid));
    EXPECT_NEAR(xMin(doc.getBody(bid)), 0.0, 0.01) << "the step must stay on region A's old place";
}

// The exception to the rule above: in a sketch with ONE region, "all regions" is that
// region, so moving the whole sketch (the recorded seed then lands in no face) must
// still move the body with it. Passes at HEAD and must keep passing.
TEST(ExtrudeRecoveredProfile, SingleRegionMovedAwayStillFollowsTheSketch) {
    Document doc;
    auto sk = std::make_shared<Sketch>();
    sk->setPlane(gp_Pln(gp_Ax3(gp_Pnt(0, 0, 0), gp_Dir(0, 0, 1), gp_Dir(1, 0, 0))));
    sk->addRectangle(glm::vec2(0, 0), glm::vec2(10, 10));
    int sid = doc.addSketch(sk, "Sketch 1");

    auto op = std::make_unique<ExtrudeOp>();
    op->setSketchSource(sid);
    op->deserializeParams(
        "sketch=1;dist=5;dir=0;mode=0;target=-1;draft=0;regions=5.0:5.0");
    ASSERT_TRUE(op->rebuildProfileFromSketch(doc));
    op->setDistance(5.0);
    op->setMode(ExtrudeMode::NewBody);
    ASSERT_TRUE(op->execute(doc));

    for (auto p : std::vector<SketchPoint>(sk->getPoints()))
        sk->movePoint(p.id, glm::vec2(p.pos.x + 40.0f, p.pos.y));

    ASSERT_TRUE(op->undo(doc));
    ASSERT_TRUE(op->rebuildProfileFromSketch(doc));
    ASSERT_TRUE(op->execute(doc));
    int bid = -1;
    for (int id : doc.getAllBodyIds()) bid = id;
    ASSERT_GE(bid, 0);
    EXPECT_NEAR(vol(doc.getBody(bid)), 500.0, 5.0);
    EXPECT_NEAR(xMin(doc.getBody(bid)), 40.0, 0.01) << "the body must follow the moved sketch";
}
```

- [ ] **Step 2: Run them to verify they fail for the right reason**

```bash
cmake --build build_new -j"$(sysctl -n hw.ncpu)" --target test_extrude_recovered_profile
./build_new/tests/test_extrude_recovered_profile
```

Expected: `SeedMissFallsBackToFootprintNotAllRegions` and `SingleRegionMovedAwayStillFollowsTheSketch` pass; the balloon test fails on `post-reload edit was swallowed by the balloon guard` (its first assertion passes; reproduced out-of-tree). `PartialSeedMatch...` fails on `shrink after reload was swallowed by the saved footprint` (volume 500 instead of 300; its load-time block passes). `RegionWithoutSeeds...` fails on the second volume (95 instead of 595; its first assertion passes). `RegionMovedAwayKeepsLastGoodProfileInSession` fails on its volume (about 1000 instead of 500; read from the code, not compiled: in-session `m_recoveredProfile` is null, so `kept == 0` falls through to the all-regions fallback and sweeps A' and B). Four failures, two passes. If a test fails on an EARLIER assertion, the geometry precondition is wrong: stop and fix the test.

- [ ] **Step 3: Add the member**

In `src/modeling/ExtrudeOp.h`, after `int m_createdBodyId = -1;`:

```cpp
    // True only while rehydrateFromReload's own rebuild runs. The saved-footprint
    // fallbacks in rebuildProfileFromSketch that cannot tell a resize from a
    // deletion (ballooned region, partial seed match, no seeds) protect a LOAD
    // (a saved sketch that differs from the saved body), never a later
    // user edit: m_recoveredProfile stays set for the rest of the session, so
    // gating on it alone made every post-reload sketch edit swap in the stale
    // footprint.
    bool m_loadTimeRebuild = false;
```

- [ ] **Step 4: Gate branches 1, 2 and 4, and replace branch 3 with keep-last-good**

In `src/modeling/ExtrudeOp.cpp`, in `rebuildProfileFromSketch`, directly after

```cpp
    TopoDS_Shape profile = sk->buildProfileShape();
    if (profile.IsNull()) return false;
```

add

```cpp
    // The saved footprint may replace the sketch's own region only while the
    // project is being loaded (see m_loadTimeRebuild).
    const bool useSaved = m_loadTimeRebuild && !m_recoveredProfile.IsNull();
```

Branch 1 (balloon): change

```cpp
        if (kept > 0 && matched == m_regionPts.size() &&
            !m_recoveredProfile.IsNull()) {
```

to

```cpp
        if (kept > 0 && matched == m_regionPts.size() && useSaved) {
```

Branch 2 (partial seed match): change

```cpp
        if (kept > 0 && matched < m_regionPts.size() &&
            !m_recoveredProfile.IsNull()) {
```

to

```cpp
        if (kept > 0 && matched < m_regionPts.size() && useSaved) {
```

Branch 4 (no seeds): change

```cpp
    } else if (!m_recoveredProfile.IsNull()) {
        // No recorded points at all
```

to

```cpp
    } else if (useSaved) {
        // No recorded points at all
```

Branch 3 (the "recorded regions are GONE" fallback, after the `if (kept > 0) { ... }` block): replace

```cpp
        if (!m_recoveredProfile.IsNull()) {
            // The recorded regions are GONE from the sketch (later deleted /
            // moved). Sweep the historically-correct footprint instead of
            // every region the sketch now has.
            std::fprintf(stderr, "[Extrude] recorded regions missing from the "
                         "sketch - using the saved footprint profile\n");
            m_profile = m_recoveredProfile;
            return true;
        }
        std::fprintf(stderr, "[Extrude] recorded regions not found in the "
                     "sketch's current shape - falling back to ALL regions\n");
```

with

```cpp
        // The recorded regions are GONE from the sketch (moved away, deleted, or
        // shrunk past every recorded seed). In a sketch with other regions,
        // sweeping every region would grab unrelated features (#53), and the saved
        // footprint is only trustworthy at load time, so the step keeps the
        // profile it already holds (its last good one) and is flagged (CAP-3).
        // In a single-region sketch "all regions" IS the region: follow it.
        int sketchFaces = 0;
        for (TopExp_Explorer sx(profile, TopAbs_FACE); sx.More(); sx.Next()) ++sketchFaces;
        if (sketchFaces > 1 && !m_profile.IsNull()) {
            std::fprintf(stderr, "[Extrude] recorded regions missing from the "
                         "sketch - keeping the last good profile\n");
            return true;
        }
        if (useSaved) {
            // Load-time rebuild of a step that holds no profile yet.
            std::fprintf(stderr, "[Extrude] recorded regions missing from the "
                         "sketch - using the saved footprint profile\n");
            m_profile = m_recoveredProfile;
            return true;
        }
        std::fprintf(stderr, "[Extrude] recorded regions not found in the "
                     "sketch's current shape - falling back to ALL regions\n");
```

The code after this block (`m_profile = profile; return true;`) is unchanged, so a step with no profile yet and nothing better still gets today's all-regions profile. `m_profile` is null only for an op that was deserialized and never rebuilt or rehydrated; an op that has rebuilt or executed once, or been rehydrated, always holds one (`execute` returns false when it is null).

At the end of `rehydrateFromReload` replace

```cpp
    if (m_sketchId >= 0) {
        if (!rebuildProfileFromSketch(doc)) return false;
    }
    return true;
```

with

```cpp
    if (m_sketchId >= 0) {
        m_loadTimeRebuild = true;
        const bool rebuilt = rebuildProfileFromSketch(doc);
        m_loadTimeRebuild = false;
        if (!rebuilt) return false;
    }
    return true;
```

- [ ] **Step 5: Run the new tests and the acceptance cases**

```bash
cmake --build build_new -j"$(sysctl -n hw.ncpu)" --target test_extrude_recovered_profile test_history_torture
./build_new/tests/test_extrude_recovered_profile
./build_new/tests/test_history_torture --gtest_filter='HistoryTorture.H1*:HistoryTorture.E1c*'
```

Expected: `test_extrude_recovered_profile` all pass (six cases: balloon, partial seed match, no seeds, the existing seed miss, its in-session twin and the single-region move); the `H1_*` cases (`40To60`, `40To80`, `40To50`), both `H1c_*` cases (volumes 8710.044 and 5710.044 within 0.1% of a fresh build) and both `E1c_*` cases pass.

- [ ] **Step 6: Run the reload-sensitive existing suites**

These exercise `rehydrateFromReload` and must stay green: `test_extrude_recovered_profile`, `test_reload_edit`, `test_full_replay`, `test_sketch_edit_cascade`, `test_generative_edges`, `test_blend_cut`, `test_thread_reflow`, `test_batch_transform_reload`, `test_edgeop_highlight_reload`, `test_section_cap`, `test_twist_face`, `test_topo_boolean_gen`, `test_operations`. If a suite that relied on the partial-match or no-seed fallback after a user edit, or on the all-regions fallback for a multi-region sketch whose region moved away, fails, record which one and stop: it is evidence about the gated branch, not a reason to un-gate it silently.

```bash
for t in test_reload_edit test_full_replay test_sketch_edit_cascade test_generative_edges test_blend_cut test_thread_reflow test_batch_transform_reload test_edgeop_highlight_reload test_section_cap test_twist_face test_topo_boolean_gen test_operations; do
  cmake --build build_new --target $t -j"$(sysctl -n hw.ncpu)" >/dev/null && ./build_new/tests/$t 2>&1 | tail -1
done
```

Expected: every line is `[  PASSED  ] N tests.`

- [ ] **Step 7: Commit**

```bash
git add src/modeling/ExtrudeOp.h src/modeling/ExtrudeOp.cpp tests/test_extrude_recovered_profile.cpp
git commit -m "extrude: confine the resize-misfiring saved-footprint fallbacks to the load-time rebuild and keep the last good profile when the region is gone (CAP-2, CAP-3)"
```

## Task 3: EdgeAnchor Rim records its side of the sketch plane (acceptance case E5)

**Analysis.** `EdgeAnchor` stores a Rim anchor's height `h` along the sketch normal and `candidatesFor` scores candidates by `|c.h - a.h|`. After a 10 to 20 pad growth the stored top height 10 is equidistant (10) from the new top (20) and the bottom rim (0); the bottom wins the tie, so a chamfer or fillet on the top rim silently moves to the bottom rim (volume unchanged). Fix: record whether the rim sits below, on, or above the sketch plane and penalise candidates on a different side. A mismatch is a large penalty, not a filter, so an anchor whose side really changed (extrude direction reversed) still resolves as before. Anchors written by older builds carry no side (`kSideUnknown`) and keep today's scoring. `FilletOp` and `ChamferOp` both go through `EdgeAnchor`, so both are fixed by this task.

**Files:**
- Modify: `src/modeling/EdgeAnchor.h`, `src/modeling/EdgeAnchor.cpp`
- Create: `tests/test_edge_anchor_side.cpp`
- Modify: `tests/CMakeLists.txt`

**Interfaces:**
- Produces: `EdgeAnchor::Anchor::side` (`-1` below, `0` on, `+1` above the sketch plane, `Anchor::kSideUnknown` = 2 for anchors without a side). Serialized as an optional trailing `,<side>` on the `R,` token.

- [ ] **Step 1: Write the failing tests**

`tests/test_edge_anchor_side.cpp`:

```cpp
// Rim anchors must stay on the cap they were recorded on when the body grows
// (acceptance case E5: a chamfer on the top rim migrated to the bottom rim at
// 2x growth because the stored height tied between the new top and the bottom).
#include <gtest/gtest.h>

#include "modeling/EdgeAnchor.h"
#include "modeling/Sketch.h"

#include <BRepAdaptor_Curve.hxx>
#include <BRepPrimAPI_MakeBox.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <gp_Ax3.hxx>
#include <gp_Pln.hxx>

#include <cmath>
#include <memory>
#include <vector>

using namespace materializr;

namespace {

TopoDS_Shape box(double t) {
    return BRepPrimAPI_MakeBox(gp_Pnt(0, 0, 0), 40.0, 30.0, t).Shape();
}

// The straight edge at x=40, height z, running the full 30 in y.
TopoDS_Edge rimAt(const TopoDS_Shape& b, double z) {
    for (TopExp_Explorer ex(b, TopAbs_EDGE); ex.More(); ex.Next()) {
        TopoDS_Edge e = TopoDS::Edge(ex.Current());
        BRepAdaptor_Curve c(e);
        if (c.GetType() != GeomAbs_Line) continue;
        gp_Pnt a = c.Value(c.FirstParameter()), d = c.Value(c.LastParameter());
        if (std::abs(a.X() - 40) < 1e-6 && std::abs(d.X() - 40) < 1e-6 &&
            std::abs(a.Z() - z) < 1e-6 && std::abs(d.Z() - z) < 1e-6 &&
            std::abs(std::abs(a.Y() - d.Y()) - 30) < 1e-6)
            return e;
    }
    return TopoDS_Edge();
}

double edgeZ(const TopoDS_Edge& e) {
    BRepAdaptor_Curve c(e);
    return c.Value(c.FirstParameter()).Z();
}

struct Fixture {
    std::shared_ptr<Sketch> sk = std::make_shared<Sketch>();
    std::vector<EdgeAnchor::SketchRef> refs;
    Fixture() {
        sk->setPlane(gp_Pln(gp_Ax3(gp_Pnt(0, 0, 0), gp_Dir(0, 0, 1), gp_Dir(1, 0, 0))));
        sk->addRectangle(glm::vec2(0, 0), glm::vec2(40, 30));
        refs.push_back({1, sk.get()});
    }
};

} // namespace

TEST(EdgeAnchorSide, TopRimStaysOnTopWhenTheBodyGrows) {
    Fixture f;
    TopoDS_Edge top = rimAt(box(10), 10);
    ASSERT_FALSE(top.IsNull());
    auto anchors = EdgeAnchor::compute({top}, f.refs);
    ASSERT_EQ(anchors[0].kind, EdgeAnchor::Anchor::Rim);
    EXPECT_EQ(anchors[0].side, 1);
    for (double t : {12.0, 15.0, 19.0, 20.0, 25.0}) {
        std::vector<TopoDS_Edge> out;
        ASSERT_TRUE(EdgeAnchor::resolve(anchors, f.refs, box(t), out)) << "T=" << t;
        ASSERT_EQ(out.size(), 1u);
        EXPECT_NEAR(edgeZ(out[0]), t, 1e-6) << "top rim migrated at T=" << t;
    }
}

TEST(EdgeAnchorSide, BottomRimStaysOnTheSketchPlane) {
    Fixture f;
    TopoDS_Edge bottom = rimAt(box(10), 0);
    ASSERT_FALSE(bottom.IsNull());
    auto anchors = EdgeAnchor::compute({bottom}, f.refs);
    ASSERT_EQ(anchors[0].kind, EdgeAnchor::Anchor::Rim);
    EXPECT_EQ(anchors[0].side, 0);
    for (double t : {12.0, 20.0, 25.0}) {
        std::vector<TopoDS_Edge> out;
        ASSERT_TRUE(EdgeAnchor::resolve(anchors, f.refs, box(t), out)) << "T=" << t;
        EXPECT_NEAR(edgeZ(out[0]), 0.0, 1e-6) << "bottom rim moved at T=" << t;
    }
}

TEST(EdgeAnchorSide, SideRoundTripsAndOldBlobsKeepTodaysScoring) {
    EdgeAnchor::Anchor a;
    a.kind = EdgeAnchor::Anchor::Rim;
    a.sketchId = 1; a.elemId = 2; a.h = 10.0; a.t = 0.5; a.side = 1;
    const std::string blob = EdgeAnchor::serialize({a});
    std::vector<EdgeAnchor::Anchor> back;
    ASSERT_TRUE(EdgeAnchor::parse(blob, back));
    ASSERT_EQ(back.size(), 1u);
    EXPECT_EQ(back[0].side, 1);

    // A v2 blob written before this change has no side: unknown, not "on plane".
    std::vector<EdgeAnchor::Anchor> old;
    ASSERT_TRUE(EdgeAnchor::parse("v2~R,1,2,10.000000,0.500000", old));
    ASSERT_EQ(old.size(), 1u);
    EXPECT_EQ(old[0].side, EdgeAnchor::Anchor::kSideUnknown);

    // An unknown side is not written, so old blobs re-serialize byte-identically.
    EXPECT_EQ(EdgeAnchor::serialize(old), "v2~R,1,2,10.000000,0.500000");
}
```

Append to `tests/CMakeLists.txt`:

```cmake

# test_edge_anchor_side - Rim anchors keep their cap when the body grows
add_executable(test_edge_anchor_side test_edge_anchor_side.cpp)
target_link_libraries(test_edge_anchor_side PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_edge_anchor_side COMMAND test_edge_anchor_side)
```

- [ ] **Step 2: Run to verify failure**

```bash
cmake -B build_new && cmake --build build_new -j"$(sysctl -n hw.ncpu)" --target test_edge_anchor_side 2>&1 | tail -5
```

Expected: compile error `no member named 'side'` in `Anchor` (that is the failing state; the behavioural failure follows once the member exists).

- [ ] **Step 3: Add the member**

In `src/modeling/EdgeAnchor.h`, inside `struct Anchor`, after `double t = 0.5; ...`:

```cpp
    // Rim only: which side of the sketch plane the rim sits on (-1 below, 0 on
    // the plane, +1 above), so a resize that leaves the stored height
    // equidistant from two rims (top vs bottom cap at 2x growth) still picks
    // the cap the anchor was recorded on. kSideUnknown = an anchor written
    // before this existed: no preference, the old nearest-height scoring.
    static constexpr int kSideUnknown = 2;
    int side = kSideUnknown;
```

Update the format comment above `serialize` in the same header: the Rim token is `"R,<sid>,<lid>,<h>,<t>[,<side>]"`.

- [ ] **Step 4: Record, score, serialize, parse**

In `src/modeling/EdgeAnchor.cpp`:

In `classify`, replace `return { Anchor::Rim, sketchId, L.id, h, t };` with:

```cpp
                return { Anchor::Rim, sketchId, L.id, h, t,
                         std::abs(h) < kUVTol ? 0 : (h > 0 ? 1 : -1) };
```

In `candidatesFor`, replace

```cpp
        if (a.kind == Anchor::Rim) score += 0.1 * std::abs(c.t - a.t);
```

with

```cpp
        if (a.kind == Anchor::Rim) {
            score += 0.1 * std::abs(c.t - a.t);
            // A different side is a heavy penalty, not a filter: if the side
            // itself changed (extrude direction reversed) the nearest rim
            // still resolves exactly as before.
            if (a.side != Anchor::kSideUnknown && c.side != a.side) score += 1.0e6;
        }
```

In `serialize`, replace the Rim case:

```cpp
            case Anchor::Rim:
                std::snprintf(buf, sizeof(buf), "R,%d,%d,%.6f,%.6f", a.sketchId, a.elemId, a.h, a.t);
                s += buf; break;
```

with

```cpp
            case Anchor::Rim:
                std::snprintf(buf, sizeof(buf), "R,%d,%d,%.6f,%.6f", a.sketchId, a.elemId, a.h, a.t);
                s += buf;
                if (a.side != Anchor::kSideUnknown) {
                    std::snprintf(buf, sizeof(buf), ",%d", a.side);
                    s += buf;
                }
                break;
```

In `parse` (v2 branch), replace

```cpp
                    case 'R': a.kind = Anchor::Rim;
                        std::sscanf(tok.c_str(), "R,%d,%d,%lf,%lf", &a.sketchId, &a.elemId, &a.h, &a.t); break;
```

with

```cpp
                    case 'R': {
                        a.kind = Anchor::Rim;
                        int sd = Anchor::kSideUnknown;
                        const int n = std::sscanf(tok.c_str(), "R,%d,%d,%lf,%lf,%d",
                                                  &a.sketchId, &a.elemId, &a.h, &a.t, &sd);
                        if (n >= 5) a.side = sd;
                        break;
                    }
```

(The `Candidate`/`classify` re-classification inside `candidatesFor` already produces `c.side` from the new `classify`, because `c` is an `Anchor` returned by it.)

- [ ] **Step 5: Run the new tests, the acceptance cases and the existing anchor suites**

```bash
cmake --build build_new -j"$(sysctl -n hw.ncpu)" --target test_edge_anchor_side test_history_torture test_generative_edges test_topo_edge test_topo_fillet_gen test_topo_chamfer_gen
./build_new/tests/test_edge_anchor_side
./build_new/tests/test_history_torture --gtest_filter='HistoryTorture.E5*'
for t in test_generative_edges test_topo_edge test_topo_fillet_gen test_topo_chamfer_gen; do ./build_new/tests/$t 2>&1 | tail -1; done
```

Expected: all pass, including `E5_TopRimChamferFollowsPadLength` for T = 12, 15, 19, 20, 25. The fillet equivalent is covered by `EdgeAnchorSide.TopRimStaysOnTopWhenTheBodyGrows`: `FilletOp` resolves through the same `EdgeAnchor::resolve`.

- [ ] **Step 6: Commit**

```bash
git add src/modeling/EdgeAnchor.h src/modeling/EdgeAnchor.cpp tests/test_edge_anchor_side.cpp tests/CMakeLists.txt
git commit -m "edge anchor: Rim records its side of the sketch plane so 2x growth cannot flip top to bottom (E5)"
```

## Task 4: `SketchHost` value type and its serialization (no behaviour change)

**Files:**
- Create: `src/modeling/SketchHost.h`, `src/modeling/SketchHost.cpp`
- Modify: `src/modeling/Sketch.h`
- Modify: `src/io/ProjectIO.cpp` (~293 save, ~672 parser, ~1649 `writeSketchBody`)
- Modify: `src/modeling/SketchEditOp.cpp` (~225 static `writeSketchBody`)
- Modify: `CMakeLists.txt`, `tests/CMakeLists.txt` (source lists)
- Create: `tests/test_sketch_host_io.cpp`

**Interfaces:**
- Produces: `materializr::SketchHost { Kind kind; int hostSketchId; int side; double off0; FaceAnchor::Anchor anchor; bool isSet() const; std::string serialize() const; static bool parse(const std::string&, SketchHost&); }`; `Sketch::host()` / `Sketch::setHost(const SketchHost&)`.
- Serialized as one optional line inside a sketch block: `HOST <kind> <hostSketchId> <side> <off0> [<wall-anchor-blob>]`. Old readers ignore unknown tokens in a sketch block (confirmed in spike 2, case U8; `ProjectIO.cpp` comment "Unknown tokens inside a sketch are ignored for forward compatibility").

- [ ] **Step 1: Write the failing tests**

`tests/test_sketch_host_io.cpp`:

```cpp
// The HOST line: a sketch drawn on a face remembers its host so its plane can
// follow that face (spec CAP-1). Old files have no HOST line and must load as
// "no host"; an old reader must ignore a HOST line.
#include <gtest/gtest.h>

#include "core/Document.h"
#include "io/ProjectIO.h"
#include "modeling/Sketch.h"
#include "modeling/SketchHost.h"
#include "test_tmp_path.h"

#include <gp_Ax3.hxx>
#include <gp_Pln.hxx>

#include <memory>
#include <sstream>

using namespace materializr;

TEST(SketchHostIo, CapHostRoundTripsThroughText) {
    SketchHost h;
    h.kind = SketchHost::Kind::ExtrudeCap;
    h.hostSketchId = 7;
    h.side = 1;
    h.off0 = -0.25;
    SketchHost back;
    ASSERT_TRUE(SketchHost::parse(h.serialize(), back));
    EXPECT_EQ(back.kind, SketchHost::Kind::ExtrudeCap);
    EXPECT_EQ(back.hostSketchId, 7);
    EXPECT_EQ(back.side, 1);
    EXPECT_DOUBLE_EQ(back.off0, -0.25);
}

TEST(SketchHostIo, WallHostCarriesItsFaceAnchor) {
    SketchHost h;
    h.kind = SketchHost::Kind::Wall;
    h.hostSketchId = 3;
    h.anchor.kind = FaceAnchor::Anchor::Wall;
    h.anchor.sketchId = 3;
    h.anchor.elemId = 5;
    h.anchor.h = 5.0;
    h.anchor.cu = 40.0;
    h.anchor.cv = 15.0;
    SketchHost back;
    ASSERT_TRUE(SketchHost::parse(h.serialize(), back));
    EXPECT_EQ(back.kind, SketchHost::Kind::Wall);
    EXPECT_EQ(back.anchor.kind, FaceAnchor::Anchor::Wall);
    EXPECT_EQ(back.anchor.elemId, 5);
    EXPECT_DOUBLE_EQ(back.anchor.cu, 40.0);
}

TEST(SketchHostIo, GarbageIsRejected) {
    SketchHost out;
    EXPECT_FALSE(SketchHost::parse("", out));
    EXPECT_FALSE(SketchHost::parse("9 1 1 0", out));      // unknown kind
    EXPECT_FALSE(SketchHost::parse("2 1 1 0", out));      // wall without an anchor
    EXPECT_EQ(out.kind, SketchHost::Kind::None);
}

TEST(SketchHostIo, ProjectFileKeepsTheHostAndOldSketchesHaveNone) {
    Document doc;
    auto hosted = std::make_shared<Sketch>();
    hosted->setPlane(gp_Pln(gp_Ax3(gp_Pnt(0, 0, 10), gp_Dir(0, 0, 1), gp_Dir(1, 0, 0))));
    hosted->addRectangle(glm::vec2(0, 0), glm::vec2(5, 5));
    SketchHost h;
    h.kind = SketchHost::Kind::ExtrudeCap;
    h.hostSketchId = 1;
    h.side = 1;
    h.off0 = 0.0;
    hosted->setHost(h);
    auto plain = std::make_shared<Sketch>();
    plain->setPlane(gp_Pln(gp_Ax3(gp_Pnt(0, 0, 0), gp_Dir(0, 0, 1), gp_Dir(1, 0, 0))));
    plain->addRectangle(glm::vec2(0, 0), glm::vec2(5, 5));
    int idHosted = doc.addSketch(hosted, "Hosted");
    int idPlain = doc.addSketch(plain, "Plain");

    const std::string path = mzrtest::tmpPath("sketch_host_io.materializr");
    auto sr = ProjectIO::save(path, doc);
    ASSERT_TRUE(sr.success) << sr.errorMessage;
    Document loaded;
    auto lr = ProjectIO::load(path, loaded);
    ASSERT_TRUE(lr.success) << lr.errorMessage;

    ASSERT_TRUE(loaded.getSketch(idHosted));
    EXPECT_EQ(loaded.getSketch(idHosted)->host().kind, SketchHost::Kind::ExtrudeCap);
    EXPECT_EQ(loaded.getSketch(idHosted)->host().hostSketchId, 1);
    ASSERT_TRUE(loaded.getSketch(idPlain));
    EXPECT_FALSE(loaded.getSketch(idPlain)->host().isSet()) << "old-format sketches load with no host";
}

TEST(SketchHostIo, SketchEditSnapshotFormatKeepsTheHost) {
    Sketch sk;
    sk.setPlane(gp_Pln(gp_Ax3(gp_Pnt(0, 0, 10), gp_Dir(0, 0, 1), gp_Dir(1, 0, 0))));
    sk.addRectangle(glm::vec2(0, 0), glm::vec2(5, 5));
    SketchHost h;
    h.kind = SketchHost::Kind::ExtrudeCap;
    h.hostSketchId = 2;
    h.side = 0;
    sk.setHost(h);
    std::ostringstream os;
    ProjectIO::writeSketchBody(os, sk);
    Sketch back;
    std::istringstream is(os.str());
    ProjectIO::parseSketchBody(is, back);
    EXPECT_EQ(back.host().kind, SketchHost::Kind::ExtrudeCap);
    EXPECT_EQ(back.host().hostSketchId, 2);
    EXPECT_EQ(back.host().side, 0);
}
```

Append to `tests/CMakeLists.txt`:

```cmake

# test_sketch_host_io - the HOST line of a sketch block
add_executable(test_sketch_host_io test_sketch_host_io.cpp)
target_link_libraries(test_sketch_host_io PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_sketch_host_io COMMAND test_sketch_host_io)
```

- [ ] **Step 2: Run to verify failure**

```bash
cmake -B build_new && cmake --build build_new --target test_sketch_host_io 2>&1 | grep -E "error" | head -3
```

Expected: `fatal error: 'modeling/SketchHost.h' file not found`.

- [ ] **Step 3: Create `SketchHost.h`**

`src/modeling/SketchHost.h`:

```cpp
#pragma once
#include "FaceAnchor.h"

#include <string>

namespace materializr {

// Where a sketch drawn on a face gets its plane from, so the plane follows
// that face when an upstream step moves or reshapes it (spec CAP-1). Stored on
// the Sketch, saved in the project file as an optional "HOST ..." line.
//   ExtrudeCap - the sketch sits on a cap of the extrude built from
//                `hostSketchId`. side 0 = start cap (on the host sketch's
//                plane), 1 = end cap. off0 = the sketch plane's offset from
//                that cap along the host sketch's axis (0 for a picked cap).
//   Wall       - the sketch sits on a side face swept from a line of
//                `hostSketchId`; `anchor` (FaceAnchor Wall) re-finds it.
struct SketchHost {
    enum class Kind { None = 0, ExtrudeCap = 1, Wall = 2 };

    Kind kind = Kind::None;
    int hostSketchId = -1;
    int side = 1;
    double off0 = 0.0;
    FaceAnchor::Anchor anchor;

    bool isSet() const { return kind != Kind::None; }

    // The text after "HOST " on a sketch-block line.
    std::string serialize() const;
    // Parses that text; leaves `out` untouched and returns false on garbage.
    static bool parse(const std::string& text, SketchHost& out);
};

} // namespace materializr
```

- [ ] **Step 4: Create `SketchHost.cpp` (serialization only for now)**

`src/modeling/SketchHost.cpp`:

```cpp
#include "SketchHost.h"

#include <cstdio>
#include <sstream>
#include <vector>

namespace materializr {

std::string SketchHost::serialize() const {
    char buf[96];
    std::snprintf(buf, sizeof(buf), "%d %d %d %.9g", static_cast<int>(kind),
                  hostSketchId, side, off0);
    std::string s = buf;
    if (kind == Kind::Wall) s += " " + FaceAnchor::serialize({anchor});
    return s;
}

bool SketchHost::parse(const std::string& text, SketchHost& out) {
    std::istringstream is(text);
    int k = 0, host = -1, side = 1;
    double off = 0.0;
    if (!(is >> k >> host >> side >> off)) return false;
    if (k < 1 || k > 2) return false;
    SketchHost h;
    h.kind = static_cast<Kind>(k);
    h.hostSketchId = host;
    h.side = side;
    h.off0 = off;
    if (h.kind == Kind::Wall) {
        std::string blob;
        std::vector<FaceAnchor::Anchor> anchors;
        if (!(is >> blob) || !FaceAnchor::parse(blob, anchors) || anchors.size() != 1)
            return false;
        h.anchor = anchors[0];
    }
    out = h;
    return true;
}

} // namespace materializr
```

Add `src/modeling/SketchHost.cpp` to the app source list in the root `CMakeLists.txt` (after `src/modeling/FaceAnchor.cpp`) and `${CMAKE_SOURCE_DIR}/src/modeling/SketchHost.cpp` to the `materializr_core` list in `tests/CMakeLists.txt` (after the `FaceAnchor.cpp` line).

- [ ] **Step 5: Add the field to `Sketch`**

In `src/modeling/Sketch.h`: add `#include "SketchHost.h"` with the other includes; next to `setDetachedFromBody` / `isDetachedFromBody` (~221) add

```cpp
    // Host reference: which extrude cap or wall this sketch was drawn on, so
    // its plane can follow it upstream (see SketchHost). None = today's
    // behaviour (an absolute plane).
    void setHost(const SketchHost& h) { m_host = h; }
    const SketchHost& host() const { return m_host; }
```

and next to `bool m_detached = false;` (~365) add `SketchHost m_host;`.

- [ ] **Step 6: Write the HOST line in all three writers and read it in the shared parser**

`src/io/ProjectIO.cpp`, `ProjectIO::save`, immediately after the `PLANE` line is written (the `ofs << "PLANE " ... << "\n";` statement ending at ~297):

```cpp
        if (sk->host().isSet()) ofs << "HOST " << sk->host().serialize() << "\n";
```

`ProjectIO::writeSketchBody` (~1649), immediately after its `PLANE` statement:

```cpp
    if (sk.host().isSet()) os << "HOST " << sk.host().serialize() << "\n";
```

`src/modeling/SketchEditOp.cpp`, static `writeSketchBody` (~225), immediately after its `PLANE` statement (the one ending `<< y.X() << " " << y.Y() << " " << y.Z() << "\n";`):

```cpp
    if (sk.host().isSet()) os << "HOST " << sk.host().serialize() << "\n";
```

`src/io/ProjectIO.cpp`, `parseSketchBodyImpl`, add a branch right after the `PLANE` branch (before `else if (tok == "POINT_COUNT")`):

```cpp
        } else if (tok == "HOST") {
            std::string rest;
            std::getline(iss, rest);
            SketchHost h;
            if (SketchHost::parse(rest, h)) sk.setHost(h);
```

(The loader for a `SKETCH_START` block and the `SketchEditOp` snapshot loader both go through this shared parser.)

- [ ] **Step 7: Run tests**

```bash
cmake -B build_new && cmake --build build_new -j"$(sysctl -n hw.ncpu)" --target test_sketch_host_io test_reload_edit test_sketch_edit_cascade
./build_new/tests/test_sketch_host_io
./build_new/tests/test_reload_edit | tail -1
./build_new/tests/test_sketch_edit_cascade | tail -1
```

Expected: all pass (5 host-io cases; existing suites unchanged).

- [ ] **Step 8: Commit**

```bash
git add src/modeling/SketchHost.h src/modeling/SketchHost.cpp src/modeling/Sketch.h src/io/ProjectIO.cpp src/modeling/SketchEditOp.cpp CMakeLists.txt tests/CMakeLists.txt tests/test_sketch_host_io.cpp
git commit -m "sketch: optional HOST reference, saved by all three sketch writers (CAP-1 groundwork)"
```

## Task 5: One source-face matcher in core (behaviour-preserving extraction)

`ExtrudeOp::execute` (core) needs to re-bind a sketch's source face after moving its plane, but that logic lives in `Application::ensureSketchSourceFace` (UI-bound TU). Extract its geometric two-pass match into `SketchHost.cpp`; the `Application` function keeps its body-link healing and calls the helper.

**Files:**
- Modify: `src/modeling/SketchHost.h`, `src/modeling/SketchHost.cpp`
- Modify: `src/app/Application.cpp` (`ensureSketchSourceFace`, ~4357-4425)
- Modify: `tests/history_torture.h` (`bindSourceFace`)
- Test: `tests/test_sketch_host.cpp` (created here, extended in Tasks 6-8)
- Modify: `tests/CMakeLists.txt`

**Interfaces:**
- Produces: `TopoDS_Face materializr::matchSourceFace(const TopoDS_Shape& body, const Sketch& sk)` (null if none; pure, does not mutate); `void materializr::bindSketchSourceFace(const TopoDS_Shape& body, Sketch& sk)` (sets `sk`'s source face when a match exists, otherwise leaves it as is).

- [ ] **Step 1: Write the failing test**

`tests/test_sketch_host.cpp` (first cases; later tasks append):

```cpp
// Host capture / apply, caps registry and source-face matching (CAP-1).
#include "history_torture.h"

#include "modeling/SketchHost.h"

#include <BRepGProp_Face.hxx>
#include <BRepPrimAPI_MakeBox.hxx>

using namespace torture;

TEST(SketchHostFace, MatchesThePlanarFaceUnderThePlaneAndNothingElse) {
    TopoDS_Shape box = BRepPrimAPI_MakeBox(gp_Pnt(0, 0, 0), 40.0, 30.0, 10.0).Shape();
    Sketch onTop;
    onTop.setPlane(gp_Pln(gp_Ax3(gp_Pnt(0, 0, 10), gp_Dir(0, 0, 1), gp_Dir(1, 0, 0))));
    TopoDS_Face f = matchSourceFace(box, onTop);
    ASSERT_FALSE(f.IsNull());
    BRepAdaptor_Surface s(f);
    EXPECT_NEAR(s.Plane().Location().Z(), 10.0, 1e-9);

    Sketch floating;   // 0.5 mm above the top: no face there
    floating.setPlane(gp_Pln(gp_Ax3(gp_Pnt(0, 0, 10.5), gp_Dir(0, 0, 1), gp_Dir(1, 0, 0))));
    EXPECT_TRUE(matchSourceFace(box, floating).IsNull());

    bindSketchSourceFace(box, floating);
    EXPECT_TRUE(floating.getSourceFace().IsNull());
    bindSketchSourceFace(box, onTop);
    EXPECT_FALSE(onTop.getSourceFace().IsNull());
}
```

Append to `tests/CMakeLists.txt`:

```cmake

# test_sketch_host - host capture and re-derivation for sketches drawn on faces
add_executable(test_sketch_host test_sketch_host.cpp)
target_link_libraries(test_sketch_host PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_sketch_host COMMAND test_sketch_host)
```

- [ ] **Step 2: Run to verify failure**

```bash
cmake -B build_new && cmake --build build_new --target test_sketch_host 2>&1 | grep -E "error" | head -3
```

Expected: `use of undeclared identifier 'matchSourceFace'`.

- [ ] **Step 3: Add the helpers**

In `src/modeling/SketchHost.h`, before the closing namespace, add (and `#include <TopoDS_Face.hxx>` / `<TopoDS_Shape.hxx>` at the top, `namespace materializr { class Sketch; }` is already provided through `FaceAnchor.h`):

```cpp
// The planar face of `body` that `sk` was drawn on, matched by geometry: normal
// parallel to the sketch's and the sketch origin within 0.05 mm of the face
// plane; faces with holes are preferred (they are what users sketch on). Null
// when nothing matches (the host face moved or no longer exists).
TopoDS_Face matchSourceFace(const TopoDS_Shape& body, const Sketch& sk);

// Sets `sk`'s source face from matchSourceFace; leaves it unchanged on a miss.
void bindSketchSourceFace(const TopoDS_Shape& body, Sketch& sk);
```

In `src/modeling/SketchHost.cpp` add includes `"Sketch.h"`, `<BRep_Tool.hxx>`, `<BRepTools.hxx>`, `<Geom_Plane.hxx>`, `<TopExp_Explorer.hxx>`, `<TopoDS.hxx>`, `<gp_Pln.hxx>`, `<cmath>`, and inside `namespace materializr` (this is the loop from `Application::ensureSketchSourceFace`, moved verbatim, same tolerances):

```cpp
TopoDS_Face matchSourceFace(const TopoDS_Shape& body, const Sketch& sk) {
    if (body.IsNull()) return TopoDS_Face();
    const gp_Pln& sketchPln = sk.getPlane();
    gp_Pnt sO = sketchPln.Location();
    gp_Dir sN = sketchPln.Axis().Direction();
    // Two passes - first prefer faces that have inner wires (faces with holes)
    // since those are usually what the user sketched on; second pass accepts
    // the first geometric match. Tolerances loose enough to survive a
    // save/load + history-replay round trip without matching unrelated
    // parallel faces.
    auto matchPass = [&](bool requireHoles) -> TopoDS_Face {
        TopoDS_Face hit;
        for (TopExp_Explorer ex(body, TopAbs_FACE); ex.More(); ex.Next()) {
            TopoDS_Face f = TopoDS::Face(ex.Current());
            Handle(Geom_Surface) surf = BRep_Tool::Surface(f);
            if (surf.IsNull()) continue;
            Handle(Geom_Plane) gpln = Handle(Geom_Plane)::DownCast(surf);
            if (gpln.IsNull()) continue;
            gp_Pln fPln = gpln->Pln();
            gp_Dir fN = fPln.Axis().Direction();
            // Normals parallel (either direction). Tolerance ~0.6 degrees.
            if (std::abs(sN.Dot(fN)) < 0.9999) continue;
            // Sketch origin should lie on the face's plane within 0.05 mm.
            gp_Pnt fO = fPln.Location();
            gp_Vec d(fO, sO);
            if (std::abs(d.Dot(gp_Vec(fN))) > 0.05) continue;
            if (requireHoles) {
                TopoDS_Wire outer = BRepTools::OuterWire(f);
                int wireCount = 0;
                for (TopExp_Explorer we(f, TopAbs_WIRE); we.More(); we.Next()) ++wireCount;
                if (wireCount < 2 || outer.IsNull()) continue;
            }
            hit = f;
            break;
        }
        return hit;
    };
    TopoDS_Face f = matchPass(/*requireHoles=*/true);
    if (f.IsNull()) f = matchPass(/*requireHoles=*/false);
    return f;
}

void bindSketchSourceFace(const TopoDS_Shape& body, Sketch& sk) {
    TopoDS_Face f = matchSourceFace(body, sk);
    if (!f.IsNull()) sk.setSourceFace(f);
}
```

- [ ] **Step 4: Make `Application::ensureSketchSourceFace` call it**

In `src/app/Application.cpp` add `#include "../modeling/SketchHost.h"` with the other modeling includes. In `ensureSketchSourceFace`, after the line `if (body.IsNull()) return;` replace everything from `const gp_Pln& sketchPln = sk->getPlane();` through `if (!f.IsNull()) sk->setSourceFace(f);` (the `matchPass` lambda and the two-pass calls) with:

```cpp
    materializr::bindSketchSourceFace(body, *sk);
```

- [ ] **Step 5: Make the test helper use the core function**

In `tests/history_torture.h`, replace the body of `bindSourceFace` after `if (body.IsNull()) return;` (from `gp_Pnt sO = ...` to the closing `if (!f.IsNull()) sk->setSourceFace(f);`) with `materializr::bindSketchSourceFace(body, *sk);`, add `#include "modeling/SketchHost.h"` to the includes, and delete the comment line "Task 5 replaces this with the core helper it is extracted into." (it now is).

- [ ] **Step 6: Run**

```bash
cmake --build build_new -j"$(sysctl -n hw.ncpu)" --target test_sketch_host test_history_torture test_reload_edit test_full_replay
./build_new/tests/test_sketch_host
./build_new/tests/test_history_torture 2>&1 | grep -aE "PASSED|FAILED  \]" | head
./build_new/tests/test_reload_edit | tail -1
```

Expected: `SketchHostFace` passes; the torture suite shows the same result as after Task 3 (E2 and E2b still failing, everything else passing); reload suites pass.

- [ ] **Step 7: Commit**

```bash
git add src/modeling/SketchHost.h src/modeling/SketchHost.cpp src/app/Application.cpp tests/history_torture.h tests/test_sketch_host.cpp tests/CMakeLists.txt
git commit -m "sketch: extract the source-face matcher into core (behaviour-preserving)"
```

## Task 6: Extrude cap registry

An extrude publishes its cap offsets (along its own sketch's axis, measured from the sketch plane) into a transient `Document` registry; sketches hosted on those caps read it. This lets `ExtrudeOp::execute` (which only receives a `Document&`) find the host without touching `History`.

**Lifetime and threading requirements (verified against the code).**
- The registry lives in the `Document` instance (never static or global) and is transient: cleared by `Document::clear()`, never serialized, rebuilt by replay and by `ExtrudeOp::rehydrateFromReload`.
- Every project load starts from an empty registry: `ProjectIO::load` calls `doc.clear()` before it reads anything (`src/io/ProjectIO.cpp` ~919, also used by `VersionManager::restoreVersion`), and `Application::loadProjectAt` (`src/app/Application.cpp` ~4502) and the close/new path (~4768) call `m_document->clear()`. Nothing else has to clear it.
- Threading finding: `ExtrudeOp::execute` on the LIVE document runs on the main thread only (`History::editStep`, `replayAll`, `insertStepAndReplay`, the sketch-edit cascade, undo/redo). The workers that exist do not reach it: the Thread re-cut worker (`Application::launchThreadRecut`, `Application_InteractiveOps.cpp` ~2547, declared in `Application.h` ~1488) runs `ThreadOp::buildResult` on a deep-copied body, with no `Document` and no `ExtrudeOp`; the section overlay worker (`Application_Viewport.cpp` ~760) and the thumbnail peek thread (`Application_Dialogs.cpp` ~6310) touch neither ops nor the document. The one path that DOES execute an op off-thread, `SnapshotPreviewJob::run` (`src/app/SnapshotPreview.cpp` ~46), executes it against a private scratch `Document` created for the job: it has its own registry, and it has no sketches, so `publishSketchCaps` returns at once. Conclusion: no locking is needed, provided the registry stays per `Document` instance and any code that runs an op off-thread keeps using a private `Document`. The test `SketchCaps.EachDocumentOwnsItsRegistry` pins the per-instance rule.

**Files:**
- Modify: `src/core/Document.h`, `src/core/Document.cpp` (`clear()`, ~665)
- Modify: `src/modeling/ExtrudeOp.h`, `src/modeling/ExtrudeOp.cpp`
- Test: `tests/test_sketch_host.cpp`

**Interfaces:**
- Produces: `Document::SketchCaps { double start, end; int bodyId; }`, `Document::setSketchCaps(int, SketchCaps)`, `Document::clearSketchCaps(int)`, `bool Document::sketchCaps(int, SketchCaps&) const`; private `ExtrudeOp::publishSketchCaps(Document&) const`.
- Convention: offsets are signed distances along the HOST SKETCH's plane axis from its plane. Normal direction: start 0, end `distance * s`. Symmetric: start `-distance*s/2`, end `+distance*s/2`. `s` = dot of the extrude's actual sweep direction (the profile face normal, which `execute` sweeps along) with the sketch axis, so a pocket whose profile face points the other way still reports its floor correctly.

- [ ] **Step 1: Write the failing tests**

Append to `tests/test_sketch_host.cpp`:

```cpp
namespace {
// Pad S1 (rect 40x30 at z=0) with the given direction and distance; returns the op.
ExtrudeOp* pushPad(Model& m, double dist, ExtrudeDirection dir) {
    auto s = std::make_shared<Sketch>();
    s->setPlane(gp_Pln(gp_Ax3(gp_Pnt(0, 0, 0), gp_Dir(0, 0, 1), gp_Dir(1, 0, 0))));
    s->addRectangle(glm::vec2(0, 0), glm::vec2(40, 30));
    m.s1 = m.doc.addSketch(s, "S1");
    auto e = std::make_unique<ExtrudeOp>();
    e->setProfile(regionAt(*s, 5, 5));
    e->setDistance(dist);
    e->setDirection(dir);
    e->setMode(ExtrudeMode::NewBody);
    e->setSketchSource(m.s1);
    ExtrudeOp* p = e.get();
    EXPECT_TRUE(m.hist.pushOperation(std::move(e), m.doc));
    m.bid = p->createdBodyId();
    return p;
}
} // namespace

TEST(SketchCaps, NormalExtrudePublishesStartAtPlaneAndEndAtDistance) {
    Model m;
    pushPad(m, 10.0, ExtrudeDirection::Normal);
    Document::SketchCaps c;
    ASSERT_TRUE(m.doc.sketchCaps(m.s1, c));
    EXPECT_NEAR(c.start, 0.0, 1e-9);
    EXPECT_NEAR(c.end, 10.0, 1e-9);
    EXPECT_EQ(c.bodyId, m.bid);
}

TEST(SketchCaps, SymmetricExtrudeStraddlesThePlane) {
    Model m;
    pushPad(m, 10.0, ExtrudeDirection::Symmetric);
    Document::SketchCaps c;
    ASSERT_TRUE(m.doc.sketchCaps(m.s1, c));
    EXPECT_NEAR(c.start, -5.0, 1e-9);
    EXPECT_NEAR(c.end, 5.0, 1e-9);
}

TEST(SketchCaps, RepublishedOnLengthEditAndClearedByUndo) {
    Model m;
    ExtrudeOp* p = pushPad(m, 10.0, ExtrudeDirection::Normal);
    ASSERT_TRUE(setPadLength(m, 20));
    Document::SketchCaps c;
    ASSERT_TRUE(m.doc.sketchCaps(m.s1, c));
    EXPECT_NEAR(c.end, 20.0, 1e-9);
    ASSERT_TRUE(p->undo(m.doc));
    EXPECT_FALSE(m.doc.sketchCaps(m.s1, c)) << "an undone host must not leave stale caps behind";
}

// Lifetime: the registry is transient. Document::clear() and every project load
// drop it (ProjectIO::load clears the document first), and nothing writes it to
// the project file.
TEST(SketchCaps, DocumentClearDropsThem) {
    Model m;
    pushPad(m, 10.0, ExtrudeDirection::Normal);
    Document::SketchCaps c;
    ASSERT_TRUE(m.doc.sketchCaps(m.s1, c));
    m.doc.clear();
    EXPECT_FALSE(m.doc.sketchCaps(m.s1, c));
}

TEST(SketchCaps, ProjectLoadDropsThemAndTheyAreNeverSerialized) {
    Model m;
    pushPad(m, 10.0, ExtrudeDirection::Normal);
    Document::SketchCaps c;
    ASSERT_TRUE(m.doc.sketchCaps(m.s1, c));
    const std::string path = mzrtest::tmpPath("sketch_caps_lifetime.materializr");
    ASSERT_TRUE(ProjectIO::save(path, m.doc).success);

    Document fresh;
    ASSERT_TRUE(ProjectIO::load(path, fresh).success);
    EXPECT_FALSE(fresh.sketchCaps(m.s1, c)) << "the registry must never be serialized";

    ASSERT_TRUE(ProjectIO::load(path, m.doc).success);   // reload INTO the live document
    EXPECT_FALSE(m.doc.sketchCaps(m.s1, c)) << "a project load must drop stale caps";
}

// Threading rule: off-thread previews execute an op against a private scratch
// Document (SnapshotPreviewJob), so the registry must be per Document, never
// shared or static.
TEST(SketchCaps, EachDocumentOwnsItsRegistry) {
    Model m;
    pushPad(m, 10.0, ExtrudeDirection::Normal);
    Document scratch;
    Document::SketchCaps c;
    EXPECT_FALSE(scratch.sketchCaps(m.s1, c));
    scratch.setSketchCaps(m.s1, Document::SketchCaps{1.0, 2.0, 7});
    Document::SketchCaps live;
    ASSERT_TRUE(m.doc.sketchCaps(m.s1, live));
    EXPECT_NEAR(live.end, 10.0, 1e-9) << "a scratch document must not touch the live registry";
}
```

- [ ] **Step 2: Run to verify failure**

```bash
cmake --build build_new --target test_sketch_host 2>&1 | grep -E "error" | head -3
```

Expected: `no type named 'SketchCaps' in 'Document'`.

- [ ] **Step 3: Add the registry to `Document`**

In `src/core/Document.h`, next to the cascade-override methods (~346), add:

```cpp
    // Cap positions of the extrude that last ran from sketch `sketchId`:
    // signed mm along that sketch's plane axis, measured from its plane
    // (start = the cap on/near the plane, end = the far cap; a symmetric
    // extrude straddles it). Written by ExtrudeOp, read by sketches drawn on
    // those caps (SketchHost). Transient: never saved, rebuilt by replay and
    // by ExtrudeOp::rehydrateFromReload. `bodyId` = the body the extrude
    // built or modified.
    struct SketchCaps { double start = 0.0; double end = 0.0; int bodyId = -1; };
    void setSketchCaps(int sketchId, const SketchCaps& c) { m_sketchCaps[sketchId] = c; }
    void clearSketchCaps(int sketchId) { m_sketchCaps.erase(sketchId); }
    bool sketchCaps(int sketchId, SketchCaps& out) const {
        auto it = m_sketchCaps.find(sketchId);
        if (it == m_sketchCaps.end()) return false;
        out = it->second;
        return true;
    }
```

and next to `m_cascadeSketchOverrides` (~443): `std::map<int, SketchCaps> m_sketchCaps;`. In `Document::clear()` (`src/core/Document.cpp` ~665) add `m_sketchCaps.clear();` after `m_sketches.clear();`.

- [ ] **Step 4: Share the profile normal and publish caps**

In `src/modeling/ExtrudeOp.cpp`, inside the existing anonymous namespace near the top (before `pointsInsideFace`), add:

```cpp
// The normal `execute` sweeps along: the first face of the profile (islands of
// one sketch are coplanar), default +Z when there is none.
gp_Vec profileFaceNormal(const TopoDS_Shape& profile) {
    gp_Vec faceNormal(0, 0, 1);
    TopoDS_Shape normShape = profile;
    if (normShape.ShapeType() != TopAbs_FACE) {
        TopExp_Explorer fx(normShape, TopAbs_FACE);
        if (fx.More()) normShape = fx.Current();
    }
    if (normShape.ShapeType() == TopAbs_FACE) {
        BRepGProp_Face prop(TopoDS::Face(normShape));
        gp_Pnt center;
        gp_Vec norm;
        double u1, u2, v1, v2;
        prop.Bounds(u1, u2, v1, v2);
        prop.Normal((u1 + u2) * 0.5, (v1 + v2) * 0.5, center, norm);
        if (norm.Magnitude() > 1e-10) faceNormal = norm.Normalized();
    }
    return faceNormal;
}
```

In `execute`, replace the block from `gp_Vec faceNormal(0, 0, 1); // default Z` through the closing brace of `if (normShape.ShapeType() == TopAbs_FACE) { ... }` with `const gp_Vec faceNormal = profileFaceNormal(m_profile);` (keep the preceding explanatory comment).

Add the method (after `rebuildProfileFromSketch`):

```cpp
void ExtrudeOp::publishSketchCaps(Document& doc) const {
    if (m_sketchId < 0 || m_profile.IsNull()) return;
    auto sk = doc.getSketch(m_sketchId);
    if (!sk) return;
    // Signed distance the sweep covers along the sketch axis: the sweep follows
    // the profile face normal, which can point either way relative to the axis.
    const double s = profileFaceNormal(m_profile).Dot(gp_Vec(sk->getPlane().Axis().Direction()));
    const double along = m_distance * s;
    Document::SketchCaps c;
    if (m_direction == ExtrudeDirection::Symmetric) {
        c.start = -along / 2.0;
        c.end = along / 2.0;
    } else {
        c.start = 0.0;
        c.end = along;
    }
    c.bodyId = (m_mode == ExtrudeMode::NewBody) ? m_createdBodyId : m_targetBodyId;
    doc.setSketchCaps(m_sketchId, c);
}
```

Declare it in `ExtrudeOp.h` (private): `void publishSketchCaps(Document& doc) const;`.

Call it: at the end of `execute`'s `try` block, replace the final `return true;` (the one after the `switch (m_mode)`) with `publishSketchCaps(doc); return true;`. At the end of `rehydrateFromReload`, replace the final `return true;` with `publishSketchCaps(doc); return true;` (so a freshly loaded project has caps before any replay). At the very start of `undo` (before its `try`), add `doc.clearSketchCaps(m_sketchId);`.

- [ ] **Step 5: Run**

```bash
cmake --build build_new -j"$(sysctl -n hw.ncpu)" --target test_sketch_host test_history_torture test_reload_edit test_full_replay test_sketch_edit_cascade
./build_new/tests/test_sketch_host
./build_new/tests/test_reload_edit | tail -1
./build_new/tests/test_full_replay | tail -1
./build_new/tests/test_sketch_edit_cascade | tail -1
```

Expected: `SketchHostFace` and the five `SketchCaps` cases pass; existing suites pass.

- [ ] **Step 6: Commit**

```bash
git add src/core/Document.h src/core/Document.cpp src/modeling/ExtrudeOp.h src/modeling/ExtrudeOp.cpp tests/test_sketch_host.cpp
git commit -m "extrude: publish cap offsets so sketches drawn on its caps can find their host"
```

## Task 7: CAP-1, sketches on an extrude cap follow it (acceptance cases E2, E2b)

**Files:**
- Modify: `src/modeling/SketchHost.h`, `src/modeling/SketchHost.cpp`
- Modify: `src/modeling/ExtrudeOp.cpp` (`execute` hook)
- Modify: `src/app/Application.cpp` (`enterSketchOnFace`, ~5905)
- Modify: `tests/history_torture.h` (capture in `build`)
- Test: `tests/test_sketch_host.cpp`

**Interfaces:**
- Consumes: Task 4 `SketchHost`, Task 5 `bindSketchSourceFace`, Task 6 `Document::sketchCaps`.
- Produces: `void materializr::captureSketchHost(const Document& doc, Sketch& sk, const TopoDS_Face& picked, int sourceBodyId)` (sets `sk.host()`; a no-op leaving `None` when no host is recognised) and `bool materializr::applySketchHost(Document& doc, int sketchId)` (moves the sketch plane to follow its host; returns true when it moved).

**Formula.** Target height of the sketch plane along the host sketch axis `n`: `along(hostPlane.Location, n) + (side ? caps.end : caps.start) + off0`, using the host sketch's CURRENT plane. Composing through the host's current plane makes chains work in one replay pass and keeps the result invariant under rigid motion of body plus sketches (verified in spike 2, cases U6a and U7a/b). Translate the plane; never rebuild it from `gp_Ax3(loc, n, x)` (that mirrors y on a flipped-normal, left-handed plane: the bottom-cap failure found in spike 1).

- [ ] **Step 1: Write the failing tests**

Append to `tests/test_sketch_host.cpp`:

```cpp
// A sketch drawn on the picked face records its host through the same
// production entry the app uses (Application::enterSketchOnFace calls it).
TEST(SketchHostCapture, TopFaceOfAPadRecordsTheEndCap) {
    auto m = build(Params{});
    ASSERT_TRUE(m->err.empty()) << m->err;
    const SketchHost& h = m->doc.getSketch(m->s2)->host();
    ASSERT_TRUE(h.isSet());
    EXPECT_EQ(h.kind, SketchHost::Kind::ExtrudeCap);
    EXPECT_EQ(h.hostSketchId, m->s1);
    EXPECT_EQ(h.side, 1);
    EXPECT_NEAR(h.off0, 0.0, 1e-6);
}

TEST(SketchHostFollow, E2_PadLength10To20InSessionAndAfterReload) {
    auto m = build(Params{});
    ASSERT_TRUE(m->err.empty()) << m->err;
    auto r = saveAndReload(*m, "host_e2");
    ASSERT_TRUE(r->doc.getSketch(r->s2)->host().isSet()) << "HOST must survive the project file";
    ASSERT_TRUE(setPadLength(*r, 20));
    Params fp; fp.T = 20;
    EXPECT_TRUE(matchesFresh(*r, fp));
}

TEST(SketchHostFollow, E2b_LargeGrowthAndShrink) {
    for (double T : {25.0, 8.0}) {
        auto m = build(Params{});
        ASSERT_TRUE(m->err.empty()) << m->err;
        ASSERT_TRUE(setPadLength(*m, T)) << "T=" << T;
        Params fp; fp.T = T;
        EXPECT_TRUE(matchesFresh(*m, fp)) << "T=" << T;
    }
}

TEST(SketchHostFollow, WidthEditDoesNotMoveThePlane) {
    auto m = build(Params{});
    ASSERT_TRUE(m->err.empty()) << m->err;
    const gp_Pnt before = m->doc.getSketch(m->s2)->getPlane().Location();
    ASSERT_TRUE(setWidth(*m, 60));
    const gp_Pnt after = m->doc.getSketch(m->s2)->getPlane().Location();
    EXPECT_NEAR(before.Z(), after.Z(), 1e-9);
    Params fp; fp.W = 60;
    EXPECT_TRUE(matchesFresh(*m, fp));
}

TEST(SketchHostFollow, DetachedSketchIsLeftAlone) {
    auto m = build(Params{});
    ASSERT_TRUE(m->err.empty()) << m->err;
    m->doc.getSketch(m->s2)->setDetachedFromBody(true);
    ASSERT_TRUE(setPadLength(*m, 20));
    EXPECT_NEAR(m->doc.getSketch(m->s2)->getPlane().Location().Z(), 10.0, 1e-9)
        << "a detached sketch was deliberately broken out of unison and must not move";
}

TEST(SketchHostFollow, SuppressedHostIsSkippedNotMoved) {
    auto m = build(Params{});
    ASSERT_TRUE(m->err.empty()) << m->err;
    m->hist.setStepEnabled(0, false, m->doc);        // suppress the pad itself
    Document::SketchCaps c;
    EXPECT_FALSE(m->doc.sketchCaps(m->s1, c)) << "a suppressed host publishes no caps";
    EXPECT_FALSE(applySketchHost(m->doc, m->s2)) << "without caps the hook must do nothing";
}
```

Also in the same file, a bottom-cap and a chained case (they need small builders; keep them next to the tests):

```cpp
namespace {
// Pocket circle (r 1.5, depth 2) on `face` of the model's body; the sketch
// records its host through captureSketchHost exactly as the app does.
int pocketOnFace(Model& m, const TopoDS_Face& face, double wx, double wy, double wz, const char* name) {
    TopoDS_Shape body = m.doc.getBody(m.bid);
    gp_Pln pl = planeFromPickedFace(face, body);
    auto s = std::make_shared<Sketch>();
    s->setPlane(pl);
    s->setSourceBody(m.bid);
    s->setSourceFace(face);
    captureSketchHost(m.doc, *s, face, m.bid);
    glm::vec2 lc = toLocal(pl, wx, wy, wz);
    int c = s->addPoint(lc);
    s->addCircle(c, 1.5f);
    int sid = m.doc.addSketch(s, name);
    TopoDS_Face rf = regionAt(*s, lc.x, lc.y);
    // ExtrudeOp sweeps along the PROFILE FACE normal: pick the sign that goes into the body.
    BRepGProp_Face prop(rf);
    double u1, u2, v1, v2;
    prop.Bounds(u1, u2, v1, v2);
    gp_Pnt cc;
    gp_Vec nn;
    prop.Normal((u1 + u2) * 0.5, (v1 + v2) * 0.5, cc, nn);
    const double sign = nn.Dot(gp_Vec(pl.Axis().Direction())) > 0 ? -1 : 1;
    auto e = std::make_unique<ExtrudeOp>();
    e->setProfile(rf);
    e->setDistance(sign * 2.0);
    e->setMode(ExtrudeMode::Subtract);
    e->setTargetBody(m.bid);
    e->setSketchSource(sid);
    EXPECT_TRUE(m.hist.pushOperation(std::move(e), m.doc));
    return sid;
}

TopoDS_Face planarFaceAt(const TopoDS_Shape& body, double z, double nz) {
    for (TopExp_Explorer ex(body, TopAbs_FACE); ex.More(); ex.Next()) {
        BRepAdaptor_Surface s(TopoDS::Face(ex.Current()));
        if (s.GetType() == GeomAbs_Plane && std::abs(s.Plane().Location().Z() - z) < 1e-6 &&
            std::abs(s.Plane().Axis().Direction().Z()) > 0.999)
            return TopoDS::Face(ex.Current());
    }
    (void)nz;
    return TopoDS_Face();
}
} // namespace

TEST(SketchHostFollow, SketchOnTheBottomCapStaysOnTheSketchPlane) {
    Model m;
    pushPad(m, 10.0, ExtrudeDirection::Normal);
    TopoDS_Face bottom = planarFaceAt(m.doc.getBody(m.bid), 0.0, -1);
    ASSERT_FALSE(bottom.IsNull());
    int sid = pocketOnFace(m, bottom, 10, 15, 0, "S2");
    ASSERT_TRUE(m.doc.getSketch(sid)->host().isSet());
    EXPECT_EQ(m.doc.getSketch(sid)->host().side, 0);
    ASSERT_TRUE(setPadLength(m, 25));
    EXPECT_NEAR(m.doc.getSketch(sid)->getPlane().Location().Z(), 0.0, 1e-9);
    EXPECT_EQ(count(m.doc.getBody(m.bid), TopAbs_SHELL), 1);
}

TEST(SketchHostFollow, SymmetricPadTopCapFollowsLengthEdit) {
    Model m;
    pushPad(m, 10.0, ExtrudeDirection::Symmetric);              // z -5..5
    TopoDS_Face top = planarFaceAt(m.doc.getBody(m.bid), 5.0, 1);
    ASSERT_FALSE(top.IsNull());
    int sid = pocketOnFace(m, top, 10, 15, 5, "S2");
    ASSERT_TRUE(setPadLength(m, 20));                           // z -10..10
    EXPECT_NEAR(m.doc.getSketch(sid)->getPlane().Location().Z(), 10.0, 1e-9);
    EXPECT_EQ(count(m.doc.getBody(m.bid), TopAbs_SHELL), 1);
}

TEST(SketchHostFollow, ChainOfSketchesOnSketchesComposesInOnePass) {
    Model m;
    pushPad(m, 10.0, ExtrudeDirection::Normal);
    // Boss on the pad top (a union pad whose sketch is hosted on the pad's end cap) ...
    TopoDS_Face top = planarFaceAt(m.doc.getBody(m.bid), 10.0, 1);
    ASSERT_FALSE(top.IsNull());
    TopoDS_Shape body = m.doc.getBody(m.bid);
    gp_Pln pl = planeFromPickedFace(top, body);
    auto sb = std::make_shared<Sketch>();
    sb->setPlane(pl);
    sb->setSourceBody(m.bid);
    sb->setSourceFace(top);
    captureSketchHost(m.doc, *sb, top, m.bid);
    sb->addRectangle(toLocal(pl, 25, 10, 10), toLocal(pl, 35, 20, 10));
    int sbId = m.doc.addSketch(sb, "SB");
    auto eb = std::make_unique<ExtrudeOp>();
    eb->setProfile(regionAt(*sb, toLocal(pl, 30, 15, 10).x, toLocal(pl, 30, 15, 10).y));
    eb->setDistance(4.0);
    eb->setMode(ExtrudeMode::Union);
    eb->setTargetBody(m.bid);
    eb->setSketchSource(sbId);
    ASSERT_TRUE(m.hist.pushOperation(std::move(eb), m.doc));
    // ... and a pocket on the boss top (hosted on the boss extrude's end cap).
    TopoDS_Face bossTop = planarFaceAt(m.doc.getBody(m.bid), 14.0, 1);
    ASSERT_FALSE(bossTop.IsNull());
    int sid = pocketOnFace(m, bossTop, 30, 15, 14, "S3");
    ASSERT_EQ(m.doc.getSketch(sid)->host().hostSketchId, sbId);
    ASSERT_TRUE(setPadLength(m, 20));
    EXPECT_NEAR(m.doc.getSketch(sbId)->getPlane().Location().Z(), 20.0, 1e-9);
    EXPECT_NEAR(m.doc.getSketch(sid)->getPlane().Location().Z(), 24.0, 1e-9);
    EXPECT_EQ(count(m.doc.getBody(m.bid), TopAbs_SHELL), 1);
}
```

- [ ] **Step 2: Run to verify failure**

```bash
cmake --build build_new --target test_sketch_host 2>&1 | grep -E "error" | head -3
```

Expected: `use of undeclared identifier 'captureSketchHost'`.

- [ ] **Step 3: Implement capture and apply**

In `src/modeling/SketchHost.h` add (with `#include <TopoDS_Face.hxx>`; `class Document;` forward declaration is needed inside `namespace materializr` only if `Document` is in that namespace; check `core/Document.h`: it is declared as global `Document` in the tests, so forward-declare `class Document;` at global scope above `namespace materializr`):

```cpp
// Records on `sk` which extrude cap the picked face is (spec CAP-1). Called by
// Application::enterSketchOnFace right after the plane and source face are
// set. Leaves `sk.host()` as None when no extrude cap coincides with the
// plane and contains the pick (walls: see the Wall branch); nothing else in
// the sketch changes.
void captureSketchHost(const Document& doc, Sketch& sk,
                       const TopoDS_Face& picked, int sourceBodyId);

// Before an extrude consumes sketch `sketchId`: if the sketch has a host,
// translate its plane to follow the host cap or wall and re-bind its source
// face. Returns true when the plane moved (the caller then rebuilds its
// profile). A detached sketch, a sketch with no host, and a host whose caps
// are not published (suppressed or not yet executed) are left alone.
bool applySketchHost(Document& doc, int sketchId);
```

In `src/modeling/SketchHost.cpp` add includes `"../core/Document.h"`, `<BRepClass_FaceClassifier.hxx>`, `<BRepTools.hxx>`, `<ElSLib.hxx>`, `<Geom_Surface.hxx>` and inside `namespace materializr`:

```cpp
namespace {

constexpr double kHostTol = 1e-4;   // mm; a picked cap coincides with a cap plane to this

double along(const gp_Pnt& p, const gp_Dir& n) {
    return gp_Vec(gp_Pnt(0, 0, 0), p).Dot(gp_Vec(n));
}

// An interior point of `face` (centre of its UV box, then a small grid): the
// centroid of a face with holes may lie outside it.
bool interiorPoint(const TopoDS_Face& face, gp_Pnt& out) {
    try {
        Standard_Real u0, u1, v0, v1;
        BRepTools::UVBounds(face, u0, u1, v0, v1);
        Handle(Geom_Surface) surf = BRep_Tool::Surface(face);
        if (surf.IsNull()) return false;
        const double fr[5] = {0.5, 0.25, 0.75, 0.125, 0.875};
        for (double a : fr) {
            for (double b : fr) {
                gp_Pnt p = surf->Value(u0 + (u1 - u0) * a, v0 + (v1 - v0) * b);
                BRepClass_FaceClassifier cls(face, p, 1e-6);
                if (cls.State() == TopAbs_IN) { out = p; return true; }
            }
        }
    } catch (...) {}
    return false;
}

// True when `p` (projected onto host sketch `hs`'s plane along `n`) lies in
// one of that sketch's regions.
bool insideHostRegion(const Sketch& hs, const gp_Dir& n, const gp_Pnt& p) {
    const gp_Pln& pln = hs.getPlane();
    const double dz = along(pln.Location(), n) - along(p, n);
    gp_Pnt onPlane = p.Translated(gp_Vec(n) * dz);
    Standard_Real u, v;
    ElSLib::Parameters(pln, onPlane, u, v);
    for (const auto& r : hs.buildRegions())
        if (hs.isPointInRegion(r, glm::vec2(static_cast<float>(u), static_cast<float>(v))))
            return true;
    return false;
}

} // namespace

void captureSketchHost(const Document& doc, Sketch& sk,
                       const TopoDS_Face& picked, int sourceBodyId) {
    sk.setHost(SketchHost{});
    if (sourceBodyId < 0 || picked.IsNull()) return;
    gp_Pnt probe;
    if (!interiorPoint(picked, probe)) return;
    const gp_Dir sn = sk.getPlane().Axis().Direction();
    // Latest host first: a later extrude's cap is the one a user picks on.
    std::vector<int> ids = doc.getAllSketchIds();
    for (auto it = ids.rbegin(); it != ids.rend(); ++it) {
        Document::SketchCaps caps;
        if (!doc.sketchCaps(*it, caps) || caps.bodyId != sourceBodyId) continue;
        auto hs = doc.getSketch(*it);
        if (!hs) continue;
        const gp_Dir n = hs->getPlane().Axis().Direction();
        if (std::abs(n.Dot(sn)) < 0.9999) continue;
        const double base = along(hs->getPlane().Location(), n);
        const double w0 = along(sk.getPlane().Location(), n);
        const double capW[2] = {base + caps.start, base + caps.end};
        const bool onStart = std::abs(w0 - capW[0]) < kHostTol;
        const bool onEnd = std::abs(w0 - capW[1]) < kHostTol;
        if (onStart == onEnd) continue;          // neither, or a zero-length extrude
        if (!insideHostRegion(*hs, n, probe)) continue;
        SketchHost h;
        h.kind = SketchHost::Kind::ExtrudeCap;
        h.hostSketchId = *it;
        h.side = onEnd ? 1 : 0;
        h.off0 = w0 - capW[h.side];
        sk.setHost(h);
        return;
    }
}

bool applySketchHost(Document& doc, int sketchId) {
    auto sk = doc.getSketch(sketchId);
    if (!sk || sk->isDetachedFromBody() || !sk->host().isSet()) return false;
    const SketchHost& h = sk->host();
    auto hs = doc.getSketch(h.hostSketchId);
    if (!hs) return false;
    const gp_Dir sn = sk->getPlane().Axis().Direction();
    double shift = 0.0;
    if (h.kind == SketchHost::Kind::ExtrudeCap) {
        Document::SketchCaps caps;
        if (!doc.sketchCaps(h.hostSketchId, caps)) return false;   // suppressed or not yet run
        const gp_Dir n = hs->getPlane().Axis().Direction();
        const double target = along(hs->getPlane().Location(), n) +
                              (h.side ? caps.end : caps.start) + h.off0;
        shift = (target - along(sk->getPlane().Location(), n)) *
                (n.Dot(sn) > 0 ? 1.0 : -1.0);
    } else {
        return false;   // Wall hosts arrive in Task 8
    }
    if (std::abs(shift) < 1e-9) return false;
    // Translate; never rebuild the axes (a flipped-normal plane is left-handed
    // and gp_Ax3(loc, n, x) would mirror the sketch's y).
    sk->setPlane(sk->getPlane().Translated(gp_Vec(sn) * shift));
    sk->setSourceFace(TopoDS_Face());
    if (sk->getSourceBody() >= 0) {
        TopoDS_Shape body;
        try { body = doc.getBody(sk->getSourceBody()); } catch (...) {}
        if (!body.IsNull()) bindSketchSourceFace(body, *sk);
    }
    return true;
}
```

Note on the `shift` sign: `target - along(sketchLoc, n)` is the displacement along the host axis `n`; the plane is translated along its own axis `sn`, which is `n` or `-n`, hence the sign factor.

- [ ] **Step 4: Hook `ExtrudeOp::execute`**

In `src/modeling/ExtrudeOp.cpp` add `#include "SketchHost.h"` and, at the top of `execute` right after the `m_profile.IsNull()` check:

```cpp
    // A sketch drawn on an upstream cap follows that cap: move its plane first
    // (host caps were published by the host's own execute, which replay runs
    // earlier), then re-derive the profile on the new plane.
    if (m_sketchId >= 0 && materializr::applySketchHost(doc, m_sketchId)) {
        if (!rebuildProfileFromSketch(doc)) return false;
    }
```

- [ ] **Step 5: Capture in the app and in the test builder**

`src/app/Application.cpp`, `enterSketchOnFace`, immediately after `m_activeSketch->setSourceFace(face);` (~5906):

```cpp
        // Remember which extrude cap / wall this face is so the sketch follows
        // it when an upstream step moves it (spec CAP-1).
        materializr::captureSketchHost(*m_document, *m_activeSketch, face, sourceBodyId);
```

`tests/history_torture.h`, `build`, immediately after `s2->setSourceFace(top);`:

```cpp
    captureSketchHost(doc, *s2, top, m->bid);
```

(add `#include "modeling/SketchHost.h"` there if Task 5 did not already).

Note: `SketchPlugin.cpp` (~58) also sets a plane from a face but never sets `sourceBody`, so `captureSketchHost` would return early; that path stays as it is (see "Decisions and known gaps").

- [ ] **Step 6: Run everything that depends on these paths**

```bash
cmake --build build_new -j"$(sysctl -n hw.ncpu)"
./build_new/tests/test_sketch_host
./build_new/tests/test_history_torture 2>&1 | grep -aE "OK \]|FAILED|PASSED"
```

Expected: every `SketchHost*` case passes; in `test_history_torture` `E2_PadLength10To20_SketchOnTopFaceFollows` and `E2b_PadLength10To25` now pass, so the whole suite is green.

```bash
ctest --test-dir build_new --output-on-failure 2>&1 | tail -8
```

Expected: 100% of tests pass.

- [ ] **Step 7: Commit**

```bash
git add src/modeling/SketchHost.h src/modeling/SketchHost.cpp src/modeling/ExtrudeOp.cpp src/app/Application.cpp tests/history_torture.h tests/test_sketch_host.cpp
git commit -m "sketch on an extrude cap follows the cap when the extrude changes (CAP-1, E2, E2b)"
```

## Task 8: Wall hosts (sketch on a side face swept from a sketch line)

**Files:**
- Modify: `src/modeling/SketchHost.cpp` (capture and apply)
- Test: `tests/test_sketch_host.cpp`

**Interfaces:**
- Consumes: `FaceAnchor::compute` / `FaceAnchor::resolve` (real, `src/modeling/FaceAnchor.h`).

- [ ] **Step 1: Write the failing test**

Append to `tests/test_sketch_host.cpp`:

```cpp
TEST(SketchHostFollow, SketchOnAWallFollowsAWidthEdit) {
    Model m;
    pushPad(m, 10.0, ExtrudeDirection::Normal);              // 40 x 30 x 10, S1 lines on the base plane
    TopoDS_Shape body = m.doc.getBody(m.bid);
    TopoDS_Face wall;                                        // the x=40 side face
    for (TopExp_Explorer ex(body, TopAbs_FACE); ex.More(); ex.Next()) {
        BRepAdaptor_Surface s(TopoDS::Face(ex.Current()));
        if (s.GetType() == GeomAbs_Plane && std::abs(s.Plane().Location().X() - 40) < 1e-6 &&
            std::abs(s.Plane().Axis().Direction().X()) > 0.999)
            wall = TopoDS::Face(ex.Current());
    }
    ASSERT_FALSE(wall.IsNull());
    gp_Pln pl = planeFromPickedFace(wall, body);
    auto s = std::make_shared<Sketch>();
    s->setPlane(pl);
    s->setSourceBody(m.bid);
    s->setSourceFace(wall);
    captureSketchHost(m.doc, *s, wall, m.bid);
    ASSERT_EQ(s->host().kind, SketchHost::Kind::Wall);
    EXPECT_EQ(s->host().hostSketchId, m.s1);
    glm::vec2 lc = toLocal(pl, 40, 15, 5);
    int c = s->addPoint(lc);
    s->addCircle(c, 3.0f);
    int sid = m.doc.addSketch(s, "SW");
    TopoDS_Face rf = regionAt(*s, lc.x, lc.y);
    BRepGProp_Face prop(rf);
    double u1, u2, v1, v2;
    prop.Bounds(u1, u2, v1, v2);
    gp_Pnt cc;
    gp_Vec nn;
    prop.Normal((u1 + u2) * 0.5, (v1 + v2) * 0.5, cc, nn);
    auto e = std::make_unique<ExtrudeOp>();
    e->setProfile(rf);
    e->setDistance((nn.Dot(gp_Vec(pl.Axis().Direction())) > 0 ? -1 : 1) * 4.0);
    e->setMode(ExtrudeMode::Subtract);
    e->setTargetBody(m.bid);
    e->setSketchSource(sid);
    ASSERT_TRUE(m.hist.pushOperation(std::move(e), m.doc));

    ASSERT_TRUE(setWidth(m, 60));                            // the x=40 wall moves to x=60
    EXPECT_NEAR(m.doc.getSketch(sid)->getPlane().Location().X(), 60.0, 1e-6);
    EXPECT_EQ(count(m.doc.getBody(m.bid), TopAbs_SHELL), 1);
    EXPECT_FALSE(inAt(m.doc.getBody(m.bid), 58, 15, 5)) << "the hole must be cut into the moved wall";
}
```

- [ ] **Step 2: Run to verify failure**

```bash
cmake --build build_new --target test_sketch_host && ./build_new/tests/test_sketch_host --gtest_filter='SketchHostFollow.SketchOnAWall*'
```

Expected: FAIL at `ASSERT_EQ(s->host().kind, SketchHost::Kind::Wall)` (capture returns `None`).

- [ ] **Step 3: Capture a Wall anchor when no cap matches**

In `captureSketchHost` (Task 7), replace the final closing of the `for` loop's function end with a Wall fallback, i.e. after the `for` loop add:

```cpp
    // Not a cap: try a side wall, named by the host sketch line that swept it.
    TopoDS_Shape body;
    try { body = doc.getBody(sourceBodyId); } catch (...) { return; }
    if (body.IsNull()) return;
    TopTools_IndexedMapOfShape faceMap;
    TopExp::MapShapes(body, TopAbs_FACE, faceMap);
    std::vector<TopoDS_Face> faces;
    int pickedIdx = -1;
    for (int i = 1; i <= faceMap.Extent(); ++i) {
        faces.push_back(TopoDS::Face(faceMap(i)));
        if (faceMap(i).IsSame(picked)) pickedIdx = i - 1;
    }
    if (pickedIdx < 0) return;
    std::vector<FaceAnchor::SketchRef> refs;
    for (int sid : ids)
        if (auto s = doc.getSketch(sid)) refs.push_back({sid, s.get()});
    std::vector<FaceAnchor::Anchor> anchors = FaceAnchor::compute(faces, refs);
    if (anchors[pickedIdx].kind != FaceAnchor::Anchor::Wall) return;
    SketchHost h;
    h.kind = SketchHost::Kind::Wall;
    h.hostSketchId = anchors[pickedIdx].sketchId;
    h.anchor = anchors[pickedIdx];
    sk.setHost(h);
```

(Add `#include <TopExp.hxx>` and `<TopTools_IndexedMapOfShape.hxx>`. `refs` holds raw pointers; `doc.getSketch` returns a `shared_ptr` that `doc` keeps alive.)

- [ ] **Step 4: Apply a Wall host**

In `applySketchHost`, replace the `else { return false; // Wall hosts arrive in Task 8 }` branch with:

```cpp
    } else {
        TopoDS_Shape body;
        try { body = doc.getBody(sk->getSourceBody()); } catch (...) { return false; }
        if (body.IsNull()) return false;
        std::vector<FaceAnchor::SketchRef> refs{{h.hostSketchId, hs.get()}};
        std::vector<TopoDS_Face> found;
        if (!FaceAnchor::resolve({h.anchor}, refs, body, found) || found.empty()) return false;
        Handle(Geom_Plane) g = Handle(Geom_Plane)::DownCast(BRep_Tool::Surface(found[0]));
        if (g.IsNull()) return false;
        const gp_Pln wallPln = g->Pln();
        if (std::abs(wallPln.Axis().Direction().Dot(sn)) < 0.999) return false;   // resolved to another face
        shift = gp_Vec(sk->getPlane().Location(), wallPln.Location()).Dot(gp_Vec(sn));
    }
```

- [ ] **Step 5: Run**

```bash
cmake --build build_new -j"$(sysctl -n hw.ncpu)" --target test_sketch_host test_history_torture
./build_new/tests/test_sketch_host
./build_new/tests/test_history_torture | tail -1
```

Expected: all pass, including the wall case.

- [ ] **Step 6: Commit**

```bash
git add src/modeling/SketchHost.cpp tests/test_sketch_host.cpp
git commit -m "sketch: wall hosts re-resolve through FaceAnchor Wall anchors (CAP-1)"
```

## Task 9: CAP-3, a queryable status on degraded steps, shown on the history row

Three conditions raise a status on the affected `ExtrudeOp` step: (1) `rebuildProfileFromSketch` could not follow the sketch: it used a saved-footprint fallback (the load-time-only branches from Task 2, including the load-time case of the regions-missing branch), or it kept the last good profile because the step's recorded sketch region is gone from a multi-region sketch (flagged whenever it fires, in-session and after a load), (2) the step's sketch was drawn on a face that no longer exists and has no host to follow ("lost host face": chamfer/fillet-created faces, projects saved before Task 7), (3) a cut removed no material (the H6 pocket that ends up outside the shrunken body). The status lives on `Operation`, so any consumer (UI, tests, later AI tools) reads `op->status()`.

**Files:**
- Modify: `src/core/Operation.h`
- Modify: `src/modeling/ExtrudeOp.h`, `src/modeling/ExtrudeOp.cpp`
- Modify: `src/ui/HistoryPanel.cpp` (~166-200)
- Modify: `src/app/Application_InteractiveOps.cpp` (`cascadeFromSketchEdit`, toast)
- Create: `tests/test_history_flags.cpp`
- Modify: `tests/CMakeLists.txt`, `tests/test_extrude_recovered_profile.cpp`

**Interfaces:**
- Produces: `const std::string& Operation::status() const` (empty = healthy), `void Operation::setStatus(std::string)`; private `ExtrudeOp::m_profileNote`, `m_execNote`, `refreshStatus()`.

- [ ] **Step 1: Write the failing tests**

`tests/test_history_flags.cpp`:

```cpp
// CAP-3: a step that cannot honor its recorded intent is flagged on the step,
// queryable from the core API (Operation::status), never only logged.
#include "history_torture.h"

using namespace torture;

namespace {
const Operation* pocketStep(Model& m) {
    return m.hist.getStep(m.hist.stepCount() - 1);
}
} // namespace

TEST(HistoryFlags, HealthyModelHasNoStatusAnywhere) {
    auto m = build(Params{});
    ASSERT_TRUE(m->err.empty()) << m->err;
    for (int i = 0; i < m->hist.stepCount(); ++i)
        EXPECT_TRUE(m->hist.getStep(i)->status().empty()) << "step " << i;
    ASSERT_TRUE(setPadLength(*m, 20));
    for (int i = 0; i < m->hist.stepCount(); ++i)
        EXPECT_TRUE(m->hist.getStep(i)->status().empty()) << "step " << i << " after a followed edit";
}

// Lost host face: a sketch drawn on a face, with no host reference (a project
// saved before hosts existed, or a chamfer-created face), whose face is gone
// after the edit.
TEST(HistoryFlags, SketchThatLostItsFaceFlagsItsStep) {
    auto m = build(Params{});
    ASSERT_TRUE(m->err.empty()) << m->err;
    m->doc.getSketch(m->s2)->setHost(SketchHost{});          // simulate "no host"
    ASSERT_TRUE(setPadLength(*m, 20));
    const std::string s = pocketStep(*m)->status();
    EXPECT_NE(s.find("face"), std::string::npos) << "status was: '" << s << "'";
}

// A cut that removes nothing (H6: the pocket ends up outside the body). The
// base sketch is narrowed to 4 wide, so the pocket circle (x 6..14) misses it.
TEST(HistoryFlags, CutThatRemovesNothingIsFlaggedAndClearsWhenItCutsAgain) {
    Params p;
    p.fillet = false;   // a 4 wide body cannot carry the r3 fillets
    auto m = build(p);
    ASSERT_TRUE(m->err.empty()) << m->err;
    auto s1 = m->doc.getSketch(m->s1);
    auto moveEdge = [&](float from, float to) {
        for (auto pt : std::vector<SketchPoint>(s1->getPoints()))
            if (std::abs(pt.pos.x - from) < 1e-4f)
                s1->movePoint(pt.id, glm::vec2(to, pt.pos.y));
    };
    moveEdge(40.0f, 4.0f);
    ASSERT_TRUE(cascadeSketchEdit(*m, m->s1));
    const std::string s = pocketStep(*m)->status();
    EXPECT_NE(s.find("no material"), std::string::npos) << "status was: '" << s << "'";
    // Widening the body again makes the pocket cut, and the flag clears.
    moveEdge(4.0f, 40.0f);
    ASSERT_TRUE(cascadeSketchEdit(*m, m->s1));
    EXPECT_TRUE(pocketStep(*m)->status().empty());
}
```

Append to `tests/CMakeLists.txt`:

```cmake

# test_history_flags - degraded steps carry a queryable status
add_executable(test_history_flags test_history_flags.cpp)
target_link_libraries(test_history_flags PRIVATE materializr_core gtest gtest_main)
add_test(NAME test_history_flags COMMAND test_history_flags)
```

Also extend the Task 2 balloon test in `tests/test_extrude_recovered_profile.cpp`: directly after `ASSERT_TRUE(rop->rehydrateFromReload(rs, doc));` add

```cpp
    EXPECT_FALSE(rop->status().empty()) << "the load-time footprint fallback must be flagged on the step";
```

and directly after the second `ASSERT_TRUE(rop->rebuildProfileFromSketch(doc));` add

```cpp
    EXPECT_TRUE(rop->status().empty()) << "a normal post-reload rebuild must clear the flag";
```

Also add the flag assertions for the other three fallbacks (Task 2 tests). In `PartialSeedMatchAfterReloadFollowsTheSketchLikeInSession`: in the load-time block after the volume expectation add `EXPECT_FALSE(f.rop->status().empty());`, and in the second block add `EXPECT_TRUE(f.rop->status().empty());` after the fixture line and again after the `edit` assertion. In `RegionWithoutSeedsFollowsTheSketchAfterReload`: after the first volume expectation add `EXPECT_FALSE(f.rop->status().empty()) << "the no-seed load-time fallback must be flagged";` and after the `edit` assertion add `EXPECT_TRUE(f.rop->status().empty());`. In the existing `SeedMissFallsBackToFootprintNotAllRegions`: directly after its `ASSERT_TRUE(rop->rebuildProfileFromSketch(doc));` add `EXPECT_FALSE(rop->status().empty()) << "a region that is gone must keep the last good profile and be flagged";`. In `RegionMovedAwayKeepsLastGoodProfileInSession`: directly after its `ASSERT_TRUE(op->rebuildProfileFromSketch(doc));` add the same expectation on `op->status()`. In `SingleRegionMovedAwayStillFollowsTheSketch`: directly after its `ASSERT_TRUE(op->rebuildProfileFromSketch(doc));` add `EXPECT_TRUE(op->status().empty()) << "following a single-region sketch is not a degraded result";`.

- [ ] **Step 2: Run to verify failure**

```bash
cmake -B build_new && cmake --build build_new --target test_history_flags test_extrude_recovered_profile 2>&1 | grep -E "error" | head -3
```

Expected: `no member named 'status' in 'Operation'`.

- [ ] **Step 3: `Operation::status`**

In `src/core/Operation.h`, next to `isEnabled` / `setEnabled` (~135):

```cpp
    // A short human-readable note when this step's last execute or rebuild gave
    // a degraded result the user must see (empty = healthy). Shown on the
    // history row and queryable from the core API; a degraded step is never
    // signalled only through a log line.
    const std::string& status() const { return m_status; }
    void setStatus(std::string s) { m_status = std::move(s); }
```

and next to `bool m_enabled = true;` (~267): `std::string m_status;`.

- [ ] **Step 4: ExtrudeOp notes**

`src/modeling/ExtrudeOp.h`, private:

```cpp
    // status() = m_profileNote (set while re-deriving the profile) followed by
    // m_execNote (set while executing). Kept separate so neither clears the
    // other's note.
    std::string m_profileNote;
    std::string m_execNote;
    void refreshStatus() {
        m_status = m_profileNote;
        if (!m_execNote.empty()) {
            if (!m_status.empty()) m_status += " ";
            m_status += m_execNote;
        }
    }
```

`src/modeling/ExtrudeOp.cpp`:

- In the anonymous namespace: `double solidVolume(const TopoDS_Shape& s) { GProp_GProps g; BRepGProp::VolumeProperties(s, g); return g.Mass(); }`.
- Start of `rebuildProfileFromSketch` (after the `m_sketchId < 0` early return): `m_profileNote.clear(); refreshStatus();`
- In each saved-footprint branch of `rebuildProfileFromSketch` (Task 2), directly before its `m_profile = m_recoveredProfile;`, and in the keep-last-good branch, set a note. Balloon branch:

```cpp
                m_profileNote = "Used the footprint saved in the project file: this step's sketch region grew after the file was saved.";
                refreshStatus();
```

  Partial seed match branch:

```cpp
            m_profileNote = "Used the footprint saved in the project file: part of this step's sketch region no longer matches the saved body.";
            refreshStatus();
```

  Regions-missing branch, keep-last-good (fires in-session AND after a load or a later edit), directly before its `return true;`:

```cpp
            m_profileNote = "Kept the last good shape: the sketch region this step was made from is gone from the sketch.";
            refreshStatus();
```

  Regions-missing branch, load-time footprint (inside `if (useSaved)`, before `m_profile = m_recoveredProfile;`):

```cpp
            m_profileNote = "Used the footprint saved in the project file: the sketch region this step was made from is gone from the sketch.";
            refreshStatus();
```

  No-seeds branch (the `else if (useSaved)` one):

```cpp
        m_profileNote = "Used the footprint saved in the project file: no region of this step's sketch could be matched.";
        refreshStatus();
```

  The note is cleared at the top of every `rebuildProfileFromSketch` (previous bullet), so a later rebuild that does not fall back clears the flag.

- In `execute`, after the Task 7 hook block:

```cpp
    m_execNote.clear();
    if (m_sketchId >= 0) {
        // A sketch drawn on a face, with nothing to follow it, whose face no
        // longer exists: the plane is stale and the step may be in the wrong
        // place. (Chamfer/fillet-created faces and projects saved before host
        // references land here.)
        auto sk = doc.getSketch(m_sketchId);
        if (sk && sk->getSourceBody() >= 0 && !sk->isDetachedFromBody() && !sk->host().isSet()) {
            TopoDS_Shape hostBody;
            try { hostBody = doc.getBody(sk->getSourceBody()); } catch (...) {}
            if (!hostBody.IsNull() && materializr::matchSourceFace(hostBody, *sk).IsNull())
                m_execNote = "The sketch for this step was drawn on a face that no longer exists, so it may be in the wrong place.";
        }
    }
    refreshStatus();
```

- In the `Subtract` case, immediately after `doc.updateBody(m_targetBodyId, cut.Shape());`:

```cpp
                if (solidVolume(m_previousTargetShape) - solidVolume(cut.Shape()) < 1e-6) {
                    if (!m_execNote.empty()) m_execNote += " ";
                    m_execNote += "This cut removed no material.";
                    refreshStatus();
                }
```

- Also `refreshStatus();` immediately before the final `publishSketchCaps(doc); return true;` in `execute` (covers the path where only the lost-face note was set earlier; harmless duplication of the call above is fine).

- [ ] **Step 5: Show it on the history row**

`src/ui/HistoryPanel.cpp`: change the label formatting

```cpp
        char label[256];
        std::snprintf(label, sizeof(label), "%d. %s%s%s",
                      i + 1,
                      detail.c_str(),
                      isDisabled ? " [disabled]" : "",
                      isFrozen ? " (frozen)" : "");
```

to

```cpp
        char label[256];
        std::snprintf(label, sizeof(label), "%d. %s%s%s%s",
                      i + 1,
                      detail.c_str(),
                      isDisabled ? " [disabled]" : "",
                      isFrozen ? " (frozen)" : "",
                      op->status().empty() ? "" : " [!]");
```

and directly after `if (ImGui::IsItemHovered()) m_hoveredStep = i; // drives the viewport preview` add:

```cpp
        if (ImGui::IsItemHovered() && !op->status().empty())
            ImGui::SetTooltip("%s", op->status().c_str());
```

- [ ] **Step 6: Tell the user after a cascade**

`src/app/Application_InteractiveOps.cpp`, `cascadeFromSketchEdit`: before the `bool ok = m_history->editStep(earliest, ...` line add

```cpp
    std::set<int> flaggedBefore;
    for (int i = 0; i < m_history->stepCount(); ++i)
        if (const Operation* op = m_history->getStep(i); op && !op->status().empty())
            flaggedBefore.insert(i);
```

and extend the final outcome chain: after the `} else if (!disabledSteps.empty()) { ... }` block add

```cpp
    else {
        int newlyFlagged = 0;
        for (int i = 0; i < m_history->stepCount(); ++i)
            if (const Operation* op = m_history->getStep(i);
                op && !op->status().empty() && !flaggedBefore.count(i))
                ++newlyFlagged;
        if (newlyFlagged > 0)
            showToast("Model updated - " + std::to_string(newlyFlagged) +
                      " step(s) need attention (marked [!] in History).", 7.0);
    }
```

(The `else` attaches to the `if (!ok) { ... } else if (!disabledSteps.empty()) { ... }` chain; keep the existing braces intact.)

- [ ] **Step 7: Run**

```bash
cmake --build build_new -j"$(sysctl -n hw.ncpu)"
./build_new/tests/test_history_flags
./build_new/tests/test_extrude_recovered_profile
ctest --test-dir build_new --output-on-failure 2>&1 | tail -6
```

Expected: `HistoryFlags` (3 cases), the balloon test and the region-gone tests (now also asserting the flag, and that a single-region follow stays unflagged) pass; the whole suite is green. The UI edits (`HistoryPanel.cpp`, the toast) are compile-checked by the full build but not exercised by a test: open a project in the app, edit the pad length of a sketch-on-face model with a hostless sketch, and confirm the `[!]` suffix and the tooltip on the pocket row.

- [ ] **Step 8: Commit**

```bash
git add src/core/Operation.h src/modeling/ExtrudeOp.h src/modeling/ExtrudeOp.cpp src/ui/HistoryPanel.cpp src/app/Application_InteractiveOps.cpp tests/test_history_flags.cpp tests/test_extrude_recovered_profile.cpp tests/CMakeLists.txt
git commit -m "history: queryable step status for the footprint fallback, lost host face and no-op cuts (CAP-3)"
```

## Task 10: Full verification and spec bookkeeping

**Files:**
- Modify: `docs/superpowers/specs/spec-onshape-grade-history/acceptance-cases.md` (point each case at its gtest)

- [ ] **Step 1: Full suite on macOS (the CI job that runs `ctest`)**

```bash
cd "/Users/laptop/Documents/Coding projects/Materialzr/materializr"
cmake --build build_new -j"$(sysctl -n hw.ncpu)"
ctest --test-dir build_new --output-on-failure 2>&1 | tail -10
```

Expected: `100% tests passed`, including `test_history_torture`, `test_sketch_host`, `test_sketch_host_io`, `test_edge_anchor_side`, `test_history_flags`, `test_extrude_recovered_profile`.

- [ ] **Step 2: Repo gates locally**

```bash
python3 tools/no_em_dashes.py
python3 tools/no_double_build.py --selftest && python3 tools/no_double_build.py
python3 tools/units_audit.py && git diff --exit-code docs/units-audit.md docs/units-audit-allow.txt
```

Expected: all exit 0. If `units_audit.py` reports changes, the new status strings or a formatted length triggered it; remove the length formatting rather than regenerating the audit file.

- [ ] **Step 3: Linux and Windows coverage (CI reality)**

- `.github/workflows/macos.yml` job `macOS (arm64)` runs `ctest --test-dir build --output-on-failure` and is the job the suite must pass in.
- `.github/workflows/windows.yml` also runs `ctest --test-dir build -C Release --output-on-failure` (line ~114); the new tests write project files through `mzrtest::tmpPath`, which is portable.
- `.github/workflows/linux.yml` builds an AppImage through the `Dockerfile` with `-DBUILD_TESTS=OFF` (`Dockerfile` line ~52) and runs no `ctest`. Spec CAP-7 asks for Linux as well: this plan does NOT change the Linux workflow. Decision for the owner: either add a Linux job that configures with `-DBUILD_TESTS=ON` and runs `ctest`, or run `ctest` once by hand in a Linux container before merging.

- [ ] **Step 4: Update the spec files**

The spec was already moved to `docs/superpowers/specs/spec-onshape-grade-history/` and its case E5 was already corrected (chamfer distance 6, face centroid at z = T - 3) and case H1c added on 2026-09-21; do not redo either. In `acceptance-cases.md` add a column or line mapping each case to its gtest (`HistoryTorture.E1c_*` (in-session shrink guards), `HistoryTorture.E2_...`, `HistoryTorture.E2b_...`, `HistoryTorture.H1_...`, `HistoryTorture.H1c_...`, `HistoryTorture.E5_...`, `ExtrudeRecoveredProfile.*`, `HistoryFlags.CutThatRemovesNothingIsFlagged`, ...). Change "Cases E2, E2b, E5, H1 and H1c must fail first, ..." to past tense: it is now history.

Add case H8 to `acceptance-cases.md`: region moved away from a multi-region sketch (two disjoint 10 x 10 squares, extrude A by 5, move A by +40 in x). Expected: the step keeps its last good profile (volume 500, region A at its old place) and is flagged, in-session and after a reload. At HEAD: after a reload 500 (via the saved footprint), in-session about 1000 (the unrelated region B is swept too). Map it to `ExtrudeRecoveredProfile.SeedMissFallsBackToFootprintNotAllRegions` (after reload) and `ExtrudeRecoveredProfile.RegionMovedAwayKeepsLastGoodProfileInSession`, and note that a single-region sketch keeps following the sketch (`ExtrudeRecoveredProfile.SingleRegionMovedAwayStillFollowsTheSketch`). `SPEC.md` needs no edit here: its CAP-3 success clause for this rule was written on 2026-09-21 and the determinism constraint stays strict.

- [ ] **Step 5: Commit**

```bash
git add docs/superpowers/specs/spec-onshape-grade-history/acceptance-cases.md
git commit -m "spec: acceptance cases point at their gtests; add case H8"
```

## Decisions and known gaps

1. **`PushPullOp` is not changed.** Its `execute` (~303-900) mixes precomputed preview results, per-target profiles and body reuse; a sketch consumed by a push/pull keeps today's behaviour (absolute plane). A hostless sketch there is not flagged either, because the lost-face check lives in `ExtrudeOp`. Follow-up plan: a `applySketchHost` call ahead of `rebuildProfileFromSketch(doc, sketchId)` in `PushPullOp` plus the same status note, with its own tests.
2. **Chamfer/fillet-created faces are flagged, not followed.** The face-lineage ids in `doc.bodyFaceIds` survived a replay in spike 2 and could host such sketches; that route was not tested inside a hook, so it is out of this plan. The lost-face status covers the silent-failure part of the problem (CAP-3).
3. **`SketchPlugin.cpp` (~58) creates sketches on faces without a `sourceBody`.** Such sketches get no host and no lost-face flag. Setting `sourceBody` there is a separate change with UI implications.
4. **Region gone: the step keeps its last good profile and is flagged, except in a single-region sketch.** Decided with the advisor on 2026-09-21 (CAP-3 clause in the spec): when the recorded region is gone from a sketch with other regions, `rebuildProfileFromSketch` keeps the profile the step already holds, flags it (Task 9), and never sweeps other regions or consults the saved footprint after a load; in-session and after a reload alike, so no divergence remains and no spec carve-out is needed. Trade-off to confirm with the owner: seed-miss detection cannot tell "moved or deleted" from "shrunk past every recorded seed", so in a multi-region sketch shrinking region A below the smallest seed fraction (x < 5 for a 40 wide region) now freezes its body and flags it, where HEAD swept every region. In a single-region sketch that case, and moving the whole sketch, keep following the sketch (`sketchFaces > 1` condition, tested by `SingleRegionMovedAwayStillFollowsTheSketch`); removing the condition gives the strict form but freezes those legitimate edits and breaks the H6-style narrowing scenario in Task 9. Follow-up: refresh the recorded seeds after every successful rebuild, which would close the shrink case for multi-region sketches too.
5. **Hosts must be extrude caps or Wall faces of an `ExtrudeOp` with a sketch.** Custom extrude direction is unimplemented in `ExtrudeOp` (it behaves as Normal) and out of scope; draft angle leaves cap positions unchanged (spike 2, case U2).
6. **`captureSketchHost` chooses the host by geometry** (cap plane coincides with the sketch plane, the pick lies inside a region of the host sketch, the host built or modified the picked body, latest host first). A cap shared coplanar by two extrudes of the same body whose footprints overlap the pick resolves to the later one.
7. **`test_*` mirrors of `Application` functions.** `history_torture.h` copies `captureProjectHistory`, `rebuildHistoryFromProject` and `cascadeFromSketchEdit`. Drift between the copies and `Application` is possible; each mirror carries a comment naming its source. Extracting them into `core/` would remove the risk and is a worthwhile follow-up.
8. **CAP-4, CAP-5 (draggable rollback bar) and CAP-8 (version snapshots) get separate plans.** The spec now includes CAP-8 and requires a visible, draggable rollback bar under CAP-5. Core already has `History::setBreakpoint/getBreakpoint`, and `HistoryPanel` draws the marker but offers "Set Breakpoint Here" only in a row context menu. `VersionManager` calls `ProjectIO::save(path, doc)` and `ProjectIO::load(path, doc)` without a `ProjectHistory` argument (`src/core/VersionManager.cpp` ~122 and ~156), so a restored snapshot probably has no editable history; this was not verified and belongs to the CAP-8 plan.
9. **Untested here:** the UI parts of Task 9 (`[!]`, tooltip, toast) are compile-checked only; the tasks marked as using code from the probes (Tasks 4 to 9) were written from the spike code and not compiled in this planning session, only `history_torture.h`, `test_history_torture.cpp` (its original eleven cases) and the balloon test were compiled and run out-of-tree against HEAD. The `E1c_*`, `H1c_*`, partial-seed-match, no-seed, region-moved-away (in-session twin) and single-region tests, and the `SketchCaps` lifetime tests, are reasoned from the code and the H1c probe run.

## Self-Review

**Spec coverage.**
- CAP-1 Face-attached sketches: Tasks 4-8 (E2, E2b, reload, bottom cap, symmetric, chain, wall, suppressed, detached) and Task 3 (the E5 chamfer-migration side finding listed under CAP-1 success). The success clause "H3 boss inserted upstream leaves the pocket on the original top face" is covered by the chain test plus `H3` being unchanged behaviour; a dedicated H3 gtest is not included (the boss variant of `Params` exists but no case uses it), see the gap note below.
- CAP-2: Task 2 (`H1` x3, `H1c` x2, the in-session `E1c` checkpoints, and unit tests for balloon, partial seed match, no seeds and the existing seed miss). All four saved-footprint uses are load-time only; the regions-missing branch is replaced by the keep-last-good rule (case H8, gap 4), with no spec carve-out.
- CAP-3: Task 9 (three flags, the first covering the load-time footprint fallbacks and the keep-last-good case, in-session and after a load; queryable, shown on the row); the "H6 flags the fillet as disabled" half already exists in `cascadeFromSketchEdit` (disable-and-retry plus toast) and is not re-tested here.
- CAP-4, CAP-5 (including the draggable rollback bar), CAP-6, CAP-8 (version snapshots): out of scope by design (separate plans).
- CAP-7: Tasks 1 and 10 (the suite runs under `ctest`; Linux CI gap documented in Task 10 Step 3).
- Constraints: determinism (Task 2, 7), old files (Task 4 tests), no stderr-only signalling (Task 9), C++ rules (all snippets use `catch (...)` around OCCT, no ImGui in `core/`/`modeling/`), serializable ids (Task 4).

**Gaps found and left visible:** no dedicated gtest for acceptance case H3 (boss inserted upstream) or H4 (suppress/delete fillet); both pass today through the existing engine and the `Params.boss` flag is available if the owner wants them added. The H6 pocket case is exercised by a narrowed-body scenario (base sketch 40 to 4 wide, no fillet), not by the exact "height 30 to 4" edit.

**Placeholder scan.** No TBD/TODO. Task 8's `captureSketchHost` edit is described as an addition after the loop and shows the full added code; Task 9 Step 4 lists each insertion point with its full code.

**Type consistency.** `SketchHost` / `Sketch::host()` / `setHost` (Task 4) are used with the same names in Tasks 5-9. `Document::SketchCaps{start,end,bodyId}` and `sketchCaps()` / `setSketchCaps()` / `clearSketchCaps()` (Task 6) match Task 7 and the tests. `matchSourceFace` / `bindSketchSourceFace` (Task 5) are used by Tasks 7 and 9. `Operation::status()` / `setStatus()` (Task 9) match the tests. `EdgeAnchor::Anchor::side` / `kSideUnknown` (Task 3) match the test file.

## Execution Handoff

Plan complete and saved to `docs/superpowers/plans/2026-09-21-history-correctness-cap1-cap3.md`. Two execution options:

1. **Subagent-Driven (recommended)** - a fresh subagent per task with review between tasks.
2. **Inline Execution** - execute tasks in this session with `superpowers:executing-plans`, batch execution with checkpoints.

Per the owner's standing rule this plan must go through a Codex adversarial plan review (`claudex-loop:codex-review`) and then get the owner's sign-off before any of Task 1 onward is executed; Codex is limited until 2026-09-22.
