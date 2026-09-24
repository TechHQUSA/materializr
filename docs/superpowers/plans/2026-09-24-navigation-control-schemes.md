# Plan: navigation control schemes (Fusion 360, Onshape, Blender, SolidWorks, ...)
_Round 3: revised after Codex rounds 1-3 (see the .PLAN-REVIEW-LOG.md)_

## Goal
Let users pick a viewport navigation preset that matches the CAD tool their
hands already know. Today the only choices are which mouse button orbits and
which one pans, plus a trackpad checkbox. Shift plus the orbit button always
pans. There are no modifier bindings, so Fusion (Shift+Middle orbits, Middle
pans), Blender (Shift+Middle pans) and SolidWorks (Ctrl+Middle pans) cannot be
expressed.

## Approach
1. **Pure model**: `src/ui/NavScheme.h`, header-only, with no ImGui or GL, so
   it unit-tests.
   - The modifier is a **bitmask**: `kNavShift = 1`, `kNavCtrl = 2`,
     `kNavAlt = 4`. It is a bitmask so Fusion's Ctrl+Shift chord can be
     expressed.
   - `struct NavBinding { int button = -1; int mods = 0; }`. `button` is an
     ImGuiMouseButton value (0 = Left, 1 = Right, 2 = Middle), and -1 means
     unbound.
   - `struct NavScheme { NavBinding orbit, pan, panAlt, zoom; bool zoomUpZoomsIn = true; }`.
     Here `zoom` is drag-to-zoom and the wheel always zooms. The direction
     is per scheme because Blender's drag-up zooms OUT (verified in the
     Blender manual, Zoom Axis "Vertical: Moving up zooms out"). `operator==`
     is defined.
   - `sanitize(NavScheme&, const NavScheme& fallback)` handles reserved
     chords. Left+Ctrl is multi-select and Left+Alt is box-select, so any
     Left binding carrying the Ctrl or Alt bit can never be navigation. A
     binding is never rewritten into a less-modified chord:
     - Such a binding in an optional slot (panAlt, zoom) is **unbound**.
     - Such a binding in a required slot (orbit, pan) **replaces the whole
       scheme** with `fallback`, the platform default.
     - Masks outside 0..7 are treated the same way.

     It is applied on load. The UI cannot produce these chords.
   - `enum class NavPreset { Materializr, Fusion, Onshape, Blender, SolidWorks, Trackpad, Custom }`,
     together with `navPreset(NavPreset)`, `navPresetName(NavPreset)`, and
     `matchPreset(const NavScheme&)`, which returns `Custom` when no preset
     matches.
   - `enum class NavAction { None, Orbit, Pan, Zoom }` and
     `NavAction resolveNavDrag(const NavScheme&, int button, bool shift, bool ctrl, bool alt)`.
     **Exact-match rule:**
     - A binding with `mods != 0` matches only when the held modifier set
       equals its mask EXACTLY.
     - Otherwise a `mods == 0` binding on that button matches, whatever is
       held. So today's Ctrl+Middle still orbits under the default scheme.
       Unbound chords fall back to the unmodified binding in the same way.
       That includes Blender's Shift+Ctrl+Middle, which is Dolly View in
       Blender and is not supported here; this is documented as a known
       difference, not claimed as Blender behaviour.
     - Two slots can only tie on an identical (button, mods) pair, which the
       UI flags. For that case the order is Pan, Zoom, Orbit.
   - `bool usesButton(const NavScheme&, int button)` covers every bound slot.
   - `bool plainLeftIsCamera(const NavScheme&)` is true when some slot is
     exactly `{Left, 0}`. It drives box-select eligibility, help text and
     tool arbitration.
   - `bool leftChordIsCamera(const NavScheme&, int heldMods)` is true when
     some Left slot has `mods == heldMods != 0`. It drives the press-frame
     lockout that `shiftPanGesture` provides today.
   - `NavScheme legacyNavScheme(int orbitButton, int panButton)` reproduces
     today's behaviour exactly:
     - orbit becomes `{ob, None}`.
     - If `ob == pb`, pan is `{pb, Shift}` and panAlt is unbound.
     - Otherwise pan is `{pb, None}` and panAlt is `{ob, Shift}`, which keeps
       Shift + orbit-button panning.
   - `std::string navBindingLabel(NavBinding)` gives, e.g., "Shift+Middle-drag".
2. **Presets.** Only well-known defaults are included.

   | Preset | Orbit | Pan | Pan (alt) | Drag zoom |
   |---|---|---|---|---|
   | Materializr (desktop default) | Middle | Right | Shift+Middle | none |
   | Fusion 360 | Shift+Middle | Middle | none | Ctrl+Shift+Middle |
   | Onshape | Right | Middle | Ctrl+Right | none |
   | Blender | Middle | Shift+Middle | none | Ctrl+Middle |
   | SolidWorks | Middle | Ctrl+Middle | none | Shift+Middle |
   | Trackpad (mobile default) | Left | Shift+Left | none | none |

   Drag-zoom direction: Blender zooms in on drag-down (verified in its
   manual). SolidWorks and Fusion zoom in on drag-up; that comes from the
   docs Codex cited, which I could not fetch here (they are JS pages).
   Because of that, a per-scheme "Invert drag zoom" checkbox is exposed.

   The Materializr and Trackpad rows equal `legacyNavScheme(2,1)` and
   `legacyNavScheme(0,0)`, so existing users see no change.
3. **Settings** (`src/io/Settings.h/.cpp`):
   - New keys, written in both the .cfg and JSON writers: `orbitMod`,
     `panMod`, `panAltButton`, `panAltMod`, `zoomDragButton`, `zoomDragMod`,
     `zoomDragUpZoomsIn`, `invertWheelZoom`, and the shadow keys below.
   - Validation:
     - Optional buttons are clamped to -1..2.
     - `orbitButton` and `panButton` stay at 0..2 because they must be bound.
     - Modifier masks are read raw. `sanitize` rejects any value outside
       0..7 (as an invalid binding, see above) rather than numerically
       clamping it.
   - **Migration.** The writer also stores shadow copies,
     `navShadowOrbit = orbitButton` and `navShadowPan = panButton`. The
     scheme fields are re-derived from
     `legacyNavScheme(orbitButton, panButton)` in two cases:
     - the kv map has no `orbitMod` key (a pre-change file), or
     - the shadows differ from `orbitButton`/`panButton` (an older build,
       which preserves unknown keys, rebound the buttons in between).

     Old files therefore behave exactly as before, and a
     downgrade-edit-upgrade cycle cannot resurrect a stale scheme. After
     loading, `sanitize` is applied.
   - The AppSettings defaults match the table: desktop uses Materializr and
     mobile uses Trackpad.
4. **Application state.** `m_orbitButton`/`m_panButton` and the staged
   `m_settings*` copies are replaced by `NavScheme m_nav, m_settingsNav`, plus
   `bool m_invertWheelZoom`. The **physical** modifiers are captured into
   `navShift`, `navCtrl` and `navAlt` BEFORE `CtrlForce` fakes Ctrl for the
   touch Multi-Select toggle, so that toggle never changes navigation.
   Every reader is updated:
   - `leftIsCamera` (viewport tool arbitration and the help panel) becomes
     `plainLeftIsCamera(m_nav)`.
   - `trackpadInput` becomes `trackpadStickyDrag(m_nav, touchMode())`.
     `trackpadStickyDrag` is a pure helper that returns
     `orbit.button == Left && pan.button == Left && !touch`, today's exact
     contract.
   - Box-select eligibility becomes `!plainLeftIsCamera(m_nav) || navAlt`.
   - `shiftPanGesture` becomes `leftChordIsCamera(m_nav, heldMods)`. It keeps
     its press-frame tool lockout.
   - Every navigation decision (these helpers, `resolveNavDrag`, and
     `camDragging`) uses the captured physical `navShift`/`navCtrl`/`navAlt`,
     **never** `io.Key*` after `CtrlForce`.
   - The Apply, import and OpenSettings staging sites copy `m_nav`.
5. **Viewport drag** (`Application_Viewport.cpp`). The two `IsMouseDragging`
   blocks are replaced by one loop over the buttons bound in the scheme (each
   button once).
   - `resolveNavDrag` is called with the captured `navShift`, `navCtrl` and
     `navAlt`.
   - `Orbit` runs the existing pivot-anchor + `cam.orbit` code (moved into a
     lambda).
   - `Pan` runs `anchoredPan`.
   - `Zoom` runs `cam.zoom((zoomUpZoomsIn ? -1 : 1) * delta.y / 20.0f)`,
     where 20 px equals one wheel notch.
   - Anchors reset per gesture:
     - The orbit anchor resets on any frame where no drag resolves to
       Orbit.
     - The pan anchor resets on any frame where no drag resolves to Pan.

     So a pan that ends while another camera button stays held re-anchors
     the next pan.
   - `camDragging` becomes "some bound button is dragging and resolves to an
     action".
   - The wheel uses `cam.zoomToward(focus, io.MouseWheel * (m_invertWheelZoom ? -1 : 1))`.
6. **Settings UI** (Navigation tab):
   - A "Control scheme" combo lists the 6 presets plus "Custom", selected
     through `matchPreset(m_settingsNav)`. Choosing a preset stages its
     scheme.
   - The trackpad checkbox is replaced by the Trackpad preset.
   - Four rows (Orbit, Pan, Pan (alt), Drag zoom) each have a button combo
     (None is offered only for alt and zoom) and a modifier combo. Editing a
     row makes the scheme read "Custom".
   - The modifier combo lists all 8 masks: None, Shift, Ctrl, Ctrl+Shift,
     Alt, Alt+Shift, Ctrl+Alt, Ctrl+Alt+Shift. Fusion's Ctrl+Shift can be
     shown and recreated.
   - An "Invert drag zoom" checkbox sits beside the zoom row and is bound to
     `zoomUpZoomsIn`.
   - A warning appears when two slots share an identical binding. The
     existing "Left is also used to select" note stays.
   - An "Invert scroll-wheel zoom" checkbox is added.
   - "Take effect on Apply" is kept.
   - When the row's button is Left, the modifier combo offers only None and
     Shift. Switching a row's button to Left clears a Ctrl or Alt bit, the
     one explicit user action that may do so.
7. **Help panel** rows use `navBindingLabel` for Orbit and Pan, show the
   alt/zoom rows only when bound, and give Zoom as "Scroll wheel" or
   "Scroll wheel (inverted)". The touch branch says "1-finger drag" for
   orbit only when `orbit == {Left, 0}`. Otherwise it says orbit is not on
   one finger and points to the Trackpad scheme.
8. **i18n**: new `tr()` strings go into `tools/i18n_catalogue.py` and are
   regenerated. Preset names (product names) are not translated.
9. **Tests**, in the new `tests/test_nav_scheme.cpp`, registered in
   `tests/CMakeLists.txt` (`add_executable`, `target_link_libraries`,
   `add_test`), plus cases in `test_settings_sessions`:
   - Every preset resolves per the table:
     - Orbit, Pan and Zoom on their own bindings.
     - An unbound combination gives None.
     - Fusion: Middle pans and Shift+Middle orbits.
     - Blender: Ctrl+Middle zooms, drag-up zooms out, and Shift+Ctrl+Middle
       falls back to orbit.
     - Fusion: Ctrl+Shift+Middle zooms.
     - `sanitize`:
       - an optional Ctrl+Left zoom is unbound, not turned into plain Left
       - a required Alt+Left orbit resets the scheme to the fallback
       - mask 9 is rejected
       - Shift+Left is kept
     - `plainLeftIsCamera` is false for a scheme with only a Shift+Left zoom,
       and true for Trackpad. `leftChordIsCamera(Trackpad, Shift)` is true.
     - `trackpadStickyDrag` is true for Trackpad on desktop, false for
       Trackpad in touch mode, and false for `legacyNavScheme(0, 1)`
       (orbit on Left, pan on Right).
   - Specificity: under Materializr, Ctrl+Middle still orbits and
     Shift+Middle pans.
   - `legacyNavScheme(2,1) == navPreset(Materializr)`,
     `legacyNavScheme(0,0) == navPreset(Trackpad)`, and
     `legacyNavScheme(1,2)` makes Shift+Right pan.
   - `matchPreset` round-trips every preset, and a modified scheme is
     `Custom`.
   - `usesButton` and `navBindingLabel` work as specified.
   - Settings:
     - A legacy file containing only `orbitButton=0/panButton=0` loads as
       Trackpad, and `2/1` loads as Materializr.
     - A saved Fusion scheme plus `invertWheelZoom`, and a Blender scheme
       (`zoomUpZoomsIn = false`), each round-trip through
       `SettingsIO::save/load` and through `exportJson/importJson`.
     - An out-of-range `panAltButton=7` clamps.
     - **Downgrade:** save a Fusion scheme, then rewrite
       `orbitButton`/`panButton` to 0/0 in the file, leaving the stale
       modifier keys (what an older build does). The next load must be
       Trackpad.
10. **Mutation checks.** Each mutant must turn a named test red:
    - drop the specificity (the first match wins)
    - swap Fusion's orbit and pan
    - the legacy rule loses panAlt
    - migration always applies, or never applies
    - drop one key from a writer
    - clamp range off by one
11. **Commands.**
    - `cmake --build build -j8` must exit 0.
    - `build/tests/test_nav_scheme` and `build/tests/test_settings_sessions`
      must pass.
    - The full `ctest` run (unsandboxed) must pass with one more executable.
    - Gates must pass: `no_em_dashes`, `no_double_build`, the units audit,
      and the i18n regeneration with `git diff` clean apart from the new rows.
    - Mutation procedure: back up the file, edit it, `rm` the object, rebuild
      the target, run the named filter and confirm it fails, then restore and
      compare with the backup.
12. **Not headless**, verified by reading: the viewport drag loop, the
    settings UI, and the help panel. There are no GUI smoke launches from
    this session; the project rule is to minimise sandbox bypasses. Instead,
    the final report gives the user a manual matrix to try:
    - each preset's orbit, pan and zoom
    - Ctrl-click multi-select
    - Alt box-select in Trackpad
    - drawing with an active sketch tool
    - a gizmo drag
    - right-click menus in Onshape
    - touch Multi-Select
    - Settings Cancel, then Apply

## Key decisions & tradeoffs
- **Presets are data over one binding model**, not special-cased code paths.
  "Custom" is not stored; it is whatever matches no preset. This means one
  source of truth.
- **Four slots** (orbit, pan, pan-alt, drag-zoom) cover every listed preset.
  More slots (Onshape's other variants, SolidWorks' Alt+Middle roll) are left
  out; YAGNI.
- **Wheel direction is not part of a preset.** Each product's default is
  uncertain and is itself a user option, so a separate invert checkbox is
  given instead of guessing.
- **Existing users see no change**: the migration reproduces the Shift rule
  exactly.
- **Keyboard view shortcuts** (Blender's numpad views and so on) are out of
  scope.

## Risks / open questions
- Onshape uses Right as orbit, and Right-click opens context menus. The
  existing menus already skip when the right-drag delta exceeds 1 px (the
  default preset pans on Right today), so this is no new conflict.
- Touch: one-finger orbit relies on Left. Picking a non-Left preset on a
  touch device removes one-finger orbit, as rebinding does today. The help
  text says so.
- Other code may read `m_orbitButton`/`m_panButton`; the implementation
  greps them all. Known sites are the viewport (3 places), dialogs (4),
  `Application.cpp` (3) and `IopViewport` `trackpadInput`.

## Out of scope
- Keyboard view shortcuts, per-preset wheel direction, 3D-mouse support, and
  touch gesture schemes.
