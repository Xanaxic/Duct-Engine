#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/imgui_backend/imgui_backend.h"

#include <optional>

namespace duct::imgui_backend {

class ImGuiViewportBackend;

namespace detail {

// Internal lab/test seam. Product callers cannot arm synthetic backend failures through the
// public ImGuiBackend contract.
struct ImGuiBackendFaultInjectionAccess final {
    [[nodiscard]] static auto ArmOneShot(ImGuiBackend& backend,
                                         SupplementalFaultStage stage) -> Result<void>;
    [[nodiscard]] static auto ArmOneShot(ImGuiViewportBackend& backend,
                                         SupplementalFaultStage stage) -> Result<void>;

    [[nodiscard]] static auto PendingOneShot(const ImGuiBackend& backend)
        -> Result<std::optional<SupplementalFaultStage>>;
    [[nodiscard]] static auto PendingOneShot(const ImGuiViewportBackend& backend)
        -> Result<std::optional<SupplementalFaultStage>>;
};

} // namespace detail
} // namespace duct::imgui_backend
