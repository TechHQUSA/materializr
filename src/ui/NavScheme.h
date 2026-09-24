#pragma once
// Viewport navigation bindings: which mouse button + modifier chord orbits,
// pans and drag-zooms, plus presets that match other CAD tools. Pure data and
// logic (no ImGui / GL) so it unit-tests. Buttons are ImGuiMouseButton values.
#include <string>

namespace materializr {

constexpr int kNavLeft = 0, kNavRight = 1, kNavMiddle = 2;
constexpr int kNavShift = 1, kNavCtrl = 2, kNavAlt = 4; // modifier bitmask

struct NavBinding {
    int button = -1; // -1 = unbound
    int mods = 0;
    bool operator==(const NavBinding& o) const { return button == o.button && mods == o.mods; }
    bool operator!=(const NavBinding& o) const { return !(*this == o); }
};

struct NavScheme {
    NavBinding orbit, pan, panAlt, zoom; // zoom = drag-to-zoom; the wheel always zooms
    bool zoomUpZoomsIn = true;           // Blender zooms OUT on drag-up
    bool operator==(const NavScheme& o) const {
        return orbit == o.orbit && pan == o.pan && panAlt == o.panAlt && zoom == o.zoom &&
               zoomUpZoomsIn == o.zoomUpZoomsIn;
    }
    bool operator!=(const NavScheme& o) const { return !(*this == o); }
};

enum class NavPreset { Materializr, Fusion, Onshape, Blender, SolidWorks, Trackpad, Custom };
constexpr int kNavPresetCount = 6; // excluding Custom

enum class NavAction { None, Orbit, Pan, Zoom };

inline int navMods(bool shift, bool ctrl, bool alt) {
    return (shift ? kNavShift : 0) | (ctrl ? kNavCtrl : 0) | (alt ? kNavAlt : 0);
}

inline NavScheme navPreset(NavPreset p) {
    NavScheme s;
    switch (p) {
    case NavPreset::Fusion:
        s.orbit = {kNavMiddle, kNavShift};
        s.pan = {kNavMiddle, 0};
        s.zoom = {kNavMiddle, kNavCtrl | kNavShift};
        break;
    case NavPreset::Onshape:
        s.orbit = {kNavRight, 0};
        s.pan = {kNavMiddle, 0};
        s.panAlt = {kNavRight, kNavCtrl};
        break;
    case NavPreset::Blender:
        s.orbit = {kNavMiddle, 0};
        s.pan = {kNavMiddle, kNavShift};
        s.zoom = {kNavMiddle, kNavCtrl};
        s.zoomUpZoomsIn = false;
        break;
    case NavPreset::SolidWorks:
        s.orbit = {kNavMiddle, 0};
        s.pan = {kNavMiddle, kNavCtrl};
        s.zoom = {kNavMiddle, kNavShift};
        break;
    case NavPreset::Trackpad:
        s.orbit = {kNavLeft, 0};
        s.pan = {kNavLeft, kNavShift};
        break;
    case NavPreset::Materializr:
    case NavPreset::Custom:
        s.orbit = {kNavMiddle, 0};
        s.pan = {kNavRight, 0};
        s.panAlt = {kNavMiddle, kNavShift};
        break;
    }
    return s;
}

inline const char* navPresetName(NavPreset p) {
    switch (p) {
    case NavPreset::Materializr: return "Materializr";
    case NavPreset::Fusion:      return "Fusion 360";
    case NavPreset::Onshape:     return "Onshape";
    case NavPreset::Blender:     return "Blender";
    case NavPreset::SolidWorks:  return "SolidWorks";
    case NavPreset::Trackpad:    return "Trackpad";
    case NavPreset::Custom:      return "Custom";
    }
    return "Custom";
}

inline NavPreset matchPreset(const NavScheme& s) {
    for (int i = 0; i < kNavPresetCount; ++i)
        if (navPreset(static_cast<NavPreset>(i)) == s) return static_cast<NavPreset>(i);
    return NavPreset::Custom;
}

// The pre-preset behaviour: orbit on one button, pan on another, and Shift +
// the orbit button also pans (or IS the pan when both share a button).
inline NavScheme legacyNavScheme(int orbitButton, int panButton) {
    NavScheme s;
    s.orbit = {orbitButton, 0};
    if (orbitButton == panButton) {
        s.pan = {panButton, kNavShift};
    } else {
        s.pan = {panButton, 0};
        s.panAlt = {orbitButton, kNavShift};
    }
    return s;
}

// What a drag with `button` and the held chord does. A modified binding needs
// its exact chord; otherwise the button's unmodified binding applies whatever
// is held (so Ctrl+Middle still orbits by default). Ties (identical bindings,
// flagged in the UI) go Pan, Zoom, Orbit.
inline NavAction resolveNavDrag(const NavScheme& s, int button, bool shift, bool ctrl, bool alt) {
    const int held = navMods(shift, ctrl, alt);
    struct Slot { const NavBinding& b; NavAction a; };
    const Slot slots[] = {{s.pan, NavAction::Pan}, {s.panAlt, NavAction::Pan},
                          {s.zoom, NavAction::Zoom}, {s.orbit, NavAction::Orbit}};
    for (const auto& sl : slots)
        if (sl.b.button == button && sl.b.mods != 0 && sl.b.mods == held) return sl.a;
    for (const auto& sl : slots)
        if (sl.b.button == button && sl.b.mods == 0) return sl.a;
    return NavAction::None;
}

inline bool usesButton(const NavScheme& s, int button) {
    return s.orbit.button == button || s.pan.button == button ||
           s.panAlt.button == button || s.zoom.button == button;
}

// A plain Left drag is the camera's, not the tools'.
inline bool plainLeftIsCamera(const NavScheme& s) {
    const NavBinding plain{kNavLeft, 0};
    return s.orbit == plain || s.pan == plain || s.panAlt == plain || s.zoom == plain;
}

// The held (non-empty) chord makes a Left drag the camera's.
inline bool leftChordIsCamera(const NavScheme& s, int heldMods) {
    if (heldMods == 0) return false;
    const NavBinding chord{kNavLeft, heldMods};
    return s.orbit == chord || s.pan == chord || s.panAlt == chord || s.zoom == chord;
}

// Push/Pull and Extrude's click-move-click drag: only when orbit AND pan both
// live on Left, and never on touch (a tap would feed both paths).
inline bool trackpadStickyDrag(const NavScheme& s, bool touch) {
    return s.orbit.button == kNavLeft && s.pan.button == kNavLeft && !touch;
}

// Left+Ctrl is multi-select and Left+Alt box-select: a Left binding carrying
// either bit can never navigate, and neither can a mask outside 0..7. Such an
// optional slot is unbound; such a required slot resets the whole scheme to
// `fallback`. Never rewrites a chord into a less-modified one. True if changed.
inline bool sanitizeNav(NavScheme& s, const NavScheme& fallback) {
    auto bad = [](const NavBinding& b) {
        if (b.button < -1 || b.button > kNavMiddle) return true;
        if (b.mods < 0 || b.mods > 7) return true;
        return b.button == kNavLeft && (b.mods & (kNavCtrl | kNavAlt)) != 0;
    };
    if (bad(s.orbit) || bad(s.pan) || s.orbit.button < 0 || s.pan.button < 0) {
        s = fallback;
        return true;
    }
    bool changed = false;
    for (NavBinding* b : {&s.panAlt, &s.zoom})
        if (bad(*b)) { *b = NavBinding{}; changed = true; }
    return changed;
}

inline std::string navModsLabel(int mods) {
    std::string out;
    if (mods & kNavCtrl) out += "Ctrl+";
    if (mods & kNavAlt) out += "Alt+";
    if (mods & kNavShift) out += "Shift+";
    return out;
}

inline std::string navBindingLabel(const NavBinding& b) {
    if (b.button < 0) return "None";
    const char* btn = b.button == kNavLeft ? "Left" : b.button == kNavRight ? "Right" : "Middle";
    return navModsLabel(b.mods) + btn + "-drag";
}

} // namespace materializr
