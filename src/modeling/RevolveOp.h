#pragma once
#include "../core/Operation.h"
#include "../core/Document.h"
#include <TopoDS_Face.hxx>
#include <TopoDS_Shape.hxx>
#include <gp_Ax1.hxx>
#include <gp_Pnt.hxx>
#include <gp_Dir.hxx>
#include <string>

enum class RevolveMode { NewBody, Union, Subtract, Intersect };

namespace materializr { class Sketch; }

// Where the Lathe popup's axis comes from. An explicit source, not a
// priority between ids: a captured construction axis must never be
// overridden by a sketch line, nor the other way round.
enum class LatheAxisSource { World, Construction, SketchLine };
struct LatheAxisChoice {
    LatheAxisSource source = LatheAxisSource::World;
    int worldIdx = 2;      // user X / Y / Z (Z-up) -> world X / Z / Y
    int axisId = -1;       // construction axis (source == Construction)
    int sketchLineId = -1; // line of the profile's sketch (source == SketchLine)
    bool flip = false;     // negate the direction: sweep the other way
};

// The world axis a choice names. False when it names nothing usable: a
// deleted construction axis (no silent +Z fallback), an unknown or
// zero-length sketch line, or a missing sketch.
bool resolveLatheAxis(const Document& doc, const materializr::Sketch* sketch,
                      const LatheAxisChoice& choice, gp_Ax1& out);

// The first construction line of the sketch, in sketch order, or -1: the
// centre line the Lathe popup defaults to.
int defaultLatheAxisLine(const materializr::Sketch& sketch);

class RevolveOp : public Operation {
public:
    RevolveOp();
    ~RevolveOp() override = default;

    // Parameters
    void setProfile(const TopoDS_Shape& profile);
    void setAxis(const gp_Ax1& axis);
    void setAngle(double degrees); // 0-360
    void setMode(RevolveMode mode);
    void setTargetBody(int bodyId);
    // Remember the source sketch so the profile can be re-derived on project
    // reload (and by a future cascade-on-sketch-edit). -1 = not from a sketch.
    void setSketchSource(int sketchId) { m_sketchId = sketchId; }

    // The revolve kernel call execute() makes, shared with the Lathe preview
    // so what is shown is what Apply builds. Null on failure.
    static TopoDS_Shape revolveProfile(const TopoDS_Shape& profile, const gp_Ax1& axis,
                                       double angleDeg);
    // The region a Lathe revolves: the largest outer bounding box (its face
    // carries inner boundaries as holes). Null face when there is none.
    static TopoDS_Face largestRevolveProfile(const materializr::Sketch& sketch);

    // Re-derive m_profile from the source sketch's first closed region -
    // exactly what the Revolve popup used at creation time. Returns false if
    // there's no source sketch, it's gone, or it has no closed region.
    bool rebuildProfileFromSketch(Document& doc);

    // Getters
    double getAngle() const { return m_angle; }
    RevolveMode getMode() const { return m_mode; }
    int getTargetBody() const { return m_targetBodyId; }

    // Operation interface
    bool execute(Document& doc) override;
    bool undo(Document& doc) override;
    std::string name() const override { return "Lathe"; }
    std::string description() const override;
    void renderProperties() override;
    // typeId stays "revolve" so existing project files still load.
    std::string typeId() const override { return "revolve"; }
    OperationDiff captureDiff() const override;
    std::string serializeParams() const override;
    bool deserializeParams(const std::string& blob) override;
    bool rehydrateFromReload(const ReloadState& state, Document& doc) override;

private:
    TopoDS_Shape m_profile;
    int m_sketchId = -1; // source sketch for profile re-derivation
    gp_Ax1 m_axis = gp_Ax1(gp_Pnt(0, 0, 0), gp_Dir(0, 1, 0));
    double m_angle = 360.0;
    RevolveMode m_mode = RevolveMode::NewBody;
    int m_targetBodyId = -1;

    // For undo
    int m_createdBodyId = -1;
    TopoDS_Shape m_previousTargetShape;

    // Axis direction components for UI editing
    double m_axisDirX = 0.0;
    double m_axisDirY = 1.0;
    double m_axisDirZ = 0.0;
    double m_axisOriginX = 0.0;
    double m_axisOriginY = 0.0;
    double m_axisOriginZ = 0.0;
};
