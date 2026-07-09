#include "imgui_icon_atlas.h"

namespace duct::imgui_backend {

ImGuiIconAtlas::~ImGuiIconAtlas() {
    Shutdown();
}

auto ImGuiIconAtlas::Load(rhi::RHIDevice& device, const std::filesystem::path& path)
    -> Result<void> {
    return asset_.LoadPngRgba8(device, path, "DuctEditorIconAtlas", rhi::Format::R8G8B8A8_SRGB);
}

void ImGuiIconAtlas::Shutdown() noexcept {
    asset_.Shutdown();
}

} // namespace duct::imgui_backend
