#include "engine/ui/editor_surfaces/editor_work_tray_region_surface.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"

#include <cmath>
#include <cstddef>
#include <utility>

namespace duct::editor {

namespace {

[[nodiscard]] auto IsValidAssetBrowserUiState(const EditorAssetBrowserUiState& state) noexcept
    -> bool {
    return std::isfinite(state.preferredSourcesWidth) && state.preferredSourcesWidth >= 0.0F &&
           std::isfinite(state.sourceScroll) && state.sourceScroll >= 0.0F &&
           std::isfinite(state.contentScroll) && state.contentScroll >= 0.0F &&
           static_cast<std::size_t>(state.openMenu) <=
               static_cast<std::size_t>(EditorAssetBrowserMenu::Filter);
}

template <typename ChildIntent>
void AppendIntents(EditorWorkTrayRegionResult& result, std::vector<ChildIntent>& intents) {
    for (ChildIntent& intent : intents) {
        result.intents.emplace_back(std::move(intent));
    }
}

[[nodiscard]] auto EffectiveTab(EditorWorkTrayTab current,
                                const EditorWorkTrayResult& result) noexcept -> EditorWorkTrayTab {
    EditorWorkTrayTab effective = current;
    for (const EditorWorkTrayIntent& intent : result.intents) {
        if (const auto* selected = std::get_if<EditorSetWorkTrayTabIntent>(&intent)) {
            effective = selected->tab;
        }
    }
    return effective;
}

} // namespace

auto ValidateEditorWorkTrayRegion(const EditorWorkTrayRegionDesc& desc) -> Result<void> {
    DUCT_TRY(ValidateEditorWorkTrayModel(desc.model.tray));
    DUCT_TRY(ValidateEditorAssetBrowserModel(desc.model.assetBrowser));
    DUCT_TRY(ValidateEditorConsoleModel(desc.model.console));
    DUCT_TRY(ValidateEditorOutputLogModel(desc.model.outputLog));
    if (desc.layout.open != desc.model.tray.open ||
        !IsValidAssetBrowserUiState(desc.model.assetBrowserUiState) ||
        !std::isfinite(desc.uiScale) || desc.uiScale <= 0.0F) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Work Tray Region requires coherent state and scale",
                                 ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

auto DrawEditorWorkTrayRegion(dgui::DguiCanvas& canvas, const dgui::DguiContext& dguiContext,
                              const EditorWorkTrayRegionDesc& desc)
    -> Result<EditorWorkTrayRegionResult> {
    DUCT_TRY(ValidateEditorWorkTrayRegion(desc));
    EditorWorkTrayRegionResult result;

    DUCT_TRY_ASSIGN(auto tray, DrawEditorWorkTray(canvas, dguiContext,
                                                  {.layout = desc.layout,
                                                   .model = desc.model.tray,
                                                   .fonts = desc.fonts,
                                                   .style = desc.style.tray,
                                                   .input = desc.input,
                                                   .uiScale = desc.uiScale,
                                                   .interactionEnabled = desc.interactionEnabled}));
    const EditorWorkTrayTab effectiveTab = EffectiveTab(desc.model.tray.activeTab, tray);
    AppendIntents(result, tray.intents);

    if (!desc.layout.open) {
        return Result<EditorWorkTrayRegionResult>::Ok(std::move(result));
    }

    switch (effectiveTab) {
    case EditorWorkTrayTab::AssetBrowser: {
        DUCT_TRY_ASSIGN(auto content,
                        DrawEditorAssetBrowser(canvas, dguiContext,
                                               {.rect = desc.layout.content,
                                                .model = desc.model.assetBrowser,
                                                .uiState = desc.model.assetBrowserUiState,
                                                .fonts = {.body = desc.fonts.body,
                                                          .annotation = desc.fonts.annotation},
                                                .style = desc.style.assetBrowser,
                                                .input = desc.input,
                                                .uiScale = desc.uiScale,
                                                .interactionEnabled = desc.interactionEnabled}));
        AppendIntents(result, content.intents);
        break;
    }
    case EditorWorkTrayTab::Console: {
        DUCT_TRY_ASSIGN(auto content,
                        DrawEditorConsole(canvas, dguiContext,
                                          {.rect = desc.layout.content,
                                           .model = desc.model.console,
                                           .fonts = desc.fonts,
                                           .style = desc.style.tray,
                                           .input = desc.input,
                                           .uiScale = desc.uiScale,
                                           .interactionEnabled = desc.interactionEnabled}));
        AppendIntents(result, content.intents);
        break;
    }
    case EditorWorkTrayTab::OutputLog: {
        DUCT_TRY_ASSIGN(auto content,
                        DrawEditorOutputLog(canvas, dguiContext,
                                            {.rect = desc.layout.content,
                                             .model = desc.model.outputLog,
                                             .fonts = desc.fonts,
                                             .style = desc.style.tray,
                                             .input = desc.input,
                                             .uiScale = desc.uiScale,
                                             .interactionEnabled = desc.interactionEnabled}));
        AppendIntents(result, content.intents);
        break;
    }
    }
    return Result<EditorWorkTrayRegionResult>::Ok(std::move(result));
}

} // namespace duct::editor
