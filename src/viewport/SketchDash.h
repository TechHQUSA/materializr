#pragma once
// Dash pattern for construction geometry: pure 2D, no GL, so it unit-tests.
#include <glm/glm.hpp>

#include <algorithm>
#include <vector>

namespace materializr {

// Dash length for one element. `globalDash` comes from the sketch's size; the
// per-element cap keeps a short element dashed (>= ~2 dashes) when one
// distant outlier inflates the sketch bounds.
inline float dashFor(float globalDash, float elementLen) {
    return std::max(1e-4f, std::min(globalDash, elementLen / 5.0f));
}

// Appends the "on" runs of a dash/gap pattern (both `dash` long) along the
// polyline to `outSegs` as segment endpoint pairs. The phase carries across
// the polyline's corners and restarts on every call.
inline void appendDashed(const std::vector<glm::vec2>& poly, float dash,
                         std::vector<glm::vec2>& outSegs) {
    if (poly.size() < 2 || dash <= 0.0f) return;
    bool on = true;
    float left = dash; // length remaining in the current dash or gap
    for (size_t i = 0; i + 1 < poly.size(); ++i) {
        glm::vec2 a = poly[i];
        const glm::vec2 b = poly[i + 1];
        float segLen = glm::length(b - a);
        if (segLen <= 0.0f) continue;
        const glm::vec2 dir = (b - a) / segLen;
        while (segLen > 0.0f) {
            const float step = std::min(left, segLen);
            const glm::vec2 c = a + dir * step;
            if (on) { outSegs.push_back(a); outSegs.push_back(c); }
            a = c;
            segLen -= step;
            left -= step;
            if (left <= 0.0f) { on = !on; left = dash; }
        }
    }
}

} // namespace materializr
