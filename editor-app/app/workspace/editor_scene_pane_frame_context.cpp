#include "editor_scene_pane_frame_context.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"

#include <iterator>
#include <string>
#include <utility>

namespace duct::editor {

namespace {

template <typename Value> [[nodiscard]] auto FrameError(std::string message) -> Result<Value> {
    return Result<Value>::Err(ErrorCode::InvalidState, std::move(message), ErrorSubsystem::Editor);
}

[[nodiscard]] auto ContentRect(const EditorWorkspaceLogicalRect& rect) -> dgui::DguiRect {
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

[[nodiscard]] auto Unavailable(std::string_view reason) -> EditorSurfaceAvailability {
    return {.state = EditorSurfaceAvailabilityState::Unavailable, .reason = reason};
}

[[nodiscard]] auto RequireReady(EditorSurfaceAvailability availability, std::string_view paneName)
    -> Result<void> {
    DUCT_TRY(ValidateEditorSurfaceAvailability(availability));
    if (availability.state != EditorSurfaceAvailabilityState::Ready) {
        return FrameError<void>(std::string(paneName) + " Pane is unavailable in the active frame");
    }
    return Result<void>::Ok();
}

} // namespace

auto EditorScenePaneIntentCollector::Empty() const noexcept -> bool {
    return hierarchy.empty() && inspector.empty() && assetBrowser.empty() && console.empty() &&
           outputLog.empty();
}

void EditorScenePaneIntentCollector::Clear() noexcept {
    hierarchy.clear();
    inspector.clear();
    assetBrowser.clear();
    console.clear();
    outputLog.clear();
}

auto EditorScenePaneFrameContext::BeginFrame(const EditorScenePaneFrame& frame) -> Result<void> {
    if (activeFrame_ != nullptr || frame.frameSerial == 0) {
        return FrameError<void>(
            "Scene Pane frame context requires one non-zero active product frame");
    }
    if (!frame.intents.Empty()) {
        return FrameError<void>("Scene Pane product frame requires an empty intent collector");
    }
    activeFrame_ = &frame;
    return Result<void>::Ok();
}

auto EditorScenePaneFrameContext::FinishFrame(std::uint64_t frameSerial) -> Result<void> {
    DUCT_TRY_ASSIGN(auto frame, RequireFrame(frameSerial));
    (void)frame;
    activeFrame_ = nullptr;
    return Result<void>::Ok();
}

auto EditorScenePaneFrameContext::AbortFrame(std::uint64_t frameSerial) -> Result<void> {
    DUCT_TRY_ASSIGN(auto frame, RequireFrame(frameSerial));
    frame.get().intents.Clear();
    activeFrame_ = nullptr;
    return Result<void>::Ok();
}

auto EditorScenePaneFrameContext::RequireFrame(std::uint64_t frameSerial) const
    -> Result<std::reference_wrapper<const EditorScenePaneFrame>> {
    if (activeFrame_ == nullptr || activeFrame_->frameSerial != frameSerial) {
        return FrameError<std::reference_wrapper<const EditorScenePaneFrame>>(
            "Scene Pane frame context does not own the requested product frame");
    }
    return Result<std::reference_wrapper<const EditorScenePaneFrame>>::Ok(std::cref(*activeFrame_));
}

auto EditorScenePaneFrameContext::RequireActiveFrame() const
    -> Result<std::reference_wrapper<const EditorScenePaneFrame>> {
    if (activeFrame_ == nullptr) {
        return FrameError<std::reference_wrapper<const EditorScenePaneFrame>>(
            "Scene Pane provider requires an active product frame");
    }
    return Result<std::reference_wrapper<const EditorScenePaneFrame>>::Ok(std::cref(*activeFrame_));
}

auto EditorScenePaneFrameContext::HierarchyAvailability(std::uint64_t frameSerial) const
    -> Result<EditorSurfaceAvailability> {
    DUCT_TRY_ASSIGN(auto frame, RequireFrame(frameSerial));
    return Result<EditorSurfaceAvailability>::Ok(
        frame.get().hierarchy.has_value() ? frame.get().hierarchy->availability
                                          : Unavailable("Hierarchy projection is unavailable."));
}

auto EditorScenePaneFrameContext::InspectorAvailability(std::uint64_t frameSerial) const
    -> Result<EditorSurfaceAvailability> {
    DUCT_TRY_ASSIGN(auto frame, RequireFrame(frameSerial));
    return Result<EditorSurfaceAvailability>::Ok(
        frame.get().inspector.has_value() ? frame.get().inspector->availability
                                          : Unavailable("Inspector projection is unavailable."));
}

auto EditorScenePaneFrameContext::AssetBrowserAvailability(std::uint64_t frameSerial) const
    -> Result<EditorSurfaceAvailability> {
    DUCT_TRY_ASSIGN(auto frame, RequireFrame(frameSerial));
    return Result<EditorSurfaceAvailability>::Ok(
        frame.get().assetBrowser.has_value()
            ? frame.get().assetBrowser->availability
            : Unavailable("Asset Browser projection is unavailable."));
}

auto EditorScenePaneFrameContext::ConsoleAvailability(std::uint64_t frameSerial) const
    -> Result<EditorSurfaceAvailability> {
    DUCT_TRY_ASSIGN(auto frame, RequireFrame(frameSerial));
    return Result<EditorSurfaceAvailability>::Ok(
        frame.get().console.has_value() ? frame.get().console->availability
                                        : Unavailable("Console service is unavailable."));
}

auto EditorScenePaneFrameContext::OutputLogAvailability(std::uint64_t frameSerial) const
    -> Result<EditorSurfaceAvailability> {
    DUCT_TRY_ASSIGN(auto frame, RequireFrame(frameSerial));
    return Result<EditorSurfaceAvailability>::Ok(
        frame.get().outputLog.has_value() ? frame.get().outputLog->availability
                                          : Unavailable("Output Log projection is unavailable."));
}

auto EditorScenePaneFrameContext::DrawHierarchy(const EditorPaneDrawContext& context) const
    -> Result<void> {
    DUCT_TRY_ASSIGN(auto frame, RequireActiveFrame());
    if (!frame.get().hierarchy.has_value()) {
        return FrameError<void>("Hierarchy Pane has no typed product frame");
    }
    const auto& pane = *frame.get().hierarchy;
    DUCT_TRY(RequireReady(pane.availability, "Hierarchy"));
    auto desc = pane.surface;
    desc.rect = ContentRect(context.contentRect);
    desc.uiScale = context.uiScale;
    desc.interactionEnabled = context.interactionEnabled;
    DUCT_TRY_ASSIGN(auto result,
                    DrawEditorSceneHierarchy(context.canvas, context.dguiContext, desc));
    AppendIntents(frame.get().intents.hierarchy, std::move(result.intents));
    return Result<void>::Ok();
}

auto EditorScenePaneFrameContext::DrawInspector(const EditorPaneDrawContext& context) const
    -> Result<void> {
    DUCT_TRY_ASSIGN(auto frame, RequireActiveFrame());
    if (!frame.get().inspector.has_value()) {
        return FrameError<void>("Inspector Pane has no typed product frame");
    }
    const auto& pane = *frame.get().inspector;
    DUCT_TRY(RequireReady(pane.availability, "Inspector"));
    auto desc = pane.surface;
    desc.rect = ContentRect(context.contentRect);
    desc.uiScale = context.uiScale;
    desc.interactionEnabled = context.interactionEnabled;
    DUCT_TRY_ASSIGN(auto result, DrawEditorInspector(context.canvas, context.dguiContext, desc));
    AppendIntents(frame.get().intents.inspector, std::move(result.intents));
    return Result<void>::Ok();
}

auto EditorScenePaneFrameContext::DrawAssetBrowser(const EditorPaneDrawContext& context) const
    -> Result<void> {
    DUCT_TRY_ASSIGN(auto frame, RequireActiveFrame());
    if (!frame.get().assetBrowser.has_value()) {
        return FrameError<void>("Asset Browser Pane has no typed product frame");
    }
    const auto& pane = *frame.get().assetBrowser;
    DUCT_TRY(RequireReady(pane.availability, "Asset Browser"));
    auto desc = pane.surface;
    desc.rect = ContentRect(context.contentRect);
    desc.availability = pane.availability;
    desc.uiScale = context.uiScale;
    desc.interactionEnabled = context.interactionEnabled;
    DUCT_TRY_ASSIGN(auto result, DrawEditorAssetBrowser(context.canvas, context.dguiContext, desc));
    AppendIntents(frame.get().intents.assetBrowser, std::move(result.intents));
    return Result<void>::Ok();
}

auto EditorScenePaneFrameContext::DrawConsole(const EditorPaneDrawContext& context) const
    -> Result<void> {
    DUCT_TRY_ASSIGN(auto frame, RequireActiveFrame());
    if (!frame.get().console.has_value()) {
        return FrameError<void>("Console Pane has no typed product frame");
    }
    const auto& pane = *frame.get().console;
    DUCT_TRY(RequireReady(pane.availability, "Console"));
    auto desc = pane.surface;
    desc.rect = ContentRect(context.contentRect);
    desc.availability = pane.availability;
    desc.uiScale = context.uiScale;
    desc.interactionEnabled = context.interactionEnabled;
    DUCT_TRY_ASSIGN(auto result, DrawEditorConsole(context.canvas, context.dguiContext, desc));
    AppendIntents(frame.get().intents.console, std::move(result.intents));
    return Result<void>::Ok();
}

auto EditorScenePaneFrameContext::DrawOutputLog(const EditorPaneDrawContext& context) const
    -> Result<void> {
    DUCT_TRY_ASSIGN(auto frame, RequireActiveFrame());
    if (!frame.get().outputLog.has_value()) {
        return FrameError<void>("Output Log Pane has no typed product frame");
    }
    const auto& pane = *frame.get().outputLog;
    DUCT_TRY(RequireReady(pane.availability, "Output Log"));
    auto desc = pane.surface;
    desc.rect = ContentRect(context.contentRect);
    desc.availability = pane.availability;
    desc.uiScale = context.uiScale;
    desc.interactionEnabled = context.interactionEnabled;
    DUCT_TRY_ASSIGN(auto result, DrawEditorOutputLog(context.canvas, context.dguiContext, desc));
    AppendIntents(frame.get().intents.outputLog, std::move(result.intents));
    return Result<void>::Ok();
}

} // namespace duct::editor
