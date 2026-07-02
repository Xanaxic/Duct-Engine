#include "editor_workbench.h"

#include "editor_chrome_controller.h"
#include "editor_pending_close_surface.h"
#include "editor_project_paths.h"
#include "editor_scene_binding.h"
#include "editor_scene_document.h"
#include "editor_scene_document_controller.h"
#include "editor_shortcuts.h"
#include "editor_viewport_camera.h"

#include "engine/application/engine_context.h"
#include "engine/core/error/error_code.h"
#include "engine/core/log/log.h"
#include "engine/core/math/angle.h"
#include "engine/core/math/epsilon.h"
#include "engine/platform/event.h"
#include "engine/platform/input.h"
#include "engine/platform/native_dialog.h"
#include "engine/platform/window.h"
#include "engine/rendering/overlays/analytic_grid_overlay.h"
#include "engine/rendering/render_runtime/render_runtime_instance.h"
#include "engine/scene/scene_serializer.h"
#include "engine/scene/scene_world.h"
#include "engine/ui/editor_documents/scene_command_context.h"
#include "engine/ui/editor_framework/editor_action_registry.h"
#include "engine/ui/editor_framework/editor_binding_registry.h"
#include "engine/ui/editor_framework/editor_builtin_actions.h"
#include "engine/ui/editor_framework/editor_document_registry.h"
#include "engine/ui/editor_framework/editor_input_system.h"
#include "engine/ui/editor_framework/editor_layout_manager.h"
#include "engine/ui/editor_framework/editor_menu_registry.h"
#include "engine/ui/editor_framework/editor_panel_registry.h"
#include "engine/ui/editor_framework/editor_project_session.h"
#include "engine/ui/editor_framework/editor_reflection_context.h"
#include "engine/ui/editor_framework/editor_settings.h"
#include "engine/ui/editor_framework/editor_shell.h"
#include "engine/ui/editor_framework/viewport_navigation_tool.h"
#include "engine/ui/editor_framework/viewport_panel.h"
#include "engine/ui/editor_panels/hierarchy_panel.h"
#include "engine/ui/editor_panels/inspector_panel.h"
#include "engine/ui/editor_panels/project_panel.h"
#include "engine/ui/editor_tools/editor_tool_manager.h"
#include "engine/ui/editor_tools/rotate_tool.h"
#include "engine/ui/editor_tools/scale_tool.h"
#include "engine/ui/editor_tools/select_tool.h"
#include "engine/ui/editor_tools/translate_tool.h"
#include "engine/ui/ui_runtime/ui_runtime.h"

#include <imgui.h>

#include <algorithm>
#include <array>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace duct::editor {

namespace {
constexpr log::Category kLogCategory{"EditorWorkbench"};
constexpr std::int32_t kCustomChromeTitleBarHeight = 32;
constexpr std::int32_t kCustomChromeResizeBorder = 6;
constexpr std::int32_t kCustomChromeButtonWidth = 46;
constexpr std::int32_t kCustomChromeDragWidth = 220;

[[nodiscard]] auto ValidateRequiredServices(const editor_framework::EditorServices& services)
    -> Result<void> {
    if (services.theme == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData, "EditorServices.theme is null");
    }
    if (services.reflection == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData, "EditorServices.reflection is null");
    }
    if (services.editContext == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData, "EditorServices.editContext is null");
    }
    return Result<void>::Ok();
}

void AddHitTestRect(platform::WindowHitTestProvider& provider, platform::WindowHitTestRegion region,
                    std::int32_t x, std::int32_t y, std::int32_t width, std::int32_t height) {
    if (width <= 0 || height <= 0) {
        return;
    }
    provider.regions.push_back(platform::WindowHitTestRect{
        .region = region,
        .rect =
            platform::WindowChromeRect{
                .x = x,
                .y = y,
                .width = width,
                .height = height,
            },
    });
}

[[nodiscard]] auto BuildChromeHitTestProvider(std::uint32_t logicalWidth)
    -> platform::WindowHitTestProvider {
    const auto width = static_cast<std::int32_t>(logicalWidth);
    const std::int32_t buttonStripWidth = kCustomChromeButtonWidth * 3;
    const std::int32_t minButtonX = width - buttonStripWidth;
    const std::int32_t maxButtonX = width - (kCustomChromeButtonWidth * 2);
    const std::int32_t closeButtonX = width - kCustomChromeButtonWidth;
    const std::int32_t captionWidth = std::min(kCustomChromeDragWidth, std::max(0, minButtonX));

    platform::WindowHitTestProvider provider;
    provider.fallbackTitleBarHeight = kCustomChromeTitleBarHeight;
    provider.fallbackResizeBorder = kCustomChromeResizeBorder;
    provider.regions.reserve(10);

    AddHitTestRect(provider, platform::WindowHitTestRegion::ResizeTopLeft, 0, 0,
                   kCustomChromeResizeBorder, kCustomChromeResizeBorder);
    AddHitTestRect(provider, platform::WindowHitTestRegion::ResizeTopRight,
                   width - kCustomChromeResizeBorder, 0, kCustomChromeResizeBorder,
                   kCustomChromeResizeBorder);
    AddHitTestRect(provider, platform::WindowHitTestRegion::ResizeTop, kCustomChromeResizeBorder, 0,
                   width - (kCustomChromeResizeBorder * 2), kCustomChromeResizeBorder);

    const std::int32_t buttonY = kCustomChromeResizeBorder;
    const std::int32_t buttonHeight = kCustomChromeTitleBarHeight - kCustomChromeResizeBorder;
    AddHitTestRect(provider, platform::WindowHitTestRegion::MinimizeButton, minButtonX, buttonY,
                   kCustomChromeButtonWidth, buttonHeight);
    AddHitTestRect(provider, platform::WindowHitTestRegion::MaximizeButton, maxButtonX, buttonY,
                   kCustomChromeButtonWidth, buttonHeight);
    AddHitTestRect(provider, platform::WindowHitTestRegion::CloseButton, closeButtonX, buttonY,
                   kCustomChromeButtonWidth, buttonHeight);

    AddHitTestRect(provider, platform::WindowHitTestRegion::Caption, 0, buttonY, captionWidth,
                   buttonHeight);
    AddHitTestRect(provider, platform::WindowHitTestRegion::Client, captionWidth, buttonY,
                   minButtonX - captionWidth, buttonHeight);
    return provider;
}

void DrawChromeButtonGlyph(ImDrawList& drawList, const ImVec2& topLeft, const char* glyph,
                           ImU32 background, ImU32 foreground) {
    const ImVec2 size{static_cast<float>(kCustomChromeButtonWidth),
                      static_cast<float>(kCustomChromeTitleBarHeight)};
    const ImVec2 bottomRight{topLeft.x + size.x, topLeft.y + size.y};
    drawList.AddRectFilled(topLeft, bottomRight, background);
    const ImVec2 textSize = ImGui::CalcTextSize(glyph);
    const ImVec2 textPos{topLeft.x + ((size.x - textSize.x) * 0.5F),
                         topLeft.y + ((size.y - textSize.y) * 0.5F)};
    drawList.AddText(textPos, foreground, glyph);
}

void DrawChromeButtonOverlay(std::uint32_t logicalWidth) {
    ImGuiViewport* viewport = ImGui::GetMainViewport();
    if (viewport == nullptr) {
        return;
    }

    auto* drawList = ImGui::GetForegroundDrawList(viewport);
    if (drawList == nullptr) {
        return;
    }

    const float width = static_cast<float>(logicalWidth);
    const ImVec2 origin = viewport->Pos;
    const ImU32 button = ImGui::GetColorU32(ImGuiCol_Button);
    const ImU32 buttonHovered = ImGui::GetColorU32(ImGuiCol_ButtonHovered);
    const ImU32 text = ImGui::GetColorU32(ImGuiCol_Text);

    DrawChromeButtonGlyph(*drawList,
                          ImVec2{origin.x + width - (kCustomChromeButtonWidth * 3.0F), origin.y},
                          "-", button, text);
    DrawChromeButtonGlyph(*drawList,
                          ImVec2{origin.x + width - (kCustomChromeButtonWidth * 2.0F), origin.y},
                          "+", button, text);
    DrawChromeButtonGlyph(*drawList, ImVec2{origin.x + width - kCustomChromeButtonWidth, origin.y},
                          "x", buttonHovered, text);
}

[[nodiscard]] auto ResolveToolActionIds(const editor_framework::EditorActionRegistry& registry)
    -> Result<EditorToolActionIds> {
    EditorToolActionIds ids{};

    const auto assign = [&](editor_framework::EditorActionId& slot,
                            const char* stableName) -> Result<void> {
        auto found = registry.Find(stableName);
        if (found.IsErr()) {
            return Result<void>::Err(found.GetError(),
                                     "ResolveToolActionIds: " + std::string(found.GetMessage()));
        }
        slot = found.Unwrap();
        return Result<void>::Ok();
    };

    if (auto result = assign(ids.selectTool, "duct.action.tool.select"); result.IsErr()) {
        return Result<EditorToolActionIds>::Err(result.GetError(),
                                                std::string(result.GetMessage()));
    }
    if (auto result = assign(ids.translateTool, "duct.action.tool.translate"); result.IsErr()) {
        return Result<EditorToolActionIds>::Err(result.GetError(),
                                                std::string(result.GetMessage()));
    }
    if (auto result = assign(ids.rotateTool, "duct.action.tool.rotate"); result.IsErr()) {
        return Result<EditorToolActionIds>::Err(result.GetError(),
                                                std::string(result.GetMessage()));
    }
    if (auto result = assign(ids.scaleTool, "duct.action.tool.scale"); result.IsErr()) {
        return Result<EditorToolActionIds>::Err(result.GetError(),
                                                std::string(result.GetMessage()));
    }

    return Result<EditorToolActionIds>::Ok(ids);
}

[[nodiscard]] auto RegisterDefaultTools(EditorToolManager& manager) -> Result<void> {
    if (auto result = manager.Register(std::make_unique<SelectTool>()); result.IsErr()) {
        return result;
    }
    if (auto result = manager.Register(std::make_unique<TranslateTool>()); result.IsErr()) {
        return result;
    }
    if (auto result = manager.Register(std::make_unique<RotateTool>()); result.IsErr()) {
        return result;
    }
    if (auto result = manager.Register(std::make_unique<ScaleTool>()); result.IsErr()) {
        return result;
    }
    return manager.Activate("select");
}

[[nodiscard]] auto
LayoutSourceName(editor_framework::EditorLayoutLoadReport::Source source) noexcept -> const char* {
    using Source = editor_framework::EditorLayoutLoadReport::Source;
    switch (source) {
    case Source::BuiltInDefault:
        return "built-in default";
    case Source::ProjectRecommended:
        return "project recommended";
    case Source::UserProject:
        return "user project";
    case Source::GlobalUser:
        return "global user";
    }
    return "unknown";
}

class LambdaCommandHandler final : public editor_framework::IEditorCommandHandler {
  public:
    using Fn = std::function<Result<void>(editor_framework::EditorCommandInvokeContext&)>;

    explicit LambdaCommandHandler(Fn fn) : fn_(std::move(fn)) {}

    [[nodiscard]] auto Execute(editor_framework::EditorCommandInvokeContext& ctx)
        -> Result<void> override {
        return fn_(ctx);
    }

  private:
    Fn fn_;
};

class ScopedSceneWorldBorrow {
  public:
    ScopedSceneWorldBorrow(editor_framework::EditContext& editContext,
                           scene::SceneWorld* sceneWorld) noexcept
        : editContext_(editContext), previous_(editContext.sceneWorld) {
        editContext_.sceneWorld = sceneWorld;
    }

    ~ScopedSceneWorldBorrow() { editContext_.sceneWorld = previous_; }

    ScopedSceneWorldBorrow(const ScopedSceneWorldBorrow&) = delete;
    auto operator=(const ScopedSceneWorldBorrow&) -> ScopedSceneWorldBorrow& = delete;

  private:
    editor_framework::EditContext& editContext_;
    scene::SceneWorld* previous_ = nullptr;
};

[[nodiscard]] auto SceneFileFilter() -> platform::NativeDialogFilter {
    return platform::NativeDialogFilter{
        .name = "Duct Scene",
        .pattern = "ductscene",
    };
}

[[nodiscard]] auto ProjectSceneDirectory(const EditorProjectSession& projectSession)
    -> std::filesystem::path {
    if (!projectSession.HasProject()) {
        return {};
    }

    const auto& project = *projectSession.project;
    const auto sceneParent = project.defaultScene.parent_path();
    if (sceneParent.empty()) {
        return project.contentRoot;
    }
    return project.contentRoot / sceneParent;
}

[[nodiscard]] auto SceneDialogInitialDirectory(const EditorSceneDocument& document,
                                               const EditorProjectSession& projectSession)
    -> std::filesystem::path {
    const auto sourcePath = document.SourcePath();
    if (sourcePath.has_value() && !sourcePath->empty()) {
        return sourcePath->parent_path();
    }
    return ProjectSceneDirectory(projectSession);
}

[[nodiscard]] auto SceneDialogDefaultFileName(const EditorSceneDocument& document) -> std::string {
    const auto sourcePath = document.SourcePath();
    if (sourcePath.has_value() && !sourcePath->filename().empty()) {
        return sourcePath->filename().string();
    }
    const auto displayName = document.DisplayName();
    if (!displayName.empty()) {
        return std::string(displayName);
    }
    return "Untitled.ductscene";
}

[[nodiscard]] auto ResolveThemeColor(const imgui_theme::EditorThemeRuntimeStore& theme,
                                     imgui_theme::EditorColorRole role, const char* label)
    -> Result<math::float4> {
    auto color = imgui_theme::TryColor(theme, role);
    if (color.IsErr()) {
        return Result<math::float4>::Err(color.GetError(), std::string(label) + ": " +
                                                               std::string(color.GetMessage()));
    }
    return color;
}

} // namespace

struct EditorWorkbench::Impl {
    EditorWorkbenchDesc desc{};
    bool initialized = false;
    std::uint64_t frameSerial = 0;

    ui_runtime::EditorUiRuntime uiRuntime{};
    std::optional<editor_framework::EditorReflectionContext> reflection;
    editor_framework::EditContext editContext{};
    editor_framework::EditorPanelRegistry panelRegistry{};
    editor_framework::EditorLayoutManager layoutManager{};
    editor_framework::EditorShell shell{};
    editor_framework::ViewportPanel* viewportPanel = nullptr;

    std::optional<scene::SceneSerializer> sceneSerializer;
    EditorSceneBinding binding{};
    EditorViewportCameraState viewportCamera{};
    std::optional<EditorViewportSize> lastValidCameraSize;
    EditorInputCaptureState inputCapture{};
    float frameDeltaSeconds = 1.0F / 60.0F;

    // Project session and document registry.
    EditorProjectSession projectSession{};
    editor_framework::EditorDocumentRegistry documentRegistry{};
    std::uint64_t nextTransientDocumentHandle = 1;

    // Viewport fly-camera input and tuning persistence.
    // The action/binding registries and input system borrow each other by
    // pointer, so they live in this heap-allocated Impl (never relocated after
    // construction) and are built once in Initialize.
    editor_framework::EditorActionRegistry actionRegistry{};
    std::optional<editor_framework::EditorBindingRegistry> bindingRegistry;
    std::optional<editor_framework::EditorInputSystem> inputSystem;
    std::vector<editor_framework::EditorActionState> frameActionStates;
    editor_framework::EditorCommandRegistry commandRegistry{};
    editor_framework::EditorMenuRegistry menuRegistry{};
    editor_framework::ViewportNavIds navIds{};
    editor_framework::ViewportNavigationTool navTool{};
    EditorToolManager toolManager{};
    EditorViewportCameraTuning cameraTuning{};
    editor_framework::EditorSettings editorSettings{};
    EditorChromeController chromeController{};
    std::filesystem::path settingsPath; // empty → no persistence target resolved
    bool settingsPathValid = false;
    std::filesystem::path globalLayoutPath;
    std::filesystem::path projectRecommendedLayoutPath;
    bool layoutLoaded = false;

    // Editor grid floor overlay settings. The render path consumes these via a
    // GPU analytic overlay pass; no scene entity or CPU grid mesh is produced.
    render_overlays::AnalyticGridOverlayConfig gridConfig{};
    ui_runtime::UiDrawContext uiDrawContext{};
    std::optional<EditorPendingCloseState> pendingClose;
    std::optional<EditorPendingDocumentActionState> pendingDocumentAction;

    /// Persist editor_settings.toml (atomic). No-op when no settings path was
    /// resolved. Errors are logged, not fatal — a transient write failure must
    /// not abort the editor frame.
    void PersistEditorSettings(platform::Window* window) {
        if (!settingsPathValid) {
            return;
        }
        editorSettings.viewportCamera = cameraTuning;
        if (window != nullptr && chromeController.IsInitialized()) {
            auto captured = chromeController.CaptureSettings(*window);
            if (captured.IsOk()) {
                editorSettings.window = std::move(captured).Unwrap();
            } else {
                DUCT_LOG_WARN(kLogCategory, "Failed to capture window settings: %s",
                              std::string(captured.GetMessage()).c_str());
            }
        }

        if (auto saved = editor_framework::SaveEditorSettingsAtomic(editorSettings, settingsPath);
            saved.IsErr()) {
            DUCT_LOG_WARN(kLogCategory, "Failed to persist editor_settings.toml: %s",
                          std::string(saved.GetMessage()).c_str());
        }
    }

    void PersistCameraTuning(platform::Window* window) { PersistEditorSettings(window); }

    /// Drive the RMB fly camera from this frame's input snapshot.
    /// Gated on: input present, ImGui not capturing keyboard text, and the
    /// viewport panel hovered (so navigation only starts over the 3D view).
    /// Persists tuning when the wheel changed move speed this frame.
    [[nodiscard]] auto TickViewportNavigation(const platform::Input& input, float deltaSeconds,
                                              platform::Window* window) -> Result<void> {
        if (!inputSystem.has_value()) {
            return Result<void>::Ok();
        }

        const bool viewportHovered = viewportPanel != nullptr && viewportPanel->MouseInside();

        std::array<editor_framework::EditorInputContext, 3> contexts{
            editor_framework::EditorInputContext::Viewport,
            editor_framework::EditorInputContext::Panel,
            editor_framework::EditorInputContext::Global,
        };
        editor_framework::EditorInputFrameDesc inputDesc{
            .input = input,
            .activeContexts = contexts,
            .viewportHovered = viewportHovered,
            .imguiWantsTextInput = inputCapture.wantCaptureKeyboard,
        };

        auto resolved = inputSystem->ResolveFrame(inputDesc);
        if (resolved.IsErr()) {
            return Result<void>::Err(resolved.GetError(), "Editor input resolve failed: " +
                                                              std::string(resolved.GetMessage()));
        }
        frameActionStates = std::move(resolved).Unwrap();

        // Mouse-look delta only counts while the viewport is the active surface.
        const auto [mouseDx, mouseDy] = input.GetMouseDelta();

        editor_framework::ViewportNavFrameDesc navDesc{};
        navDesc.ids = &navIds;
        navDesc.actionStates = frameActionStates;
        navDesc.mouseDeltaX = mouseDx;
        navDesc.mouseDeltaY = mouseDy;
        navDesc.deltaTimeSeconds = deltaSeconds;

        navTool.Tick(navDesc, viewportCamera, cameraTuning);

        if (navTool.IsSpeedDirty()) {
            PersistCameraTuning(window);
        }
        return Result<void>::Ok();
    }

    [[nodiscard]] auto TickViewportTools(float deltaSeconds) -> Result<void> {
        if (!lastValidCameraSize.has_value()) {
            return Result<void>::Ok();
        }

        if (viewportPanel == nullptr) {
            return Result<void>::Ok();
        }
        const auto viewportRect = viewportPanel->ViewportRect();
        if (viewportRect.width <= 0.0F || viewportRect.height <= 0.0F) {
            return Result<void>::Ok();
        }

        auto cameraView = BuildEditorSceneCameraView(viewportCamera, lastValidCameraSize->width,
                                                     lastValidCameraSize->height);
        if (cameraView.IsErr()) {
            return Result<void>::Err(cameraView.GetError(), std::string(cameraView.GetMessage()));
        }

        const auto view = std::move(cameraView).Unwrap();
        EditorToolFrameDesc toolDesc{};
        toolDesc.actionStates = frameActionStates;
        toolDesc.editContext = &editContext;
        toolDesc.activeDocument = documentRegistry.GetActiveDocument();
        toolDesc.viewportRect = &viewportRect;
        toolDesc.viewMatrix = &view.viewMatrix.m[0][0];
        toolDesc.projMatrix = &view.projectionMatrix.m[0][0];
        toolDesc.theme = &uiRuntime.ThemeStore();
        toolDesc.deltaTimeSeconds = deltaSeconds;
        return toolManager.Tick(toolDesc);
    }

    [[nodiscard]] auto BuildServices(platform::Window* ownerWindow = nullptr)
        -> Result<editor_framework::EditorServices> {
        uiDrawContext = ui_runtime::UiDrawContext{};
        const ui_runtime::UiDrawContext* ui = nullptr;
        if (uiRuntime.IsInitialized()) {
            auto drawContext = uiRuntime.CreateDrawContext();
            if (drawContext.IsErr()) {
                return Result<editor_framework::EditorServices>::Err(
                    drawContext.GetError(), "EditorWorkbench services UI draw context: " +
                                                std::string(drawContext.GetMessage()));
            }
            uiDrawContext = drawContext.Unwrap();
            ui = &uiDrawContext;
        }
        return Result<editor_framework::EditorServices>::Ok(editor_framework::EditorServices{
            .ui = ui,
            .theme = &uiRuntime.ThemeStore(),
            .reflection = reflection.has_value() ? &*reflection : nullptr,
            .editContext = &editContext,
            .panels = &panelRegistry,
            .menus = &menuRegistry,
            .commands = &commandRegistry,
            .layout = &layoutManager,
            .input = inputSystem.has_value() ? &*inputSystem : nullptr,
            .tools = &toolManager,
            .activeToolName = toolManager.ActiveToolName(),
            .documents = &documentRegistry,
            .projectSession = &projectSession,
            .ownerWindow = ownerWindow,
        });
    }

    [[nodiscard]] auto BuildLayoutLoadDesc() const -> editor_framework::EditorLayoutLoadDesc {
        editor_framework::EditorLayoutLoadDesc loadDesc{};
        loadDesc.globalUserLayoutPath = globalLayoutPath;

        if (projectSession.HasProject()) {
            const auto& project = *projectSession.project;
            loadDesc.projectScope = editor_framework::EditorLayoutProjectScope{
                .projectId = project.id,
                .projectRoot = project.projectRoot,
                .projectRecommendedLayoutPath = projectRecommendedLayoutPath,
                .userProjectLayoutPath = projectSession.userLayoutPath,
            };
        }

        return loadDesc;
    }

    [[nodiscard]] auto LoadLayoutIfNeeded() -> Result<void> {
        if (layoutLoaded) {
            return Result<void>::Ok();
        }

        auto loaded = layoutManager.Load(BuildLayoutLoadDesc());
        if (loaded.IsErr()) {
            return Result<void>::Err(loaded.GetError(), "EditorWorkbench layout load: " +
                                                            std::string(loaded.GetMessage()));
        }

        const auto report = loaded.Unwrap();
        if (report.recovered) {
            DUCT_LOG_INFO(kLogCategory, "Editor layout source: %s (recovered: %s)",
                          LayoutSourceName(report.source), report.message.c_str());
        } else {
            DUCT_LOG_INFO(kLogCategory, "Editor layout source: %s",
                          LayoutSourceName(report.source));
        }
        layoutLoaded = true;
        return Result<void>::Ok();
    }

    [[nodiscard]] auto InitializeUiRuntimeIfNeeded(const EditorFrameDesc& frame) -> Result<void> {
        if (uiRuntime.IsInitialized()) {
            return Result<void>::Ok();
        }
        if (frame.fontResolver == nullptr) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "EditorWorkbench UI runtime requires a font resolver");
        }

        const float dpiScale = frame.dpiScale > 0.0F ? frame.dpiScale : desc.dpiScale;
        ui_runtime::EditorUiRuntimeDesc runtimeDesc{
            .themeId = desc.themeId,
            .fontResolver = frame.fontResolver,
            .iconAtlas = frame.iconAtlas,
            .iconManifest = frame.iconManifest,
            .texturePolicy = frame.texturePolicy,
            .effectTextures = frame.effectTextures,
            .effectTextureCount = frame.effectTextureCount,
            .dpiScale = dpiScale,
        };
        auto runtimeResult = uiRuntime.Initialize(runtimeDesc);
        if (runtimeResult.IsErr()) {
            return Result<void>::Err(runtimeResult.GetError(),
                                     "EditorWorkbench UI runtime: " +
                                         std::string(runtimeResult.GetMessage()));
        }
        return runtimeResult;
    }

    [[nodiscard]] auto SubmitSceneCameraView(render_runtime::RenderRuntimeInstance& scenePreview)
        -> Result<void> {
        if (!lastValidCameraSize.has_value()) {
            return scenePreview.SetExternalCameraView(scene::SceneCameraView{});
        }

        auto view = BuildEditorSceneCameraView(viewportCamera, lastValidCameraSize->width,
                                               lastValidCameraSize->height);
        if (view.IsErr()) {
            return Result<void>::Err(view.GetError(), std::string(view.GetMessage()));
        }
        return scenePreview.SetExternalCameraView(view.Unwrap());
    }

    [[nodiscard]] auto
    ApplyObservedViewportSize(render_runtime::RenderRuntimeInstance& scenePreview) -> Result<void> {
        if (viewportPanel == nullptr) {
            return Result<void>::Ok();
        }
        const std::uint32_t panelW = viewportPanel->ContentWidth();
        const std::uint32_t panelH = viewportPanel->ContentHeight();
        if (panelW == 0 || panelH == 0) {
            return Result<void>::Ok();
        }

        lastValidCameraSize = EditorViewportSize{.width = panelW, .height = panelH};
        return scenePreview.SetViewportRenderSize(panelW, panelH);
    }

    [[nodiscard]] auto DrawCustomChrome(app::EngineContext& engine) -> Result<void> {
        if (!chromeController.IsInitialized() || engine.window == nullptr ||
            chromeController.ChromeMode() != platform::WindowChromeMode::CustomEditorChrome) {
            return Result<void>::Ok();
        }

        auto logicalSize = engine.window->GetLogicalSize();
        if (logicalSize.IsErr()) {
            return Result<void>::Err(logicalSize.GetError(),
                                     "EditorWorkbench chrome logical size: " +
                                         std::string(logicalSize.GetMessage()));
        }

        const auto [width, height] = logicalSize.Unwrap();
        if (width == 0 || height == 0) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "EditorWorkbench chrome requires a non-zero window size");
        }

        DrawChromeButtonOverlay(width);
        return chromeController.SubmitHitTestProvider(*engine.window,
                                                      BuildChromeHitTestProvider(width));
    }

    [[nodiscard]] auto MakeSceneDocumentController(app::EngineContext* engine = nullptr)
        -> EditorSceneDocumentController {
        auto* sceneWorld = editContext.sceneWorld;
        if (sceneWorld == nullptr && engine != nullptr) {
            sceneWorld = engine->sceneWorld;
        }

        return EditorSceneDocumentController(EditorSceneDocumentControllerDesc{
            .documents = &documentRegistry,
            .sceneWorld = sceneWorld,
            .serializer = sceneSerializer.has_value() ? &*sceneSerializer : nullptr,
            .commandStack = &editContext.commandStack,
            .selection = &editContext.selection,
            .binding = &binding,
            .projectSession = &projectSession,
        });
    }

    [[nodiscard]] auto ActiveSceneDocumentForDialog() const -> Result<EditorSceneDocument*> {
        auto* activeDoc = documentRegistry.GetActiveDocument();
        if (activeDoc == nullptr) {
            return Result<EditorSceneDocument*>::Err(ErrorCode::InvalidData,
                                                     "EditorWorkbench: no active document");
        }
        auto* sceneDoc = dynamic_cast<EditorSceneDocument*>(activeDoc);
        if (sceneDoc == nullptr) {
            return Result<EditorSceneDocument*>::Err(
                ErrorCode::InvalidData, "EditorWorkbench: active document is not a scene");
        }
        return Result<EditorSceneDocument*>::Ok(sceneDoc);
    }

    [[nodiscard]] auto BuildSaveSceneDialogDesc(platform::Window& ownerWindow)
        -> Result<platform::NativeFileDialogDesc> {
        auto sceneDoc = ActiveSceneDocumentForDialog();
        if (sceneDoc.IsErr()) {
            return Result<platform::NativeFileDialogDesc>::Err(sceneDoc.GetError(),
                                                               std::string(sceneDoc.GetMessage()));
        }

        platform::NativeFileDialogDesc dialogDesc;
        dialogDesc.owner = &ownerWindow;
        dialogDesc.title = "Save Scene As";
        dialogDesc.filters.push_back(SceneFileFilter());
        dialogDesc.initialDirectory =
            SceneDialogInitialDirectory(*sceneDoc.Unwrap(), projectSession);
        dialogDesc.defaultFileName = SceneDialogDefaultFileName(*sceneDoc.Unwrap());
        return Result<platform::NativeFileDialogDesc>::Ok(std::move(dialogDesc));
    }

    [[nodiscard]] auto BuildOpenSceneDialogDesc(platform::Window& ownerWindow)
        -> Result<platform::NativeFileDialogDesc> {
        auto sceneDoc = ActiveSceneDocumentForDialog();
        if (sceneDoc.IsErr()) {
            return Result<platform::NativeFileDialogDesc>::Err(sceneDoc.GetError(),
                                                               std::string(sceneDoc.GetMessage()));
        }

        platform::NativeFileDialogDesc dialogDesc;
        dialogDesc.owner = &ownerWindow;
        dialogDesc.title = "Open Scene";
        dialogDesc.filters.push_back(SceneFileFilter());
        dialogDesc.initialDirectory =
            SceneDialogInitialDirectory(*sceneDoc.Unwrap(), projectSession);
        return Result<platform::NativeFileDialogDesc>::Ok(std::move(dialogDesc));
    }

    [[nodiscard]] auto SaveSceneAsWithDialog(platform::Window* ownerWindow)
        -> Result<SaveSceneDocumentStatus> {
        if (ownerWindow == nullptr) {
            return Result<SaveSceneDocumentStatus>::Err(ErrorCode::InvalidData,
                                                        "Save Scene As requires a platform window");
        }
        auto descResult = BuildSaveSceneDialogDesc(*ownerWindow);
        if (descResult.IsErr()) {
            return Result<SaveSceneDocumentStatus>::Err(descResult.GetError(),
                                                        std::string(descResult.GetMessage()));
        }
        auto selectedPath = platform::SaveFileDialog(descResult.Unwrap());
        if (selectedPath.IsErr()) {
            return Result<SaveSceneDocumentStatus>::Err(selectedPath.GetError(),
                                                        std::string(selectedPath.GetMessage()));
        }
        return MakeSceneDocumentController().SaveActiveSceneAs(selectedPath.Unwrap());
    }

    /// Save through the document controller. Unsaved documents enter the
    /// product SaveAs flow; cancel is observable and non-error.
    [[nodiscard]] auto SaveSceneNow(platform::Window* ownerWindow)
        -> Result<SaveSceneDocumentStatus> {
        auto saved = MakeSceneDocumentController().SaveActiveScene();
        if (saved.IsErr()) {
            return saved;
        }
        if (saved.Unwrap() == SaveSceneDocumentStatus::SaveAsRequired) {
            return SaveSceneAsWithDialog(ownerWindow);
        }
        return saved;
    }

    [[nodiscard]] auto OpenSceneWithDialog(platform::Window* ownerWindow,
                                           OpenSceneDirtyPolicy dirtyPolicy)
        -> Result<OpenSceneDocumentStatus> {
        if (ownerWindow == nullptr) {
            return Result<OpenSceneDocumentStatus>::Err(ErrorCode::InvalidData,
                                                        "Open Scene requires a platform window");
        }
        auto descResult = BuildOpenSceneDialogDesc(*ownerWindow);
        if (descResult.IsErr()) {
            return Result<OpenSceneDocumentStatus>::Err(descResult.GetError(),
                                                        std::string(descResult.GetMessage()));
        }
        auto selectedPath = platform::OpenFileDialog(descResult.Unwrap());
        if (selectedPath.IsErr()) {
            return Result<OpenSceneDocumentStatus>::Err(selectedPath.GetError(),
                                                        std::string(selectedPath.GetMessage()));
        }
        auto opened = MakeSceneDocumentController().OpenScene(selectedPath.Unwrap(), dirtyPolicy);
        if (opened.IsErr()) {
            return Result<OpenSceneDocumentStatus>::Err(opened.GetError(),
                                                        std::string(opened.GetMessage()));
        }
        return Result<OpenSceneDocumentStatus>::Ok(opened.Unwrap().status);
    }

    [[nodiscard]] auto RequestOpenScene(editor_framework::EditorCommandInvokeContext& ctx)
        -> Result<void> {
        if (HasUnsavedDocument()) {
            if (!pendingClose.has_value() && !pendingDocumentAction.has_value()) {
                pendingDocumentAction = EditorPendingDocumentActionState{
                    .kind = EditorPendingDocumentActionKind::OpenScene,
                    .requestedAtFrame = frameSerial,
                };
            }
            return Result<void>::Ok();
        }

        auto opened =
            OpenSceneWithDialog(ctx.services != nullptr ? ctx.services->ownerWindow : nullptr,
                                OpenSceneDirtyPolicy::RequireClean);
        if (opened.IsErr()) {
            return Result<void>::Err(opened.GetError(), std::string(opened.GetMessage()));
        }
        return Result<void>::Ok();
    }

    [[nodiscard]] auto HasUnsavedDocument() const noexcept -> bool {
        const auto* activeDoc = documentRegistry.GetActiveDocument();
        return activeDoc != nullptr && activeDoc->IsDirty();
    }

    void RecordPendingCloseError(std::string message) {
        if (pendingClose.has_value()) {
            pendingClose->errorMessage = std::move(message);
        }
    }

    void RecordPendingDocumentActionError(std::string message) {
        if (pendingDocumentAction.has_value()) {
            pendingDocumentAction->errorMessage = std::move(message);
        }
    }

    [[nodiscard]] auto RequestApplicationQuit(app::EngineContext& engine,
                                              std::string_view operation) -> Result<void> {
        if (engine.applicationControl == nullptr) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     std::string(operation) + ": application control is required");
        }
        engine.applicationControl->RequestQuit();
        return Result<void>::Ok();
    }

    [[nodiscard]] auto RequestClose(EditorCloseRequestSource source) -> Result<app::CloseDecision> {
        if (!HasUnsavedDocument()) {
            pendingClose.reset();
            return Result<app::CloseDecision>::Ok(app::CloseDecision::Proceed);
        }

        if (!pendingClose.has_value()) {
            pendingDocumentAction.reset();
            pendingClose = EditorPendingCloseState{
                .source = source,
                .requestedAtFrame = frameSerial,
            };
        }
        return Result<app::CloseDecision>::Ok(app::CloseDecision::Defer);
    }

    [[nodiscard]] auto CompletePendingClose(app::EngineContext& engine,
                                            EditorPendingCloseAction action) -> Result<void> {
        if (!pendingClose.has_value()) {
            return Result<void>::Err(ErrorCode::InvalidData, "No pending editor close request");
        }
        ScopedSceneWorldBorrow sceneWorldBorrow{editContext, engine.sceneWorld};

        switch (action) {
        case EditorPendingCloseAction::Cancel:
            pendingClose.reset();
            return Result<void>::Ok();

        case EditorPendingCloseAction::DiscardChanges: {
            auto quit = RequestApplicationQuit(engine, "DiscardChanges close");
            if (quit.IsErr()) {
                RecordPendingCloseError(std::string(quit.GetMessage()));
                return quit;
            }
            pendingClose.reset();
            return Result<void>::Ok();
        }

        case EditorPendingCloseAction::SaveAndClose: {
            auto saved = SaveSceneNow(engine.window);
            if (saved.IsErr()) {
                const std::string message =
                    "Save before close failed: " + std::string(saved.GetMessage());
                RecordPendingCloseError(message);
                return Result<void>::Err(saved.GetError(), message);
            }
            if (saved.Unwrap() == SaveSceneDocumentStatus::Cancelled) {
                RecordPendingCloseError({});
                return Result<void>::Ok();
            }
            auto quit = RequestApplicationQuit(engine, "SaveAndClose close");
            if (quit.IsErr()) {
                RecordPendingCloseError(std::string(quit.GetMessage()));
                return quit;
            }
            pendingClose.reset();
            return Result<void>::Ok();
        }
        }

        return Result<void>::Err(ErrorCode::InvalidData, "Unknown pending close action");
    }

    [[nodiscard]] auto CompletePendingDocumentAction(platform::Window* ownerWindow,
                                                     EditorDirtyDecisionAction action)
        -> Result<void> {
        if (!pendingDocumentAction.has_value()) {
            return Result<void>::Err(ErrorCode::InvalidData, "No pending editor document action");
        }

        switch (action) {
        case EditorDirtyDecisionAction::Cancel:
            pendingDocumentAction.reset();
            return Result<void>::Ok();

        case EditorDirtyDecisionAction::DiscardChanges: {
            auto opened = OpenSceneWithDialog(ownerWindow, OpenSceneDirtyPolicy::ReplaceDirty);
            if (opened.IsErr()) {
                RecordPendingDocumentActionError(std::string(opened.GetMessage()));
                return Result<void>::Err(opened.GetError(), std::string(opened.GetMessage()));
            }
            pendingDocumentAction.reset();
            return Result<void>::Ok();
        }

        case EditorDirtyDecisionAction::SaveAndContinue: {
            auto saved = SaveSceneNow(ownerWindow);
            if (saved.IsErr()) {
                const std::string message =
                    "Save before opening scene failed: " + std::string(saved.GetMessage());
                RecordPendingDocumentActionError(message);
                return Result<void>::Err(saved.GetError(), message);
            }
            if (saved.Unwrap() == SaveSceneDocumentStatus::Cancelled) {
                RecordPendingDocumentActionError({});
                return Result<void>::Ok();
            }

            auto opened = OpenSceneWithDialog(ownerWindow, OpenSceneDirtyPolicy::RequireClean);
            if (opened.IsErr()) {
                RecordPendingDocumentActionError(std::string(opened.GetMessage()));
                return Result<void>::Err(opened.GetError(), std::string(opened.GetMessage()));
            }
            pendingDocumentAction.reset();
            return Result<void>::Ok();
        }
        }

        return Result<void>::Err(ErrorCode::InvalidData, "Unknown pending document action");
    }

    [[nodiscard]] auto CompletePendingDirtyDecision(app::EngineContext& engine,
                                                    EditorDirtyDecisionAction action)
        -> Result<void> {
        if (pendingClose.has_value()) {
            switch (action) {
            case EditorDirtyDecisionAction::Cancel:
                return CompletePendingClose(engine, EditorPendingCloseAction::Cancel);
            case EditorDirtyDecisionAction::DiscardChanges:
                return CompletePendingClose(engine, EditorPendingCloseAction::DiscardChanges);
            case EditorDirtyDecisionAction::SaveAndContinue:
                return CompletePendingClose(engine, EditorPendingCloseAction::SaveAndClose);
            }
        }
        if (pendingDocumentAction.has_value()) {
            return CompletePendingDocumentAction(engine.window, action);
        }
        return Result<void>::Ok();
    }

    [[nodiscard]] auto UndoSceneEdit() -> Result<void> {
        if (editContext.sceneWorld == nullptr) {
            return Result<void>::Err(ErrorCode::InvalidData, "UndoSceneEdit: scene unavailable");
        }
        editor_documents::SceneCommandContext cmdCtx(*editContext.sceneWorld);
        return editContext.commandStack.Undo(cmdCtx);
    }

    [[nodiscard]] auto RedoSceneEdit() -> Result<void> {
        if (editContext.sceneWorld == nullptr) {
            return Result<void>::Err(ErrorCode::InvalidData, "RedoSceneEdit: scene unavailable");
        }
        editor_documents::SceneCommandContext cmdCtx(*editContext.sceneWorld);
        return editContext.commandStack.Redo(cmdCtx);
    }

    [[nodiscard]] auto RegisterBuiltinCommandsAndMenus() -> Result<void> {
        const auto registerCommand =
            [&](editor_framework::EditorCommandDesc desc,
                std::unique_ptr<editor_framework::IEditorCommandHandler> handler)
            -> Result<editor_framework::EditorCommandId> {
            return commandRegistry.Register(desc, std::move(handler));
        };

        auto openScene = registerCommand(
            editor_framework::EditorCommandDesc{.stableName = "duct.command.file.open_scene",
                                                .displayName = "Open Scene",
                                                .defaultActionName = ""},
            std::make_unique<LambdaCommandHandler>(
                [this](editor_framework::EditorCommandInvokeContext& ctx) -> Result<void> {
                    return RequestOpenScene(ctx);
                }));
        if (openScene.IsErr()) {
            return Result<void>::Err(openScene.GetError(), std::string(openScene.GetMessage()));
        }

        auto save = registerCommand(
            editor_framework::EditorCommandDesc{.stableName = "duct.command.file.save",
                                                .displayName = "Save",
                                                .defaultActionName = "duct.action.save"},
            std::make_unique<LambdaCommandHandler>(
                [this](editor_framework::EditorCommandInvokeContext& ctx) -> Result<void> {
                    auto saved =
                        SaveSceneNow(ctx.services != nullptr ? ctx.services->ownerWindow : nullptr);
                    if (saved.IsErr()) {
                        return Result<void>::Err(saved.GetError(), std::string(saved.GetMessage()));
                    }
                    return Result<void>::Ok();
                }));
        if (save.IsErr()) {
            return Result<void>::Err(save.GetError(), std::string(save.GetMessage()));
        }

        auto saveAs = registerCommand(
            editor_framework::EditorCommandDesc{.stableName = "duct.command.file.save_as",
                                                .displayName = "Save As",
                                                .defaultActionName = ""},
            std::make_unique<LambdaCommandHandler>(
                [this](editor_framework::EditorCommandInvokeContext& ctx) -> Result<void> {
                    auto saved = SaveSceneAsWithDialog(
                        ctx.services != nullptr ? ctx.services->ownerWindow : nullptr);
                    if (saved.IsErr()) {
                        return Result<void>::Err(saved.GetError(), std::string(saved.GetMessage()));
                    }
                    return Result<void>::Ok();
                }));
        if (saveAs.IsErr()) {
            return Result<void>::Err(saveAs.GetError(), std::string(saveAs.GetMessage()));
        }

        auto undo = registerCommand(
            editor_framework::EditorCommandDesc{.stableName = "duct.command.edit.undo",
                                                .displayName = "Undo",
                                                .defaultActionName = "duct.action.undo"},
            std::make_unique<LambdaCommandHandler>(
                [this](editor_framework::EditorCommandInvokeContext&) { return UndoSceneEdit(); }));
        if (undo.IsErr()) {
            return Result<void>::Err(undo.GetError(), std::string(undo.GetMessage()));
        }

        auto redo = registerCommand(
            editor_framework::EditorCommandDesc{.stableName = "duct.command.edit.redo",
                                                .displayName = "Redo",
                                                .defaultActionName = "duct.action.redo"},
            std::make_unique<LambdaCommandHandler>(
                [this](editor_framework::EditorCommandInvokeContext&) { return RedoSceneEdit(); }));
        if (redo.IsErr()) {
            return Result<void>::Err(redo.GetError(), std::string(redo.GetMessage()));
        }

        auto resetLayout = registerCommand(
            editor_framework::EditorCommandDesc{.stableName = "duct.command.view.reset_layout",
                                                .displayName = "Reset Layout",
                                                .defaultActionName = ""},
            std::make_unique<LambdaCommandHandler>(
                [this](editor_framework::EditorCommandInvokeContext&) {
                    return layoutManager.ResetToBuiltInDefault();
                }));
        if (resetLayout.IsErr()) {
            return Result<void>::Err(resetLayout.GetError(), std::string(resetLayout.GetMessage()));
        }

        const auto registerToolCommand =
            [&](std::string_view stableName, std::string_view displayName,
                std::string_view actionName,
                std::string_view toolName) -> Result<editor_framework::EditorCommandId> {
            return registerCommand(
                editor_framework::EditorCommandDesc{.stableName = stableName,
                                                    .displayName = displayName,
                                                    .defaultActionName = actionName},
                std::make_unique<LambdaCommandHandler>(
                    [this,
                     tool = std::string(toolName)](editor_framework::EditorCommandInvokeContext&) {
                        return toolManager.Activate(tool);
                    }));
        };

        auto select = registerToolCommand("duct.command.tool.select", "Select",
                                          "duct.action.tool.select", "select");
        if (select.IsErr()) {
            return Result<void>::Err(select.GetError(), std::string(select.GetMessage()));
        }
        auto translate = registerToolCommand("duct.command.tool.translate", "Translate",
                                             "duct.action.tool.translate", "translate");
        if (translate.IsErr()) {
            return Result<void>::Err(translate.GetError(), std::string(translate.GetMessage()));
        }
        auto rotate = registerToolCommand("duct.command.tool.rotate", "Rotate",
                                          "duct.action.tool.rotate", "rotate");
        if (rotate.IsErr()) {
            return Result<void>::Err(rotate.GetError(), std::string(rotate.GetMessage()));
        }
        auto scale = registerToolCommand("duct.command.tool.scale", "Scale",
                                         "duct.action.tool.scale", "scale");
        if (scale.IsErr()) {
            return Result<void>::Err(scale.GetError(), std::string(scale.GetMessage()));
        }

        if (auto result = menuRegistry.RegisterMenuItem(
                editor_framework::EditorMenuItemDesc{.command = openScene.Unwrap(),
                                                     .path = "File/Open Scene",
                                                     .label = "Open Scene",
                                                     .shortcut = "",
                                                     .order = 5});
            result.IsErr()) {
            return result;
        }
        if (auto result = menuRegistry.RegisterMenuItem(
                editor_framework::EditorMenuItemDesc{.command = save.Unwrap(),
                                                     .path = "File/Save",
                                                     .label = "Save",
                                                     .shortcut = "Ctrl+S",
                                                     .order = 10});
            result.IsErr()) {
            return result;
        }
        if (auto result = menuRegistry.RegisterMenuItem(
                editor_framework::EditorMenuItemDesc{.command = saveAs.Unwrap(),
                                                     .path = "File/Save As",
                                                     .label = "Save As",
                                                     .shortcut = "",
                                                     .order = 20});
            result.IsErr()) {
            return result;
        }
        if (auto result = menuRegistry.RegisterMenuItem(
                editor_framework::EditorMenuItemDesc{.command = undo.Unwrap(),
                                                     .path = "Edit/Undo",
                                                     .label = "Undo",
                                                     .shortcut = "Ctrl+Z",
                                                     .order = 10});
            result.IsErr()) {
            return result;
        }
        if (auto result = menuRegistry.RegisterMenuItem(
                editor_framework::EditorMenuItemDesc{.command = redo.Unwrap(),
                                                     .path = "Edit/Redo",
                                                     .label = "Redo",
                                                     .shortcut = "Ctrl+Y",
                                                     .order = 20});
            result.IsErr()) {
            return result;
        }
        if (auto result = menuRegistry.RegisterMenuItem(
                editor_framework::EditorMenuItemDesc{.command = resetLayout.Unwrap(),
                                                     .path = "View/Reset Layout",
                                                     .label = "Reset Layout",
                                                     .shortcut = "",
                                                     .order = 10});
            result.IsErr()) {
            return result;
        }
        if (auto result = menuRegistry.RegisterMenuItem(
                editor_framework::EditorMenuItemDesc{.command = select.Unwrap(),
                                                     .path = "Tools/Select",
                                                     .label = "Select",
                                                     .shortcut = "Q",
                                                     .order = 10});
            result.IsErr()) {
            return result;
        }
        if (auto result = menuRegistry.RegisterMenuItem(
                editor_framework::EditorMenuItemDesc{.command = translate.Unwrap(),
                                                     .path = "Tools/Translate",
                                                     .label = "Translate",
                                                     .shortcut = "W",
                                                     .order = 20});
            result.IsErr()) {
            return result;
        }
        if (auto result = menuRegistry.RegisterMenuItem(
                editor_framework::EditorMenuItemDesc{.command = rotate.Unwrap(),
                                                     .path = "Tools/Rotate",
                                                     .label = "Rotate",
                                                     .shortcut = "E",
                                                     .order = 30});
            result.IsErr()) {
            return result;
        }
        return menuRegistry.RegisterMenuItem(
            editor_framework::EditorMenuItemDesc{.command = scale.Unwrap(),
                                                 .path = "Tools/Scale",
                                                 .label = "Scale",
                                                 .shortcut = "R",
                                                 .order = 40});
    }

    [[nodiscard]] auto RegisterPanels() -> Result<void> {
        auto viewport = std::make_unique<editor_framework::ViewportPanel>();
        viewportPanel = viewport.get();
        if (auto result = panelRegistry.Register(std::move(viewport)); result.IsErr()) {
            return Result<void>::Err(result.GetError(),
                                     "EditorWorkbench panels: " + std::string(result.GetMessage()));
        }
        if (auto result = panelRegistry.Register(std::make_unique<HierarchyPanel>());
            result.IsErr()) {
            return Result<void>::Err(result.GetError(),
                                     "EditorWorkbench panels: " + std::string(result.GetMessage()));
        }
        if (auto result = panelRegistry.Register(std::make_unique<InspectorPanel>());
            result.IsErr()) {
            return Result<void>::Err(result.GetError(),
                                     "EditorWorkbench panels: " + std::string(result.GetMessage()));
        }
        if (auto result = panelRegistry.Register(std::make_unique<ProjectPanel>());
            result.IsErr()) {
            return Result<void>::Err(result.GetError(),
                                     "EditorWorkbench panels: " + std::string(result.GetMessage()));
        }

        return Result<void>::Ok();
    }

    [[nodiscard]] auto CanSaveSceneNow() const noexcept -> bool {
        const auto* activeDoc = documentRegistry.GetActiveDocument();
        return activeDoc != nullptr && activeDoc->IsDirty();
    }

    [[nodiscard]] auto ExecuteCommandByName(std::string_view stableName, app::EngineContext& engine)
        -> Result<void> {
        auto id = commandRegistry.Find(stableName);
        if (id.IsErr()) {
            return Result<void>::Err(id.GetError(), std::string(id.GetMessage()));
        }
        auto servicesResult = BuildServices(engine.window);
        if (servicesResult.IsErr()) {
            return Result<void>::Err(servicesResult.GetError(),
                                     std::string(servicesResult.GetMessage()));
        }
        auto services = servicesResult.Unwrap();
        editor_framework::EditorCommandInvokeContext invokeCtx{.services = &services};
        return commandRegistry.Execute(id.Unwrap(), invokeCtx);
    }
};

EditorWorkbench::EditorWorkbench() noexcept = default;
EditorWorkbench::~EditorWorkbench() = default;
EditorWorkbench::EditorWorkbench(EditorWorkbench&&) noexcept = default;
auto EditorWorkbench::operator=(EditorWorkbench&&) noexcept -> EditorWorkbench& = default;

auto EditorWorkbench::Initialize(app::EngineContext& engine, const EditorWorkbenchDesc& desc)
    -> Result<void> {
    if (impl_ && impl_->initialized) {
        return Result<void>::Err(ErrorCode::InvalidData, "EditorWorkbench already initialized");
    }
    if (engine.sceneWorld == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorWorkbench Initialize: SceneWorld is required");
    }

    auto next = std::make_unique<Impl>();
    next->desc = desc;

    auto reflectionResult = editor_framework::EditorReflectionContext::Create();
    if (reflectionResult.IsErr()) {
        return Result<void>::Err(reflectionResult.GetError(),
                                 "EditorWorkbench reflection: " +
                                     std::string(reflectionResult.GetMessage()));
    }
    next->reflection.emplace(std::move(reflectionResult).Unwrap());
    next->sceneSerializer.emplace(next->reflection->Types());

    auto openResult = OpenEditorStartupScene(engine, *next->sceneSerializer, next->binding);
    if (openResult.IsErr()) {
        return Result<void>::Err(openResult.GetError(), "EditorWorkbench open scene: " +
                                                            std::string(openResult.GetMessage()));
    }

    // Build project session from the engine context project.
    if (engine.project != nullptr) {
        next->projectSession.project = *engine.project; // copy the Project value

        auto recommendedLayout = ResolveEditorProjectRecommendedLayoutPath(*engine.project);
        if (recommendedLayout.IsErr()) {
            return Result<void>::Err(recommendedLayout.GetError(),
                                     "EditorWorkbench layout project path: " +
                                         std::string(recommendedLayout.GetMessage()));
        }
        next->projectRecommendedLayoutPath = std::move(recommendedLayout).Unwrap();

        if (auto userProjectConfig = ResolveEditorUserProjectConfigDir(engine.project->id);
            userProjectConfig.IsOk()) {
            next->projectSession.userProjectConfigDir = std::move(userProjectConfig).Unwrap();
            next->projectSession.userLayoutPath =
                next->projectSession.userProjectConfigDir / "layout.ini";
            next->projectSession.userKeymapPath =
                next->projectSession.userProjectConfigDir / "keymap.json";
        } else {
            DUCT_LOG_INFO(kLogCategory,
                          "No user-config path for project editor layout/keymap (%s) - "
                          "using project/global/default layout sources only",
                          std::string(userProjectConfig.GetMessage()).c_str());
        }
    }

    if (auto globalLayout = ResolveEditorGlobalLayoutPath(); globalLayout.IsOk()) {
        next->globalLayoutPath = std::move(globalLayout).Unwrap();
    } else {
        DUCT_LOG_INFO(kLogCategory,
                      "No user-config path for global editor layout (%s) - using project/default "
                      "layout sources only",
                      std::string(globalLayout.GetMessage()).c_str());
    }

    EditorSceneDocumentSource sceneSource =
        EditorSceneDocumentSource::Unsaved("Untitled.ductscene");
    std::optional<std::filesystem::path> projectContentRoot;
    bool requiresInitialSave = true;
    if (engine.project != nullptr) {
        if (next->binding.scenePath.empty()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "EditorWorkbench scene document: project scene path is empty");
        }
        sceneSource = EditorSceneDocumentSource::ProjectSceneFile(next->binding.scenePath,
                                                                  engine.project->defaultScene);
        projectContentRoot = engine.project->contentRoot;
        requiresInitialSave = next->binding.requiresInitialSave;
    }

    const std::uint64_t transientHandle = sceneSource.kind == EditorSceneDocumentSourceKind::Unsaved
                                              ? next->nextTransientDocumentHandle++
                                              : 0;
    auto docResult = EditorSceneDocument::Create(
        std::move(sceneSource), *engine.sceneWorld, *next->sceneSerializer,
        next->editContext.commandStack, std::move(projectContentRoot), transientHandle,
        requiresInitialSave);
    if (docResult.IsErr()) {
        return Result<void>::Err(docResult.GetError(), "EditorWorkbench scene document: " +
                                                           std::string(docResult.GetMessage()));
    }

    auto regResult = next->documentRegistry.Register(std::move(docResult).Unwrap());
    if (regResult.IsErr()) {
        return Result<void>::Err(regResult.GetError(), "EditorWorkbench register document: " +
                                                           std::string(regResult.GetMessage()));
    }
    next->documentRegistry.SetActiveDocument(regResult.Unwrap());

    // Build input action/binding registries, register built-ins, and pre-resolve
    // the action IDs consumed by navigation and tools.
    next->bindingRegistry.emplace(next->actionRegistry);
    auto builtinResult = editor_framework::RegisterBuiltinActionsAndBindings(
        next->actionRegistry, *next->bindingRegistry);
    if (builtinResult.IsErr()) {
        return Result<void>::Err(builtinResult.GetError(),
                                 "EditorWorkbench builtin actions: " +
                                     std::string(builtinResult.GetMessage()));
    }
    next->inputSystem.emplace(next->actionRegistry, *next->bindingRegistry);

    auto navIdsResult = editor_framework::ResolveViewportNavIds(next->actionRegistry);
    if (navIdsResult.IsErr()) {
        return Result<void>::Err(navIdsResult.GetError(),
                                 "EditorWorkbench viewport nav ids: " +
                                     std::string(navIdsResult.GetMessage()));
    }
    next->navIds = navIdsResult.Unwrap();

    auto toolIdsResult = ResolveToolActionIds(next->actionRegistry);
    if (toolIdsResult.IsErr()) {
        return Result<void>::Err(toolIdsResult.GetError(),
                                 "EditorWorkbench tool action ids: " +
                                     std::string(toolIdsResult.GetMessage()));
    }
    next->toolManager.SetToolActionIds(toolIdsResult.Unwrap());
    if (auto toolsResult = RegisterDefaultTools(next->toolManager); toolsResult.IsErr()) {
        return Result<void>::Err(toolsResult.GetError(),
                                 "EditorWorkbench tools: " + std::string(toolsResult.GetMessage()));
    }
    if (auto commandsResult = next->RegisterBuiltinCommandsAndMenus(); commandsResult.IsErr()) {
        return Result<void>::Err(commandsResult.GetError(),
                                 "EditorWorkbench commands: " +
                                     std::string(commandsResult.GetMessage()));
    }
    if (auto panelResult = next->RegisterPanels(); panelResult.IsErr()) {
        return panelResult;
    }

    // Load persisted camera tuning. Missing file → defaults (no error). A
    // corrupted file is non-fatal: log and keep struct defaults so the editor
    // still starts. The resolved path is also the save target for wheel-adjust.
    if (auto pathResult = ResolveEditorSettingsPath(); pathResult.IsOk()) {
        next->settingsPath = std::move(pathResult).Unwrap();
        next->settingsPathValid = true;
        if (auto loaded = editor_framework::LoadEditorSettings(next->settingsPath); loaded.IsOk()) {
            next->editorSettings = std::move(loaded).Unwrap();
            next->cameraTuning = next->editorSettings.viewportCamera;
        } else {
            DUCT_LOG_WARN(kLogCategory,
                          "editor_settings.toml load failed (%s) - using default editor settings",
                          std::string(loaded.GetMessage()).c_str());
        }
    } else {
        DUCT_LOG_INFO(kLogCategory,
                      "No user-config path for editor_settings.toml (%s) — tuning not persisted",
                      std::string(pathResult.GetMessage()).c_str());
    }
    editor::ClampCameraTuning(next->cameraTuning);

    if (engine.window != nullptr) {
        auto chrome =
            next->chromeController.Initialize(*engine.window, next->editorSettings.window);
        if (chrome.IsErr()) {
            return Result<void>::Err(chrome.GetError(),
                                     "EditorWorkbench chrome: " + std::string(chrome.GetMessage()));
        }
    } else {
        DUCT_LOG_INFO(kLogCategory,
                      "EditorWorkbench initialized without platform window; chrome controller is "
                      "disabled for this harness");
    }

    auto services = next->BuildServices(engine.window);
    if (services.IsErr()) {
        return Result<void>::Err(services.GetError(), std::string(services.GetMessage()));
    }
    auto serviceResult = ValidateRequiredServices(services.Unwrap());
    if (serviceResult.IsErr()) {
        return serviceResult;
    }

    next->initialized = true;
    impl_ = std::move(next);
    DUCT_LOG_INFO(kLogCategory, "editor workbench initialized");
    return Result<void>::Ok();
}

auto EditorWorkbench::LoadLayoutIfNeeded() -> Result<void> {
    if (!impl_ || !impl_->initialized) {
        return Result<void>::Err(ErrorCode::InvalidData, "EditorWorkbench is not initialized");
    }
    return impl_->LoadLayoutIfNeeded();
}

auto EditorWorkbench::BeginEditorFrame(app::EngineContext& engine, const EditorFrameDesc& frame)
    -> Result<void> {
    if (!impl_ || !impl_->initialized) {
        return Result<void>::Err(ErrorCode::InvalidData, "EditorWorkbench is not initialized");
    }
    if (engine.sceneWorld == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorWorkbench BeginEditorFrame: SceneWorld is required");
    }
    if (frame.scenePreview == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorWorkbench BeginEditorFrame: scene preview is required");
    }

    auto services = impl_->BuildServices(engine.window);
    if (services.IsErr()) {
        return Result<void>::Err(services.GetError(), std::string(services.GetMessage()));
    }
    auto servicesResult = ValidateRequiredServices(services.Unwrap());
    if (servicesResult.IsErr()) {
        return servicesResult;
    }

    auto themeResult = impl_->InitializeUiRuntimeIfNeeded(frame);
    if (themeResult.IsErr()) {
        return themeResult;
    }

    ++impl_->frameSerial;
    impl_->frameActionStates.clear();
    impl_->frameDeltaSeconds = frame.deltaSeconds > 0.0F ? frame.deltaSeconds : 1.0F / 60.0F;
    if (frame.input != nullptr) {
        if (auto navResult = impl_->TickViewportNavigation(*frame.input, impl_->frameDeltaSeconds,
                                                           engine.window);
            navResult.IsErr()) {
            return navResult;
        }
    }

    impl_->editContext.sceneWorld = engine.sceneWorld;
    return impl_->SubmitSceneCameraView(*frame.scenePreview);
}

auto EditorWorkbench::Draw(app::EngineContext& engine, EditorDrawContext& drawContext)
    -> Result<void> {
    if (!impl_ || !impl_->initialized) {
        return Result<void>::Err(ErrorCode::InvalidData, "EditorWorkbench is not initialized");
    }
    if (engine.sceneWorld == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorWorkbench Draw: SceneWorld is required");
    }
    if (drawContext.scenePreview == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorWorkbench Draw: scene preview is required");
    }

    auto services = impl_->BuildServices(engine.window);
    if (services.IsErr()) {
        return Result<void>::Err(services.GetError(), std::string(services.GetMessage()));
    }
    auto servicesResult = ValidateRequiredServices(services.Unwrap());
    if (servicesResult.IsErr()) {
        return servicesResult;
    }
    auto servicesValue = services.Unwrap();

    // FOV viewport slider (spec §2.3): direct UI setter on the camera FOV,
    // clamped to [20°, 90°]. Adjusted ONLY here — never via the mouse wheel
    // or the action map. Drawn as a small overlay inside the viewport.
    auto fovOverlay = [this]() {
        float fovDegrees = duct::math::RadiansToDegrees(impl_->viewportCamera.verticalFovRadians);
        ImGui::SetNextItemWidth(140.0F);
        if (ImGui::SliderFloat("FOV", &fovDegrees, 20.0F, 90.0F, "%.0f deg")) {
            fovDegrees = duct::math::Clamp(fovDegrees, 20.0F, 90.0F);
            impl_->viewportCamera.verticalFovRadians = duct::math::DegreesToRadians(fovDegrees);
            ClampCameraState(impl_->viewportCamera);
        }
    };

    editor_framework::EditorShellDrawDesc shellDesc{
        .services = &servicesValue,
        .viewportTextureRaw = drawContext.viewportTexture.Raw(),
        .viewportTextureAvailable = drawContext.viewportTextureAvailable,
        .viewportOverlayDraw = fovOverlay,
    };
    auto drawResult = impl_->shell.Draw(std::move(shellDesc));
    if (drawResult.IsErr()) {
        return drawResult;
    }

    auto pendingSurface = DrawEditorPendingCloseSurface(EditorPendingCloseSurfaceDesc{
        .pendingClose = impl_->pendingClose.has_value() ? &*impl_->pendingClose : nullptr,
        .pendingDocumentAction =
            impl_->pendingDocumentAction.has_value() ? &*impl_->pendingDocumentAction : nullptr,
    });
    if (pendingSurface.IsErr()) {
        return Result<void>::Err(pendingSurface.GetError(),
                                 std::string(pendingSurface.GetMessage()));
    }
    const auto surfaceResult = pendingSurface.Unwrap();
    if (surfaceResult.action.has_value()) {
        auto completed = impl_->CompletePendingDirtyDecision(engine, *surfaceResult.action);
        if (completed.IsErr()) {
            DUCT_LOG_WARN(kLogCategory, "Pending dirty decision failed: %s",
                          std::string(completed.GetMessage()).c_str());
        }
    }

    auto chromeResult = impl_->DrawCustomChrome(engine);
    if (chromeResult.IsErr()) {
        return chromeResult;
    }

    auto sizeResult = impl_->ApplyObservedViewportSize(*drawContext.scenePreview);
    if (sizeResult.IsErr()) {
        return sizeResult;
    }

    auto toolsResult = impl_->TickViewportTools(impl_->frameDeltaSeconds);
    if (toolsResult.IsErr()) {
        return toolsResult;
    }

    return Result<void>::Ok();
}

auto EditorWorkbench::EndEditorFrame(app::EngineContext& /*engine*/) -> Result<void> {
    if (!impl_ || !impl_->initialized) {
        return Result<void>::Err(ErrorCode::InvalidData, "EditorWorkbench is not initialized");
    }
    impl_->editContext.sceneWorld = nullptr;
    return Result<void>::Ok();
}

auto EditorWorkbench::HandleEvent(app::EngineContext& engine, const platform::Event& event)
    -> Result<app::EventRouteResult> {
    using ET = platform::EventType;
    using ER = app::EventRouteResult;

    if (!impl_ || !impl_->initialized || !impl_->inputCapture.imguiInitialized) {
        return Result<ER>::Ok(ER::PassThrough);
    }
    ScopedSceneWorldBorrow sceneWorldBorrow{impl_->editContext, engine.sceneWorld};

    switch (event.type) {
    case ET::Quit:
    case ET::WindowClose:
    case ET::WindowFramebufferResize:
        return Result<ER>::Ok(ER::PassThrough);
    default:
        break;
    }

    switch (event.type) {
    case ET::MouseMove:
    case ET::MouseButtonDown:
    case ET::MouseButtonUp:
    case ET::MouseWheel:
        if (impl_->inputCapture.wantCaptureMouse) {
            return Result<ER>::Ok(ER::Consumed);
        }
        if (impl_->viewportPanel != nullptr && impl_->viewportPanel->MouseInside()) {
            return Result<ER>::Ok(ER::PassThrough);
        }
        return Result<ER>::Ok(ER::PassThrough);

    case ET::KeyDown:
    case ET::KeyUp:
    case ET::TextInput:
        switch (const auto shortcut = ResolveEditorShortcut(
                    event, impl_->inputCapture.wantCaptureKeyboard, impl_->CanSaveSceneNow(),
                    impl_->editContext.commandStack.CanUndo(),
                    impl_->editContext.commandStack.CanRedo());
                shortcut.action) {
        case EditorShortcutAction::Save:
            if (auto saved = impl_->ExecuteCommandByName("duct.command.file.save", engine);
                saved.IsErr()) {
                return Result<ER>::Err(saved.GetError(), std::string(saved.GetMessage()));
            }
            return Result<ER>::Ok(ER::Consumed);
        case EditorShortcutAction::Undo:
            if (auto undone = impl_->ExecuteCommandByName("duct.command.edit.undo", engine);
                undone.IsErr()) {
                return Result<ER>::Err(undone.GetError(), std::string(undone.GetMessage()));
            }
            return Result<ER>::Ok(ER::Consumed);
        case EditorShortcutAction::Redo:
            if (auto redone = impl_->ExecuteCommandByName("duct.command.edit.redo", engine);
                redone.IsErr()) {
                return Result<ER>::Err(redone.GetError(), std::string(redone.GetMessage()));
            }
            return Result<ER>::Ok(ER::Consumed);
        case EditorShortcutAction::None:
            return Result<ER>::Ok(shortcut.route);
        }

    default:
        return Result<ER>::Ok(ER::PassThrough);
    }
}

auto EditorWorkbench::OnCloseRequested(app::EngineContext& /*engine*/)
    -> Result<app::CloseDecision> {
    if (!impl_ || !impl_->initialized) {
        return Result<app::CloseDecision>::Err(ErrorCode::InvalidData,
                                               "EditorWorkbench is not initialized");
    }
    return impl_->RequestClose(EditorCloseRequestSource::PlatformClose);
}

auto EditorWorkbench::CompletePendingClose(app::EngineContext& engine,
                                           EditorPendingCloseAction action) -> Result<void> {
    if (!impl_ || !impl_->initialized) {
        return Result<void>::Err(ErrorCode::InvalidData, "EditorWorkbench is not initialized");
    }
    return impl_->CompletePendingClose(engine, action);
}

auto EditorWorkbench::PendingClose() const noexcept
    -> const std::optional<EditorPendingCloseState>& {
    static const std::optional<EditorPendingCloseState> kNoPendingClose;
    if (!impl_) {
        return kNoPendingClose;
    }
    return impl_->pendingClose;
}

auto EditorWorkbench::PendingDocumentAction() const noexcept
    -> const std::optional<EditorPendingDocumentActionState>& {
    static const std::optional<EditorPendingDocumentActionState> kNoPendingDocumentAction;
    if (!impl_) {
        return kNoPendingDocumentAction;
    }
    return impl_->pendingDocumentAction;
}

void EditorWorkbench::Shutdown(app::EngineContext& engine) noexcept {
    if (!impl_) {
        return;
    }
    impl_->PersistEditorSettings(engine.window);
    if (impl_->toolManager.Transaction().IsActive()) {
        if (auto cancel = impl_->toolManager.Transaction().Cancel(); cancel.IsErr()) {
            DUCT_LOG_ERROR(kLogCategory, "Failed to cancel active editor transaction: %s",
                           std::string(cancel.GetMessage()).c_str());
        }
    }
    impl_->editContext.sceneWorld = nullptr;
    // Tear down input borrowers before the registries they point at.
    impl_->inputSystem.reset();
    impl_->bindingRegistry.reset();
    impl_->reflection.reset();
    impl_->sceneSerializer.reset();
    impl_->initialized = false;
    impl_.reset();
    DUCT_LOG_INFO(kLogCategory, "editor workbench shut down");
}

void EditorWorkbench::SetInputCaptureState(EditorInputCaptureState state) noexcept {
    if (!impl_) {
        return;
    }
    impl_->inputCapture = state;
}

auto EditorWorkbench::Services() -> Result<editor_framework::EditorServices> {
    if (!impl_) {
        return Result<editor_framework::EditorServices>::Err(ErrorCode::InvalidData,
                                                             "EditorWorkbench is not initialized");
    }
    return impl_->BuildServices();
}

auto EditorWorkbench::BuildAnalyticGridOverlayConfig() const
    -> Result<render_overlays::AnalyticGridOverlayConfig> {
    if (!impl_ || !impl_->initialized) {
        return Result<render_overlays::AnalyticGridOverlayConfig>::Err(
            ErrorCode::InvalidData, "EditorWorkbench is not initialized");
    }

    auto config = impl_->gridConfig;
    auto minor =
        ResolveThemeColor(impl_->uiRuntime.ThemeStore(), imgui_theme::EditorColorRole::GridMinor,
                          "analytic grid minor color");
    if (minor.IsErr()) {
        return Result<render_overlays::AnalyticGridOverlayConfig>::Err(
            minor.GetError(), std::string(minor.GetMessage()));
    }
    auto major =
        ResolveThemeColor(impl_->uiRuntime.ThemeStore(), imgui_theme::EditorColorRole::GridMajor,
                          "analytic grid major color");
    if (major.IsErr()) {
        return Result<render_overlays::AnalyticGridOverlayConfig>::Err(
            major.GetError(), std::string(major.GetMessage()));
    }
    auto axisX =
        ResolveThemeColor(impl_->uiRuntime.ThemeStore(), imgui_theme::EditorColorRole::GizmoX,
                          "analytic grid X axis color");
    if (axisX.IsErr()) {
        return Result<render_overlays::AnalyticGridOverlayConfig>::Err(
            axisX.GetError(), std::string(axisX.GetMessage()));
    }
    auto axisZ =
        ResolveThemeColor(impl_->uiRuntime.ThemeStore(), imgui_theme::EditorColorRole::GizmoZ,
                          "analytic grid Z axis color");
    if (axisZ.IsErr()) {
        return Result<render_overlays::AnalyticGridOverlayConfig>::Err(
            axisZ.GetError(), std::string(axisZ.GetMessage()));
    }

    config.minorColor = render_overlays::ToAnalyticGridOverlayColor(minor.Unwrap());
    config.majorColor = render_overlays::ToAnalyticGridOverlayColor(major.Unwrap());
    config.axisXColor = render_overlays::ToAnalyticGridOverlayColor(axisX.Unwrap());
    config.axisZColor = render_overlays::ToAnalyticGridOverlayColor(axisZ.Unwrap());
    auto validation = render_overlays::ValidateAnalyticGridOverlayConfig(config);
    if (validation.IsErr()) {
        return Result<render_overlays::AnalyticGridOverlayConfig>::Err(
            validation.GetError(), std::string(validation.GetMessage()));
    }
    return Result<render_overlays::AnalyticGridOverlayConfig>::Ok(config);
}

} // namespace duct::editor
