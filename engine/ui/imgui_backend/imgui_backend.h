#pragma once

// duct_imgui_backend — placeholder (E0)
//
// This library integrates Dear ImGui with the engine's platform and RHI
// abstractions.  It consumes platform events and window information through
// the platform abstraction layer, and renders through the RHI abstraction.
// It never includes SDL3 or Vulkan headers directly.
//
// The integration is NOT implemented in batch E0.  No ImGui API
// calls are made here.
//
// Layer: ~L7 (depends on duct_platform, duct_rhi)
// Namespace: duct::imgui_backend

namespace duct::imgui_backend {

// Placeholder — no public API in E0.

} // namespace duct::imgui_backend
