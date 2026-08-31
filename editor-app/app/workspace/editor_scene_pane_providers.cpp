#include "editor_scene_pane_providers.h"

#include "editor_scene_pane_frame_context.h"
#include "engine/core/error/result_macros.h"

#include <memory>
#include <string>

namespace duct::editor {

namespace {

constexpr auto kPaneCapabilities = EditorPaneCapabilities::Close | EditorPaneCapabilities::Tab |
                                   EditorPaneCapabilities::Split | EditorPaneCapabilities::Float;

class HierarchyPaneProvider final : public IEditorPaneProvider {
  public:
    explicit HierarchyPaneProvider(EditorScenePaneFrameContext& context) : context_(&context) {}

    [[nodiscard]] auto EvaluateAvailability(const EditorPaneAvailabilityContext& context) const
        -> Result<EditorSurfaceAvailability> override {
        return context_->HierarchyAvailability(context.frameSerial);
    }
    [[nodiscard]] auto Draw(const EditorPaneDrawContext& context) const -> Result<void> override {
        return context_->DrawHierarchy(context);
    }

  private:
    EditorScenePaneFrameContext* context_ = nullptr;
};

class InspectorPaneProvider final : public IEditorPaneProvider {
  public:
    explicit InspectorPaneProvider(EditorScenePaneFrameContext& context) : context_(&context) {}

    [[nodiscard]] auto EvaluateAvailability(const EditorPaneAvailabilityContext& context) const
        -> Result<EditorSurfaceAvailability> override {
        return context_->InspectorAvailability(context.frameSerial);
    }
    [[nodiscard]] auto Draw(const EditorPaneDrawContext& context) const -> Result<void> override {
        return context_->DrawInspector(context);
    }

  private:
    EditorScenePaneFrameContext* context_ = nullptr;
};

class AssetBrowserPaneProvider final : public IEditorPaneProvider {
  public:
    explicit AssetBrowserPaneProvider(EditorScenePaneFrameContext& context) : context_(&context) {}

    [[nodiscard]] auto EvaluateAvailability(const EditorPaneAvailabilityContext& context) const
        -> Result<EditorSurfaceAvailability> override {
        return context_->AssetBrowserAvailability(context.frameSerial);
    }
    [[nodiscard]] auto Draw(const EditorPaneDrawContext& context) const -> Result<void> override {
        return context_->DrawAssetBrowser(context);
    }

  private:
    EditorScenePaneFrameContext* context_ = nullptr;
};

class ConsolePaneProvider final : public IEditorPaneProvider {
  public:
    explicit ConsolePaneProvider(EditorScenePaneFrameContext& context) : context_(&context) {}

    [[nodiscard]] auto EvaluateAvailability(const EditorPaneAvailabilityContext& context) const
        -> Result<EditorSurfaceAvailability> override {
        return context_->ConsoleAvailability(context.frameSerial);
    }
    [[nodiscard]] auto Draw(const EditorPaneDrawContext& context) const -> Result<void> override {
        return context_->DrawConsole(context);
    }

  private:
    EditorScenePaneFrameContext* context_ = nullptr;
};

class OutputLogPaneProvider final : public IEditorPaneProvider {
  public:
    explicit OutputLogPaneProvider(EditorScenePaneFrameContext& context) : context_(&context) {}

    [[nodiscard]] auto EvaluateAvailability(const EditorPaneAvailabilityContext& context) const
        -> Result<EditorSurfaceAvailability> override {
        return context_->OutputLogAvailability(context.frameSerial);
    }
    [[nodiscard]] auto Draw(const EditorPaneDrawContext& context) const -> Result<void> override {
        return context_->DrawOutputLog(context);
    }

  private:
    EditorScenePaneFrameContext* context_ = nullptr;
};

[[nodiscard]] auto PaneKey(std::string value) -> EditorPaneStableKey {
    return {.value = std::move(value)};
}

} // namespace

auto RegisterEditorScenePanes(EditorPaneRegistry& registry,
                              EditorScenePaneFrameContext& frameContext)
    -> Result<SceneWorkspacePaneKeys> {
    SceneWorkspacePaneKeys keys{
        .hierarchy = PaneKey("scene.hierarchy"),
        .inspector = PaneKey("scene.inspector"),
        .assetBrowser = PaneKey("scene.asset_browser"),
        .console = PaneKey("scene.console"),
        .output = PaneKey("scene.output_log"),
    };
    DUCT_TRY(registry.RegisterPane({
        .stableKey = keys.hierarchy,
        .title = "Hierarchy",
        .icon = ui_theme::EditorIconRole::EditorCollection,
        .category = EditorPaneCategory::Panel,
        .capabilities = kPaneCapabilities,
        .sizeContract = {.ideal = {.width = 320.0F, .height = 320.0F},
                         .usableMinimum = {.width = 240.0F, .height = 180.0F},
                         .emergencyMinimum = {.width = 180.0F, .height = 100.0F}},
        .provider = std::make_unique<HierarchyPaneProvider>(frameContext),
    }));
    DUCT_TRY(registry.RegisterPane({
        .stableKey = keys.inspector,
        .title = "Inspector",
        .icon = ui_theme::EditorIconRole::EditorPanel,
        .category = EditorPaneCategory::Panel,
        .capabilities = kPaneCapabilities,
        .sizeContract = {.ideal = {.width = 340.0F, .height = 480.0F},
                         .usableMinimum = {.width = 280.0F, .height = 260.0F},
                         .emergencyMinimum = {.width = 220.0F, .height = 140.0F}},
        .provider = std::make_unique<InspectorPaneProvider>(frameContext),
    }));
    DUCT_TRY(registry.RegisterPane({
        .stableKey = keys.assetBrowser,
        .title = "Asset Browser",
        .icon = ui_theme::EditorIconRole::EditorAssetBrowser,
        .category = EditorPaneCategory::Utility,
        .capabilities = kPaneCapabilities,
        .sizeContract = {.ideal = {.width = 720.0F, .height = 320.0F},
                         .usableMinimum = {.width = 360.0F, .height = 220.0F},
                         .emergencyMinimum = {.width = 300.0F, .height = 140.0F}},
        .provider = std::make_unique<AssetBrowserPaneProvider>(frameContext),
    }));
    DUCT_TRY(registry.RegisterPane({
        .stableKey = keys.console,
        .title = "Console",
        .icon = ui_theme::EditorIconRole::EditorConsole,
        .category = EditorPaneCategory::Utility,
        .capabilities = kPaneCapabilities,
        .sizeContract = {.ideal = {.width = 640.0F, .height = 260.0F},
                         .usableMinimum = {.width = 280.0F, .height = 160.0F},
                         .emergencyMinimum = {.width = 280.0F, .height = 120.0F}},
        .provider = std::make_unique<ConsolePaneProvider>(frameContext),
    }));
    DUCT_TRY(registry.RegisterPane({
        .stableKey = keys.output,
        .title = "Output Log",
        .icon = ui_theme::EditorIconRole::EditorOutput,
        .category = EditorPaneCategory::Utility,
        .capabilities = kPaneCapabilities,
        .sizeContract = {.ideal = {.width = 640.0F, .height = 260.0F},
                         .usableMinimum = {.width = 280.0F, .height = 160.0F},
                         .emergencyMinimum = {.width = 280.0F, .height = 120.0F}},
        .provider = std::make_unique<OutputLogPaneProvider>(frameContext),
    }));
    return Result<SceneWorkspacePaneKeys>::Ok(std::move(keys));
}

} // namespace duct::editor
