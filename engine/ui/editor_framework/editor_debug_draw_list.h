#pragma once

// EditorDebugDrawList (PR 8, E6.7) — CPU-side immediate-mode debug line list.
//
// Accumulates coloured line segments per frame for the editor grid overlay,
// physics visualizations, gizmos, etc.  The GPU-side draw pass reads
// GetVertices() and uploads to a dynamic vertex buffer.
//
// Grid colours come from theme roles (GridMinor / GridMajor / GizmoX / GizmoZ)
// — callers resolve them before calling AddGridXZ.  No colour constants are
// scattered in this file.
//
// Thread safety: single-thread-owned; not internally synchronized.

#include "engine/core/math/vec3.h"
#include "engine/core/math/vec4.h"

#include <cstdint>
#include <vector>

namespace duct::editor {

/// A single line-list vertex (position + RGBA colour).
/// Position uses three floats + one float padding to avoid padding
/// before the alignas(16) float4 colour field.
struct EditorDebugLineVertex {
    float px = 0.0F;   // position x
    float py = 0.0F;   // position y
    float pz = 0.0F;   // position z
    float _pad = 0.0F; // explicit padding to align colour
    duct::math::float4 color{};
};

/// CPU-side debug draw list for the editor overlay pass.
class EditorDebugDrawList {
  public:
    EditorDebugDrawList() = default;
    ~EditorDebugDrawList() = default;

    EditorDebugDrawList(const EditorDebugDrawList&) = default;
    auto operator=(const EditorDebugDrawList&) -> EditorDebugDrawList& = default;
    EditorDebugDrawList(EditorDebugDrawList&&) = default;
    auto operator=(EditorDebugDrawList&&) -> EditorDebugDrawList& = default;

    /// Add a single line segment (two vertices).
    void AddLine(duct::math::float3 a, duct::math::float3 b, duct::math::float4 color);

    /// Add an XZ-plane grid centred at the world origin.
    ///
    /// @param spacingMinor  World-space spacing between minor grid lines.
    /// @param halfLineCount Number of minor lines on each side of centre along
    ///                      each axis (total line count = 2 * (2*halfLineCount+1)
    ///                      for both axes combined, plus axis-highlight colouring).
    /// @param colorMinor    RGBA colour for minor lines (GridMinor theme role).
    /// @param colorMajor    RGBA colour for major lines every 10th (GridMajor).
    /// @param colorAxisX    RGBA colour for the world X axis line (GizmoX).
    /// @param colorAxisZ    RGBA colour for the world Z axis line (GizmoZ).
    void AddGridXZ(float spacingMinor, std::int32_t halfLineCount, duct::math::float4 colorMinor,
                   duct::math::float4 colorMajor, duct::math::float4 colorAxisX,
                   duct::math::float4 colorAxisZ);

    /// Remove all vertices, preparing for the next frame.
    void Clear() noexcept;

    /// Read-only access for the GPU upload pass.
    [[nodiscard]] const std::vector<EditorDebugLineVertex>& GetVertices() const noexcept {
        return vertices_;
    }

    /// Number of line vertices (always a multiple of 2).
    [[nodiscard]] std::size_t VertexCount() const noexcept { return vertices_.size(); }

    /// Number of line segments (VertexCount / 2).
    [[nodiscard]] std::size_t LineCount() const noexcept { return vertices_.size() / 2; }

  private:
    std::vector<EditorDebugLineVertex> vertices_;
};

} // namespace duct::editor
