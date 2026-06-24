#include "editor_debug_draw_list.h"

namespace duct::editor {

void EditorDebugDrawList::AddLine(duct::math::float3 a, duct::math::float3 b,
                                  duct::math::float4 color) {
    EditorDebugLineVertex va;
    va.px = a.x;
    va.py = a.y;
    va.pz = a.z;
    va.color = color;
    EditorDebugLineVertex vb;
    vb.px = b.x;
    vb.py = b.y;
    vb.pz = b.z;
    vb.color = color;
    vertices_.push_back(va);
    vertices_.push_back(vb);
}

void EditorDebugDrawList::AddGridXZ(float spacingMinor, std::int32_t halfLineCount,
                                    duct::math::float4 colorMinor, duct::math::float4 colorMajor,
                                    duct::math::float4 colorAxisX, duct::math::float4 colorAxisZ) {
    if (spacingMinor <= 0.0F || halfLineCount <= 0) {
        return;
    }

    const float extent = spacingMinor * static_cast<float>(halfLineCount);

    // For each i from -halfLineCount to +halfLineCount inclusive:
    //   - A line parallel to the Z axis at x = i*spacing (constant X)
    //   - A line parallel to the X axis at z = i*spacing (constant Z)
    for (std::int32_t i = -halfLineCount; i <= halfLineCount; ++i) {
        const float offset = static_cast<float>(i) * spacingMinor;

        // Line parallel to Z at x = offset.
        {
            const bool isAxisZ = (i == 0);
            const bool isMajor = (i != 0) && ((i % 10) == 0);
            const duct::math::float4 col =
                isAxisZ ? colorAxisZ : (isMajor ? colorMajor : colorMinor);
            AddLine({offset, 0.0F, -extent}, {offset, 0.0F, extent}, col);
        }

        // Line parallel to X at z = offset.
        {
            const bool isAxisX = (i == 0);
            const bool isMajor = (i != 0) && ((i % 10) == 0);
            const duct::math::float4 col =
                isAxisX ? colorAxisX : (isMajor ? colorMajor : colorMinor);
            AddLine({-extent, 0.0F, offset}, {extent, 0.0F, offset}, col);
        }
    }
}

void EditorDebugDrawList::Clear() noexcept {
    vertices_.clear();
}

} // namespace duct::editor
