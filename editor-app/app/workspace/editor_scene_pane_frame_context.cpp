#include "editor_scene_pane_frame_context.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"

#include <iterator>
#include <string>
#include <utility>

namespace duct::editor {

namespace {

[[nodiscard]] auto ContentRect(const workspace::LogicalRect& rect) -> dgui::Rect {
    return {
        .min = {.x = rect.x, .y = rect.y},
        .max = {.x = rect.x + rect.width, .y = rect.y + rect.height},
    };
}

template <typename Intent>
void AppendIntents(std::vector<Intent>& destination, std::vector<Intent> source) {
    destination.insert(destination.end(), std::make_move_iterator(source.begin()),
                       std::make_move_iterator(source.end()));
}

[[nodiscard]] auto Unavailable(std::string_view reason) -> SurfaceAvailability {
    return {.state = SurfaceAvailabilityState::Unavailable, .reason = reason};
}

[[nodiscard]] auto RequireReady(SurfaceAvailability availability, std::string_view paneName)
    -> Result<void> {
    DUCT_TRY(ValidateSurfaceAvailability(availability));
    if (availability.state != SurfaceAvailabilityState::Ready) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 std::string(paneName) + " Pane is unavailable in the active frame",
                                 ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

} // namespace

auto ScenePaneIntentCollector::Empty() const noexcept -> bool {
    return hierarchy.empty() && inspector.empty() && assetBrowser.empty() && console.empty() &&
           outputLog.empty();
}

void ScenePaneIntentCollector::Clear() noexcept {
    hierarchy.clear();
    inspector.clear();
    inspectorOwner = {};
    assetBrowser.clear();
    visibleAssetIds.clear();
    console.clear();
    outputLog.clear();
}

auto ScenePaneFrameContext::BeginFrame(const ScenePaneFrame& frame) -> Result<void> {
    if (activeFrame_ != nullptr || frame.frameSerial == 0) {
        return Result<void>::Err(
            ErrorCode::InvalidState,
            "Scene Pane frame context requires one non-zero active product frame",
            ErrorSubsystem::Editor);
    }
    if (!frame.intents.Empty()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Scene Pane product frame requires an empty intent collector",
                                 ErrorSubsystem::Editor);
    }
    activeFrame_ = &frame;
    return Result<void>::Ok();
}

auto ScenePaneFrameContext::FinishFrame(std::uint64_t frameSerial) -> Result<void> {
    DUCT_TRY_ASSIGN(auto frame, RequireFrame(frameSerial));
    (void)frame;
    activeFrame_ = nullptr;
    return Result<void>::Ok();
}

auto ScenePaneFrameContext::AbortFrame(std::uint64_t frameSerial) -> Result<void> {
    DUCT_TRY_ASSIGN(auto frame, RequireFrame(frameSerial));
    frame.get().intents.Clear();
    activeFrame_ = nullptr;
    return Result<void>::Ok();
}

auto ScenePaneFrameContext::RequireFrame(std::uint64_t frameSerial) const
    -> Result<std::reference_wrapper<const ScenePaneFrame>> {
    if (activeFrame_ == nullptr || activeFrame_->frameSerial != frameSerial) {
        return Result<std::reference_wrapper<const ScenePaneFrame>>::Err(
            ErrorCode::InvalidState,
            "Scene Pane frame context does not own the requested product frame",
            ErrorSubsystem::Editor);
    }
    return Result<std::reference_wrapper<const ScenePaneFrame>>::Ok(std::cref(*activeFrame_));
}

auto ScenePaneFrameContext::RequireActiveFrame() const
    -> Result<std::reference_wrapper<const ScenePaneFrame>> {
    if (activeFrame_ == nullptr) {
        return Result<std::reference_wrapper<const ScenePaneFrame>>::Err(
            ErrorCode::InvalidState, "Scene Pane provider requires an active product frame",
            ErrorSubsystem::Editor);
    }
    return Result<std::reference_wrapper<const ScenePaneFrame>>::Ok(std::cref(*activeFrame_));
}

auto ScenePaneFrameContext::HierarchyAvailability(std::uint64_t frameSerial) const
    -> Result<SurfaceAvailability> {
    DUCT_TRY_ASSIGN(auto frame, RequireFrame(frameSerial));
    return Result<SurfaceAvailability>::Ok(
        frame.get().hierarchy.has_value() ? frame.get().hierarchy->availability
                                          : Unavailable("Hierarchy projection is unavailable."));
}

auto ScenePaneFrameContext::InspectorAvailability(std::uint64_t frameSerial) const
    -> Result<SurfaceAvailability> {
    DUCT_TRY_ASSIGN(auto frame, RequireFrame(frameSerial));
    return Result<SurfaceAvailability>::Ok(
        frame.get().inspector.has_value() ? frame.get().inspector->availability
                                          : Unavailable("Inspector projection is unavailable."));
}

auto ScenePaneFrameContext::AssetBrowserAvailability(std::uint64_t frameSerial) const
    -> Result<SurfaceAvailability> {
    DUCT_TRY_ASSIGN(auto frame, RequireFrame(frameSerial));
    return Result<SurfaceAvailability>::Ok(
        frame.get().assetBrowser.has_value()
            ? frame.get().assetBrowser->availability
            : Unavailable("Asset Browser projection is unavailable."));
}

auto ScenePaneFrameContext::ConsoleAvailability(std::uint64_t frameSerial) const
    -> Result<SurfaceAvailability> {
    DUCT_TRY_ASSIGN(auto frame, RequireFrame(frameSerial));
    return Result<SurfaceAvailability>::Ok(frame.get().console.has_value()
                                               ? frame.get().console->availability
                                               : Unavailable("Console service is unavailable."));
}

auto ScenePaneFrameContext::OutputLogAvailability(std::uint64_t frameSerial) const
    -> Result<SurfaceAvailability> {
    DUCT_TRY_ASSIGN(auto frame, RequireFrame(frameSerial));
    return Result<SurfaceAvailability>::Ok(
        frame.get().outputLog.has_value() ? frame.get().outputLog->availability
                                          : Unavailable("Output Log projection is unavailable."));
}

auto ScenePaneFrameContext::DrawHierarchy(const PaneDrawContext& context) const -> Result<void> {
    DUCT_TRY_ASSIGN(auto frame, RequireActiveFrame());
    if (!frame.get().hierarchy.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Hierarchy Pane has no typed product frame",
                                 ErrorSubsystem::Editor);
    }
    const auto& pane = *frame.get().hierarchy;
    DUCT_TRY(RequireReady(pane.availability, "Hierarchy"));
    auto desc = pane.surface;
    desc.rect = ContentRect(context.contentRect);
    desc.interactionEnabled = desc.interactionEnabled && context.interactionEnabled;
    desc.focused = context.presentation.focused;
    desc.foregroundCanvas = &context.foregroundCanvas;
    DUCT_TRY_ASSIGN(auto result, hierarchy::Draw(context.canvas, context.dguiContext, desc));
    AppendIntents(frame.get().intents.hierarchy, std::move(result.intents));
    return Result<void>::Ok();
}

auto ScenePaneFrameContext::DrawInspector(const PaneDrawContext& context) const -> Result<void> {
    DUCT_TRY_ASSIGN(auto frame, RequireActiveFrame());
    if (!frame.get().inspector.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Inspector Pane has no typed product frame",
                                 ErrorSubsystem::Editor);
    }
    const auto& pane = *frame.get().inspector;
    DUCT_TRY(RequireReady(pane.availability, "Inspector"));
    auto desc = pane.surface;
    desc.rect = ContentRect(context.contentRect);
    desc.interactionEnabled = context.interactionEnabled;
    desc.tooltipCanvas = &context.foregroundCanvas;
    DUCT_TRY_ASSIGN(auto result, inspector::Draw(context.canvas, context.dguiContext, desc));
    AppendIntents(frame.get().intents.inspector, std::move(result.intents));
    frame.get().intents.inspectorOwner = result.owner;
    return Result<void>::Ok();
}

auto ScenePaneFrameContext::DrawAssetBrowser(const PaneDrawContext& context) const -> Result<void> {
    DUCT_TRY_ASSIGN(auto frame, RequireActiveFrame());
    if (!frame.get().assetBrowser.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Asset Browser Pane has no typed product frame",
                                 ErrorSubsystem::Editor);
    }
    const auto& pane = *frame.get().assetBrowser;
    DUCT_TRY(RequireReady(pane.availability, "Asset Browser"));
    auto desc = pane.surface;
    desc.rect = ContentRect(context.contentRect);
    desc.availability = pane.availability;
    desc.interactionEnabled = context.interactionEnabled;
    DUCT_TRY_ASSIGN(auto result, asset_browser::Draw(context.canvas, context.dguiContext, desc));
    AppendIntents(frame.get().intents.assetBrowser, std::move(result.intents));
    auto& visible = frame.get().intents.visibleAssetIds;
    visible.insert(visible.end(), result.visibleAssetIds.begin(), result.visibleAssetIds.end());
    return Result<void>::Ok();
}

auto ScenePaneFrameContext::DrawConsole(const PaneDrawContext& context) const -> Result<void> {
    DUCT_TRY_ASSIGN(auto frame, RequireActiveFrame());
    if (!frame.get().console.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidState, "Console Pane has no typed product frame",
                                 ErrorSubsystem::Editor);
    }
    const auto& pane = *frame.get().console;
    DUCT_TRY(RequireReady(pane.availability, "Console"));
    auto desc = pane.surface;
    desc.rect = ContentRect(context.contentRect);
    desc.availability = pane.availability;
    desc.interactionEnabled = context.interactionEnabled;
    desc.focused = context.presentation.focused;
    desc.foregroundCanvas = &context.foregroundCanvas;
    DUCT_TRY_ASSIGN(desc.input, dgui::QueryInputState(context.dguiContext));
    DUCT_TRY_ASSIGN(auto result,
                    ::duct::editor::DrawConsole(context.canvas, context.dguiContext, desc));
    AppendIntents(frame.get().intents.console, std::move(result.intents));
    return Result<void>::Ok();
}

auto ScenePaneFrameContext::DrawOutputLog(const PaneDrawContext& context) const -> Result<void> {
    DUCT_TRY_ASSIGN(auto frame, RequireActiveFrame());
    if (!frame.get().outputLog.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Output Log Pane has no typed product frame",
                                 ErrorSubsystem::Editor);
    }
    const auto& pane = *frame.get().outputLog;
    DUCT_TRY(RequireReady(pane.availability, "Output Log"));
    auto desc = pane.surface;
    desc.rect = ContentRect(context.contentRect);
    desc.availability = pane.availability;
    desc.interactionEnabled = context.interactionEnabled;
    DUCT_TRY_ASSIGN(auto result,
                    ::duct::editor::DrawOutputLog(context.canvas, context.dguiContext, desc));
    AppendIntents(frame.get().intents.outputLog, std::move(result.intents));
    return Result<void>::Ok();
}

} // namespace duct::editor
