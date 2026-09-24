// Viewport navigation schemes: each preset's drags resolve like the CAD tool it
// is named after, the default and trackpad schemes are exactly the old
// behaviour, and settings files migrate and round-trip.

#include "ui/NavScheme.h"
#include "io/Settings.h"

#include <gtest/gtest.h>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#include <string>

using namespace materializr;
namespace fs = std::filesystem;

namespace {

constexpr int L = kNavLeft, R = kNavRight, M = kNavMiddle;

NavAction drag(const NavScheme& s, int button, int mods) {
    return resolveNavDrag(s, button, mods & kNavShift, mods & kNavCtrl, mods & kNavAlt);
}

std::string tmpCfg(const char* tag) {
    return (fs::temp_directory_path() / (std::string("mz_nav_") + tag + ".cfg")).string();
}

void writeFile(const std::string& p, const std::string& text) {
    std::ofstream(p) << text;
}

std::string readFile(const std::string& p) {
    std::ifstream f(p);
    std::stringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

} // namespace

TEST(NavScheme, FusionOrbitsOnShiftMiddleAndPansOnMiddle) {
    const NavScheme f = navPreset(NavPreset::Fusion);
    EXPECT_EQ(NavAction::Pan, drag(f, M, 0));
    EXPECT_EQ(NavAction::Orbit, drag(f, M, kNavShift));
    EXPECT_EQ(NavAction::Zoom, drag(f, M, kNavCtrl | kNavShift));
    EXPECT_EQ(NavAction::None, drag(f, R, 0));
}

TEST(NavScheme, OnshapeOrbitsOnRightAndPansOnMiddleOrCtrlRight) {
    const NavScheme o = navPreset(NavPreset::Onshape);
    EXPECT_EQ(NavAction::Orbit, drag(o, R, 0));
    EXPECT_EQ(NavAction::Pan, drag(o, M, 0));
    EXPECT_EQ(NavAction::Pan, drag(o, R, kNavCtrl));
}

TEST(NavScheme, BlenderPansOnShiftMiddleAndZoomsOutOnDragUp) {
    const NavScheme b = navPreset(NavPreset::Blender);
    EXPECT_EQ(NavAction::Orbit, drag(b, M, 0));
    EXPECT_EQ(NavAction::Pan, drag(b, M, kNavShift));
    EXPECT_EQ(NavAction::Zoom, drag(b, M, kNavCtrl));
    EXPECT_FALSE(b.zoomUpZoomsIn) << "Blender manual: vertical zoom, moving up zooms out";
    // Blender's Shift+Ctrl+Middle is Dolly View, which is not supported: an
    // unbound chord falls back to the button's unmodified binding.
    EXPECT_EQ(NavAction::Orbit, drag(b, M, kNavShift | kNavCtrl));
}

TEST(NavScheme, SolidWorksPansOnCtrlMiddleAndZoomsOnShiftMiddle) {
    const NavScheme w = navPreset(NavPreset::SolidWorks);
    EXPECT_EQ(NavAction::Orbit, drag(w, M, 0));
    EXPECT_EQ(NavAction::Pan, drag(w, M, kNavCtrl));
    EXPECT_EQ(NavAction::Zoom, drag(w, M, kNavShift));
    EXPECT_TRUE(w.zoomUpZoomsIn);
}

TEST(NavScheme, TheDefaultKeepsCtrlMiddleOrbitingAndShiftMiddlePanning) {
    const NavScheme d = navPreset(NavPreset::Materializr);
    EXPECT_EQ(NavAction::Orbit, drag(d, M, 0));
    EXPECT_EQ(NavAction::Orbit, drag(d, M, kNavCtrl)) << "an unbound chord uses the plain binding";
    EXPECT_EQ(NavAction::Pan, drag(d, M, kNavShift));
    EXPECT_EQ(NavAction::Pan, drag(d, R, 0));
    EXPECT_EQ(NavAction::None, drag(d, L, 0));
}

TEST(NavScheme, LegacyButtonsReproduceTheOldBehaviour) {
    EXPECT_EQ(navPreset(NavPreset::Materializr), legacyNavScheme(2, 1));
    EXPECT_EQ(navPreset(NavPreset::Trackpad), legacyNavScheme(0, 0));
    const NavScheme swapped = legacyNavScheme(1, 2); // orbit Right, pan Middle
    EXPECT_EQ(NavAction::Pan, drag(swapped, R, kNavShift)) << "Shift + orbit button pans";
    EXPECT_EQ(NavAction::Orbit, drag(swapped, R, 0));
    EXPECT_EQ(NavAction::Pan, drag(swapped, M, 0));
}

TEST(NavScheme, PresetsAreRecognisedAndAnEditIsCustom) {
    for (int i = 0; i < kNavPresetCount; ++i) {
        const auto p = static_cast<NavPreset>(i);
        EXPECT_EQ(p, matchPreset(navPreset(p))) << navPresetName(p);
    }
    NavScheme s = navPreset(NavPreset::Blender);
    s.zoomUpZoomsIn = true;
    EXPECT_EQ(NavPreset::Custom, matchPreset(s));
}

TEST(NavScheme, SanitizeNeverTurnsAReservedLeftChordIntoAPlainOne) {
    const NavScheme fallback = navPreset(NavPreset::Materializr);
    NavScheme s = navPreset(NavPreset::Onshape);
    s.zoom = {L, kNavCtrl};
    EXPECT_TRUE(sanitizeNav(s, fallback));
    EXPECT_EQ(-1, s.zoom.button) << "an optional Ctrl+Left slot is unbound, not made plain Left";
    EXPECT_EQ(NavBinding({R, 0}), s.orbit) << "the rest is kept";

    NavScheme r = navPreset(NavPreset::Onshape);
    r.orbit = {L, kNavAlt};
    EXPECT_TRUE(sanitizeNav(r, fallback));
    EXPECT_EQ(fallback, r) << "a required reserved slot resets the scheme";

    NavScheme m = navPreset(NavPreset::Onshape);
    m.pan.mods = 9;
    EXPECT_TRUE(sanitizeNav(m, fallback));
    EXPECT_EQ(fallback, m) << "a mask outside 0..7 is rejected";

    NavScheme t = navPreset(NavPreset::Trackpad);
    EXPECT_FALSE(sanitizeNav(t, fallback)) << "Shift+Left is fine";
}

TEST(NavScheme, LeftOwnershipFollowsThePlainAndChordBindings) {
    NavScheme shiftZoomOnly = navPreset(NavPreset::Materializr);
    shiftZoomOnly.zoom = {L, kNavShift};
    EXPECT_FALSE(plainLeftIsCamera(shiftZoomOnly)) << "a plain Left drag still selects";
    EXPECT_TRUE(leftChordIsCamera(shiftZoomOnly, kNavShift));
    EXPECT_TRUE(plainLeftIsCamera(navPreset(NavPreset::Trackpad)));
    EXPECT_TRUE(leftChordIsCamera(navPreset(NavPreset::Trackpad), kNavShift));
    EXPECT_FALSE(leftChordIsCamera(navPreset(NavPreset::Trackpad), 0));
    EXPECT_TRUE(usesButton(navPreset(NavPreset::Onshape), R));
    EXPECT_FALSE(usesButton(navPreset(NavPreset::Fusion), R));
}

TEST(NavScheme, StickyDragNeedsBothButtonsOnLeftAndNoTouch) {
    EXPECT_TRUE(trackpadStickyDrag(navPreset(NavPreset::Trackpad), false));
    EXPECT_FALSE(trackpadStickyDrag(navPreset(NavPreset::Trackpad), true));
    EXPECT_FALSE(trackpadStickyDrag(legacyNavScheme(0, 1), false));
}

TEST(NavScheme, BindingLabels) {
    EXPECT_EQ("Ctrl+Shift+Middle-drag", navBindingLabel({M, kNavCtrl | kNavShift}));
    EXPECT_EQ("Right-drag", navBindingLabel({R, 0}));
    EXPECT_EQ("None", navBindingLabel({}));
}

TEST(NavSettings, PrePresetFilesLoadAsTheirOldBehaviour) {
    const std::string p = tmpCfg("legacy");
    writeFile(p, "orbitButton = 0\npanButton = 0\n");
    EXPECT_EQ(navPreset(NavPreset::Trackpad), SettingsIO::load(p).nav);
    writeFile(p, "orbitButton = 2\npanButton = 1\n");
    EXPECT_EQ(navPreset(NavPreset::Materializr), SettingsIO::load(p).nav);
    std::remove(p.c_str());
}

TEST(NavSettings, SchemesRoundTripThroughCfgAndJson) {
    for (NavPreset preset : {NavPreset::Fusion, NavPreset::Blender, NavPreset::Onshape}) {
        AppSettings s;
        s.nav = navPreset(preset);
        s.invertWheelZoom = preset == NavPreset::Fusion;
        const std::string p = tmpCfg("roundtrip");
        std::remove(p.c_str());
        ASSERT_TRUE(SettingsIO::save(p, s));
        AppSettings back = SettingsIO::load(p);
        EXPECT_EQ(s.nav, back.nav) << navPresetName(preset);
        EXPECT_EQ(s.invertWheelZoom, back.invertWheelZoom);
        std::remove(p.c_str());

        const std::string j = tmpCfg("roundtrip_json");
        ASSERT_TRUE(SettingsIO::exportJson(j, s));
        bool ok = false;
        AppSettings bj = SettingsIO::importJson(j, &ok);
        ASSERT_TRUE(ok);
        EXPECT_EQ(s.nav, bj.nav) << navPresetName(preset) << " (json)";
        EXPECT_EQ(s.invertWheelZoom, bj.invertWheelZoom);
        std::remove(j.c_str());
    }
}

TEST(NavSettings, AnOutOfRangeAltButtonIsClamped) {
    const std::string p = tmpCfg("clamp");
    AppSettings s;
    s.nav = navPreset(NavPreset::Onshape);
    ASSERT_TRUE(SettingsIO::save(p, s));
    std::string text = readFile(p);
    const std::string key = "panAltButton = 1";
    ASSERT_NE(std::string::npos, text.find(key));
    text.replace(text.find(key), key.size(), "panAltButton = 7");
    writeFile(p, text);
    EXPECT_EQ(kNavMiddle, SettingsIO::load(p).nav.panAlt.button);
    std::remove(p.c_str());
}

TEST(NavSettings, AnOlderBuildRebindingTheButtonsWinsOverStaleChordKeys) {
    const std::string p = tmpCfg("downgrade");
    AppSettings s;
    s.nav = navPreset(NavPreset::Fusion);
    ASSERT_TRUE(SettingsIO::save(p, s));
    // An older build knows only orbitButton/panButton: it rewrites those and
    // preserves the rest, leaving Fusion's chord keys behind.
    std::string text = readFile(p);
    for (const char* k : {"orbitButton = 2", "panButton = 2"}) {
        const auto at = text.find(k);
        ASSERT_NE(std::string::npos, at) << k;
        text.replace(at, std::string(k).size(), std::string(k).substr(0, std::string(k).size() - 1) + "0");
    }
    writeFile(p, text);
    EXPECT_EQ(navPreset(NavPreset::Trackpad), SettingsIO::load(p).nav);
    std::remove(p.c_str());
}
