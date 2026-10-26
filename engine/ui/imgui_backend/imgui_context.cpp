#include "imgui_context.h"

#include "engine/core/error/error_code.h"
#include "engine/core/log/log.h"

#include <imgui.h>

namespace duct::imgui_backend {

namespace {
constexpr log::Category kLogCategory{"ImGuiContext"};
} // namespace

ImGuiContextOwner::~ImGuiContextOwner() {
    Destroy();
}

auto ImGuiContextOwner::Create() -> Result<void> {
    if (context_ != nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData, "ImGui context already created",
                                 duct::ErrorSubsystem::Editor);
    }

    IMGUI_CHECKVERSION();
    context_ = ImGui::CreateContext();
    if (context_ == nullptr) {
        return Result<void>::Err(ErrorCode::OutOfMemory, "ImGui::CreateContext returned null",
                                 duct::ErrorSubsystem::Rendering);
    }

    ImGui::SetCurrentContext(context_);
    ImGuiIO& io = ImGui::GetIO();

    // Docking starts enabled. Multi-viewport starts disabled and may only be
    // enabled after the Required adapter has installed its complete contract.
    io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
    io.ConfigFlags &= ~ImGuiConfigFlags_ViewportsEnable;

    // We do NOT advertise ImGuiBackendFlags_RendererHasTextures: the font atlas
    // is uploaded once via the legacy GetTexDataAsRGBA32 path.  We do support a
    // vertex offset, which lets us merge draw lists with 32-bit indices.
    io.BackendFlags |= ImGuiBackendFlags_RendererHasVtxOffset;

    // The editor framework owns layout persistence; ImGui does not write imgui.ini.
    io.IniFilename = nullptr;

    DUCT_LOG_INFO(kLogCategory, "ImGui context created (docking enabled, viewports disabled)");
    return Result<void>::Ok();
}

void ImGuiContextOwner::BeginFrame(bool pointerHoverAllowed) {
    ImGui::SetCurrentContext(context_);
    auto& io = ImGui::GetIO();
    const auto previousNoMouse = io.ConfigFlags & ImGuiConfigFlags_NoMouse;
    if (!pointerHoverAllowed)
        io.ConfigFlags |= ImGuiConfigFlags_NoMouse;
    // A missing physical viewport must not fall back to ImGui's last hovered viewport.
    // NoMouse suppresses new hover while leaving an active drag and its release intact.
    ImGui::NewFrame();
    io.ConfigFlags = (io.ConfigFlags & ~ImGuiConfigFlags_NoMouse) | previousNoMouse;
}

void ImGuiContextOwner::Destroy() noexcept {
    if (context_ == nullptr) {
        return;
    }
    ImGui::DestroyContext(context_);
    context_ = nullptr;
    DUCT_LOG_INFO(kLogCategory, "ImGui context destroyed");
}

} // namespace duct::imgui_backend
