#include "engine/ui/dgui/dgui_context.h"

#include "engine/core/error/error_code.h"
#include "engine/ui/ui_runtime/ui_icon_registry.h"
#include "engine/ui/ui_runtime/ui_texture_policy.h"

#include <string>

namespace duct::dgui {

auto BeginDguiFrame(const ui_runtime::UiDrawContext& ui) -> Result<DguiContext> {
    if (ui.theme == nullptr) {
        return Result<DguiContext>::Err(ErrorCode::InvalidData,
                                        "BeginDguiFrame: UiDrawContext missing theme store");
    }
    if (ui.theme->Current() == nullptr) {
        return Result<DguiContext>::Err(ErrorCode::InvalidData,
                                        "BeginDguiFrame: theme runtime store is empty");
    }
    if (ui.icons == nullptr) {
        return Result<DguiContext>::Err(ErrorCode::InvalidData,
                                        "BeginDguiFrame: UiDrawContext missing icon registry");
    }
    if (!ui.icons->IsInitialized()) {
        return Result<DguiContext>::Err(ErrorCode::InvalidData,
                                        "BeginDguiFrame: icon registry is not initialized");
    }
    auto iconAtlas = ui.icons->AtlasInfo();
    if (iconAtlas.IsErr()) {
        return Result<DguiContext>::Err(iconAtlas.GetError(),
                                        "BeginDguiFrame: icon atlas unavailable: " +
                                            std::string(iconAtlas.GetMessage()));
    }
    if (ui.texturePolicy == nullptr) {
        return Result<DguiContext>::Err(ErrorCode::InvalidData,
                                        "BeginDguiFrame: UiDrawContext missing texture policy");
    }

    auto iconPolicy = ui.texturePolicy->Role(ui_runtime::UiTextureRole::IconAtlas);
    if (iconPolicy.IsErr()) {
        return Result<DguiContext>::Err(iconPolicy.GetError(),
                                        "BeginDguiFrame: icon atlas policy unavailable: " +
                                            std::string(iconPolicy.GetMessage()));
    }
    const auto policy = iconPolicy.Unwrap();
    if (policy.required && policy.availableSlots < policy.reservedSlots) {
        return Result<DguiContext>::Err(ErrorCode::InvalidData,
                                        "BeginDguiFrame: required icon atlas is unavailable");
    }

    auto style = ResolveDguiStyle(*ui.theme);
    if (style.IsErr()) {
        return Result<DguiContext>::Err(style.GetError(),
                                        "BeginDguiFrame: failed to resolve DGUI style: " +
                                            std::string(style.GetMessage()));
    }

    return Result<DguiContext>::Ok(DguiContext{
        .ui = &ui,
        .style = style.Unwrap(),
    });
}

} // namespace duct::dgui
