#include "project_manager_render_path.h"

#include "editor-app/app/manager/project_manager/preview/project_manager_mock_data_source.h"
#include "editor-app/app/manager/project_manager/preview/project_manager_preview_scenarios.h"
#include "editor-app/app/render/editor_product_ui_host.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/dgui/dgui_frame.h"
#include "engine/ui/editor_framework/editor_chrome_controller.h"
#include "engine/ui/editor_surfaces/project_manager_surface.h"
#include "engine/ui/editor_surfaces/project_manager_visual_preview_layout.h"
#include "engine/ui/editor_surfaces/project_manager_visual_preview_surface.h"
#include "engine/ui/editor_widgets/duct_window_chrome.h"
#include "project_manager_dialogs.h"
#include "project_manager_surface_adapter.h"

#include "engine/application/engine_context.h"
#include "engine/application/render_frame_resource_binding.h"
#include "engine/application/rhi_frame_retirement_waiter.h"
#include "engine/core/error/error_code.h"
#include "engine/core/identity/project_id.h"
#include "engine/core/io/vfs.h"
#include "engine/core/log/log.h"
#include "engine/platform/event.h"
#include "engine/platform/file_manager.h"
#include "engine/platform/window.h"
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/render_core/render_frame_lifecycle.h"
#include "engine/rendering/render_core/render_setup.h"
#include "engine/rendering/rhi/rhi_command_list.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_rendering.h"
#include "engine/rendering/rhi/rhi_swapchain.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace duct::editor {

namespace {

constexpr log::Category kLogCategory{"ProjectManager"};
constexpr std::size_t kPathBufferSize = 1024;
constexpr std::size_t kNameBufferSize = 128;
constexpr render::OwnerThreadToken kProjectManagerRenderOwner{1};
constexpr std::uint32_t kProjectManagerFramesInFlight = 2;

[[nodiscard]] auto DefaultManagerChromeMode() noexcept -> platform::WindowChromeMode {
#if defined(DUCT_PLATFORM_WINDOWS)
    return platform::WindowChromeMode::CustomEditorChrome;
#else
    return platform::WindowChromeMode::NativeDecorated;
#endif
}

[[nodiscard]] auto ValidateManagerContext(const app::EngineContext& context) -> Result<void> {
    if (context.window == nullptr || context.vfs == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ProjectManager requires window and VFS services");
    }
    return app::ValidateRenderDeviceContext(context);
}

[[nodiscard]] auto ProjectManagerCapabilities() -> std::vector<render::RenderCapability> {
    return {
        render::RenderCapability::SwapchainOutput,
        render::RenderCapability::FrameGraphBuild,
    };
}

[[nodiscard]] auto BuildProjectManagerOutputSet(app::EngineContext& engine)
    -> Result<render::RenderOutputSetDesc> {
    if (engine.rhiDevice == nullptr) {
        return Result<render::RenderOutputSetDesc>::Err(
            ErrorCode::InvalidData, "ProjectManager setup requires an RHI device");
    }
    auto swapchainResult = engine.rhiDevice->GetSwapchain();
    if (swapchainResult.IsErr()) {
        return Result<render::RenderOutputSetDesc>::Err(
            swapchainResult.GetError(),
            "ProjectManager swapchain query failed: " + std::string(swapchainResult.GetMessage()));
    }
    const auto& swapchain = swapchainResult.Unwrap().get();
    render::RenderOutputSetDesc outputSet;
    outputSet.outputs.push_back(render::RenderOutputDesc{
        .outputId = render::RenderOutputId{"project_manager.swapchain"},
        .surfaceId = render::RenderSurfaceId{"application.window.swapchain"},
        .kind = render::RenderOutputKind::Swapchain,
        .format = swapchain.GetFormat(),
        .extent =
            render::RenderExtent2D{
                .width = swapchain.GetWidth(),
                .height = swapchain.GetHeight(),
            },
        .extentPolicy = render::RenderViewportExtentPolicy::SameFrameLayoutResolved,
    });
    return Result<render::RenderOutputSetDesc>::Ok(std::move(outputSet));
}

[[nodiscard]] auto BuildProjectManagerSetupDesc(app::EngineContext& engine)
    -> Result<render::RenderSetupDesc> {
    auto outputSetResult = BuildProjectManagerOutputSet(engine);
    if (outputSetResult.IsErr()) {
        return Result<render::RenderSetupDesc>::Err(outputSetResult.GetError(),
                                                    std::string(outputSetResult.GetMessage()));
    }
    render::RenderSetupDesc desc;
    desc.pipelineId = render::RenderPipelineId{"duct.editor.project_manager"};
    desc.outputSet = std::move(outputSetResult).Unwrap();
    desc.capabilityRequest.required = {
        render::RenderCapability::SwapchainOutput,
        render::RenderCapability::FrameGraphBuild,
    };
    desc.framesInFlight = render::FramesInFlightConfig{
        .maxFramesInFlight = kProjectManagerFramesInFlight, .cpuSubmitLead = 1};
    desc.backPressurePolicy = render::FrameBackPressurePolicy::WaitForRetirement;
    desc.ownerThreadPolicy = render::OwnerThreadAccessPolicy::SingleOwnerThread;
    desc.pacing =
        render::FramePacingPolicy{.maxQueuedPresents = 1, .ownsInterpolationAlpha = false};
    desc.setupName = "project_manager_ui_only";
    return Result<render::RenderSetupDesc>::Ok(std::move(desc));
}

[[nodiscard]] auto FormatScanResult(const ProjectManagerScanResult& result) -> std::string {
    std::string message = "Scan completed: ";
    message += std::to_string(result.importedProjects);
    message += " imported, ";
    message += std::to_string(result.failedProjects);
    message += " failed, ";
    message += std::to_string(result.scannedProjectFiles);
    message += " .ductproj file(s) found.";
    if (!result.indexWarning.empty()) {
        message += " ";
        message += result.indexWarning;
    }
    if (!result.diagnostics.empty()) {
        message += " First diagnostic: ";
        message += result.diagnostics.front().projectPath.string();
        message += " - ";
        message += result.diagnostics.front().message;
    }
    return message;
}

template <std::size_t Size>
void CopyTextToBuffer(std::string_view text, std::array<char, Size>& buffer) {
    std::fill(buffer.begin(), buffer.end(), '\0');
    if constexpr (Size > 0) {
        const std::size_t copyCount = std::min(text.size(), Size - 1);
        std::copy_n(text.begin(), copyCount, buffer.begin());
    }
}

template <std::size_t Size>
void CopyBufferToText(const std::array<char, Size>& buffer, std::string& text) {
    text = buffer.data();
}

} // namespace

struct ProjectManagerRenderPath::Impl {
    enum class PendingDialogKind : std::uint8_t {
        OpenProject,
        CreateParent,
        ImportProject,
        ScanFolder,
    };

    struct PendingDialog {
        PendingDialogKind kind = PendingDialogKind::OpenProject;
        platform::NativeDialogOperation operation;
    };

    std::string shaderDir;
    std::unique_ptr<EditorProductUiHost> uiHost;
    bool uiHostRetirementSubscriberRegistered = false;
    render::RenderSetupDesc setupDesc;
    app::RhiFrameRetirementWaiter retirementWaiter;
    std::optional<render::RenderFrameLifecycle> lifecycle;
    std::optional<render::FrameToken> activeToken;
    std::optional<app::RenderFrameResourceContext> activeFrameResource;
    render::RenderFrameSerial activeSerial{};
    std::chrono::steady_clock::time_point lastTime{};
    bool haveLastTime = false;

    ProjectManagerController controller;
    std::optional<ProjectManagerMockDataSource> mockDataSource;
    ProjectManagerVisualPreviewState visualPreviewState{};
    ProjectManagerVisualPreviewFonts visualPreviewFonts{};
    std::uint64_t visualPreviewFontsGeneration = 0;
    ProjectManagerResult* result = nullptr;
    std::optional<float> pendingDpiScale;
    EditorChromeController chromeController;
    std::string openProjectPathText;
    std::string importProjectPathText;
    std::string scanFolderPathText;
    std::string createParentPathText;
    std::string createProjectNameText;
    std::string searchText;
    std::string selectedProjectGuid;
    bool detailDrawerOpen = false;
    std::array<char, kPathBufferSize> openProjectPath{};
    std::array<char, kPathBufferSize> importProjectPath{};
    std::array<char, kPathBufferSize> scanFolderPath{};
    std::array<char, kPathBufferSize> createParentPath{};
    std::array<char, kNameBufferSize> createProjectName{};
    std::array<char, 256> searchBuffer{};
    std::optional<PendingDialog> pendingDialog;
    std::string actionError;
    std::string actionMessage;

    ProjectManagerSurfaceAdapterStorage surfaceAdapterStorage;
    editor::ui::ProjectManagerDialogKind pendingModalKind =
        editor::ui::ProjectManagerDialogKind::None;

    void ResetProductUiState() noexcept {
        haveLastTime = false;
        visualPreviewFonts = ProjectManagerVisualPreviewFonts{};
        visualPreviewFontsGeneration = 0;
    }

    [[nodiscard]] auto IsPreviewMode() const noexcept -> bool { return mockDataSource.has_value(); }

    [[nodiscard]] auto CurrentIndexState() const noexcept -> ProjectManagerIndexState {
        return IsPreviewMode() ? mockDataSource->IndexState() : controller.IndexState();
    }

    [[nodiscard]] auto CurrentIndex() const noexcept -> const editor_project::EditorProjectIndex& {
        return IsPreviewMode() ? mockDataSource->Index() : controller.Index();
    }

    [[nodiscard]] auto CurrentLastError() const noexcept -> const std::string& {
        return IsPreviewMode() ? mockDataSource->LastError() : controller.LastError();
    }

    [[nodiscard]] auto EnsureVisualPreviewFonts() -> Result<void> {
        if (!IsPreviewMode()) {
            return Result<void>::Ok();
        }
        if (uiHost == nullptr || !uiHost->IsInitialized()) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "ProjectManager visual preview requires an initialized Product UI Host");
        }
        const std::uint64_t generation = uiHost->Generation();
        if (visualPreviewFontsGeneration == generation) {
            return Result<void>::Ok();
        }
        auto fonts = ResolveProjectManagerVisualPreviewFonts(uiHost->FontResolver(),
                                                             uiHost->DpiScale());
        if (fonts.IsErr()) {
            return Result<void>::Err(
                fonts.GetError(), "ProjectManager visual preview fonts: " +
                                      std::string(fonts.GetMessage()));
        }
        visualPreviewFonts = std::move(fonts).Unwrap();
        visualPreviewFontsGeneration = generation;
        return Result<void>::Ok();
    }

    [[nodiscard]] auto EnsureProductUiHostInitialized(app::EngineContext& engine) -> Result<void> {
        if (uiHost != nullptr && uiHost->IsInitialized()) {
            return EnsureUiHostRetirementSubscription();
        }
        if (uiHost == nullptr) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "ProjectManager has no Product UI Host");
        }

        auto initialized = uiHost->Initialize(
            engine, EditorProductUiHostDesc{
                        .shaderDir = shaderDir,
                        .framesInFlight = setupDesc.framesInFlight.maxFramesInFlight,
                        .ownerName = "ProjectManager",
                    });
        if (initialized.IsErr()) {
            ResetProductUiState();
            return initialized;
        }

        auto subscriber = EnsureUiHostRetirementSubscription();
        if (subscriber.IsErr()) {
            return subscriber;
        }

        DUCT_LOG_INFO(kLogCategory,
                      "Project Manager Product UI Host initialized (%u frames in flight)",
                      setupDesc.framesInFlight.maxFramesInFlight);
        return Result<void>::Ok();
    }

    [[nodiscard]] auto BrowseOpenProject(app::EngineContext& engine) -> Result<void> {
        if (IsPreviewMode()) {
            actionError = "Preview mode does not open native file dialogs.";
            return Result<void>::Ok();
        }
        if (pendingDialog.has_value()) {
            actionError = "Another native dialog is already open.";
            return Result<void>::Ok();
        }
        auto operation = platform::BeginOpenFileDialog(
            BuildOpenProjectDialogDesc(engine.window, std::filesystem::path{openProjectPathText}));
        if (operation.IsErr()) {
            actionError = "Open project Browse failed: " + std::string(operation.GetMessage());
            return Result<void>::Ok();
        }
        pendingDialog = PendingDialog{
            .kind = PendingDialogKind::OpenProject,
            .operation = operation.Unwrap(),
        };
        actionError.clear();
        return Result<void>::Ok();
    }

    [[nodiscard]] auto BrowseCreateParent(app::EngineContext& engine) -> Result<void> {
        if (IsPreviewMode()) {
            actionError = "Preview mode does not open native file dialogs.";
            return Result<void>::Ok();
        }
        if (pendingDialog.has_value()) {
            actionError = "Another native dialog is already open.";
            return Result<void>::Ok();
        }
        auto operation = platform::BeginSelectFolderDialog(BuildCreateProjectParentDialogDesc(
            engine.window, std::filesystem::path{createParentPathText}));
        if (operation.IsErr()) {
            actionError = "Create project Browse failed: " + std::string(operation.GetMessage());
            return Result<void>::Ok();
        }
        pendingDialog = PendingDialog{
            .kind = PendingDialogKind::CreateParent,
            .operation = operation.Unwrap(),
        };
        actionError.clear();
        return Result<void>::Ok();
    }

    [[nodiscard]] auto BrowseImportProject(app::EngineContext& engine) -> Result<void> {
        if (IsPreviewMode()) {
            actionError = "Preview mode does not open native file dialogs.";
            return Result<void>::Ok();
        }
        if (pendingDialog.has_value()) {
            actionError = "Another native dialog is already open.";
            return Result<void>::Ok();
        }
        auto operation = platform::BeginOpenFileDialog(BuildOpenProjectDialogDesc(
            engine.window, std::filesystem::path{importProjectPathText}));
        if (operation.IsErr()) {
            actionError = "Import project Browse failed: " + std::string(operation.GetMessage());
            return Result<void>::Ok();
        }
        pendingDialog = PendingDialog{
            .kind = PendingDialogKind::ImportProject,
            .operation = operation.Unwrap(),
        };
        actionError.clear();
        return Result<void>::Ok();
    }

    [[nodiscard]] auto BrowseScanFolder(app::EngineContext& engine) -> Result<void> {
        if (IsPreviewMode()) {
            actionError = "Preview mode does not open native file dialogs.";
            return Result<void>::Ok();
        }
        if (pendingDialog.has_value()) {
            actionError = "Another native dialog is already open.";
            return Result<void>::Ok();
        }
        auto operation = platform::BeginSelectFolderDialog(BuildScanProjectFolderDialogDesc(
            engine.window, std::filesystem::path{scanFolderPathText}));
        if (operation.IsErr()) {
            actionError = "Scan folder Browse failed: " + std::string(operation.GetMessage());
            return Result<void>::Ok();
        }
        pendingDialog = PendingDialog{
            .kind = PendingDialogKind::ScanFolder,
            .operation = operation.Unwrap(),
        };
        actionError.clear();
        return Result<void>::Ok();
    }

    [[nodiscard]] auto AdvancePendingDialog() -> Result<void> {
        if (!pendingDialog.has_value()) {
            return Result<void>::Ok();
        }

        auto polled = pendingDialog->operation.Poll();
        if (polled.IsErr()) {
            const char* operationName = "Native Browse";
            switch (pendingDialog->kind) {
            case PendingDialogKind::OpenProject:
                operationName = "Open project Browse";
                break;
            case PendingDialogKind::CreateParent:
                operationName = "Create project Browse";
                break;
            case PendingDialogKind::ImportProject:
                operationName = "Import project Browse";
                break;
            case PendingDialogKind::ScanFolder:
                operationName = "Scan folder Browse";
                break;
            }
            actionError =
                std::string(operationName) + " failed: " + std::string(polled.GetMessage());
            pendingDialog.reset();
            return Result<void>::Ok();
        }

        auto value = polled.Unwrap();
        if (value.status == platform::NativeDialogOperationStatus::Pending) {
            return Result<void>::Ok();
        }

        const auto kind = pendingDialog->kind;
        pendingDialog.reset();
        if (!value.path.has_value()) {
            return Result<void>::Ok();
        }

        const std::string text = value.path->string();
        if (kind == PendingDialogKind::OpenProject) {
            openProjectPathText = text;
            CopyTextToBuffer(openProjectPathText, openProjectPath);
        } else if (kind == PendingDialogKind::CreateParent) {
            createParentPathText = text;
            CopyTextToBuffer(createParentPathText, createParentPath);
        } else if (kind == PendingDialogKind::ImportProject) {
            importProjectPathText = text;
            CopyTextToBuffer(importProjectPathText, importProjectPath);
        } else {
            scanFolderPathText = text;
            CopyTextToBuffer(scanFolderPathText, scanFolderPath);
        }
        actionError.clear();
        return Result<void>::Ok();
    }

    [[nodiscard]] auto DrawCustomChrome(app::EngineContext& engine, dgui::DguiFrame& dguiFrame)
        -> Result<void> {
        if (!chromeController.IsInitialized() || engine.window == nullptr) {
            return Result<void>::Ok();
        }
        return chromeController.SubmitCustomChromeFrame(dguiFrame, *engine.window);
    }

    [[nodiscard]] auto DrawVisualPreviewChrome(app::EngineContext& engine,
                                               dgui::DguiFrame& dguiFrame, float chromeHeight)
        -> Result<void> {
        if (engine.window == nullptr || !chromeController.IsInitialized() ||
            chromeController.ChromeMode() != platform::WindowChromeMode::CustomEditorChrome) {
            return Result<void>::Ok();
        }

        auto logicalSize = engine.window->GetLogicalSize();
        if (logicalSize.IsErr()) {
            return Result<void>::Err(
                logicalSize.GetError(), "ProjectManager visual chrome logical size: " +
                                            std::string(logicalSize.GetMessage()));
        }
        const auto [width, height] = logicalSize.Unwrap();
        if (width == 0 || height == 0) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "ProjectManager visual chrome requires a non-zero window");
        }
        auto maximized = engine.window->IsMaximized();
        if (maximized.IsErr()) {
            return Result<void>::Err(
                maximized.GetError(), "ProjectManager visual chrome maximized state: " +
                                          std::string(maximized.GetMessage()));
        }

        const auto& tokens = chromeController.LayoutTokens();
        auto strip = editor_widgets::DuctWindowChromeButtonStrip(
            editor_widgets::DuctWindowChromeButtonStripDesc{
                .logicalWidth = width,
                .titleBarHeight = tokens.titleBarHeight,
                .buttonWidth = tokens.buttonWidth,
                .isMaximized = maximized.Unwrap(),
            });
        if (strip.IsErr()) {
            return Result<void>::Err(strip.GetError(), "ProjectManager visual chrome button strip: " +
                                                           std::string(strip.GetMessage()));
        }
        auto provider = chromeController.BuildHitTestProvider(width, strip.Unwrap());
        if (provider.IsErr()) {
            return Result<void>::Err(provider.GetError(),
                                     "ProjectManager visual chrome hit testing: " +
                                         std::string(provider.GetMessage()));
        }
        auto hitTestProvider = std::move(provider).Unwrap();
        // The approved preview owns every caption button visually and behaviorally.
        // Do not expose the native maximize hit target, which would surface the
        // Windows Snap Layout overlay over the custom control.
        for (auto& region : hitTestProvider.regions) {
            if (region.region == platform::WindowHitTestRegion::MaximizeButton) {
                region.region = platform::WindowHitTestRegion::Client;
            }
        }
        auto submitted = chromeController.SubmitHitTestProvider(*engine.window,
                                                                std::move(hitTestProvider));
        if (submitted.IsErr()) {
            return submitted;
        }

        auto chrome = DrawProjectManagerVisualChrome(
            dguiFrame, visualPreviewFonts,
            ProjectManagerVisualChromeDesc{.height = chromeHeight, .maximized = maximized.Unwrap()});
        if (chrome.IsErr()) {
            return Result<void>::Err(chrome.GetError(), std::string(chrome.GetMessage()));
        }
        const auto actions = chrome.Unwrap();
        if (actions.minimize) {
            return chromeController.Minimize(*engine.window);
        }
        if (actions.maximizeOrRestore) {
            return chromeController.MaximizeOrRestore(*engine.window);
        }
        if (actions.close) {
            return chromeController.RequestClose(*engine.window);
        }
        return Result<void>::Ok();
    }

    [[nodiscard]] auto EnsureUiHostRetirementSubscription() -> Result<void> {
        if (uiHost == nullptr || !uiHost->IsInitialized() || !lifecycle.has_value()) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "ProjectManager requires an initialized Product UI Host and render lifecycle");
        }
        if (uiHostRetirementSubscriberRegistered) {
            return Result<void>::Ok();
        }
        auto registered = lifecycle->RegisterRetirementSubscriber(uiHost.get());
        if (registered.IsErr()) {
            return Result<void>::Err(registered.GetError(),
                                     "ProjectManager UI retirement subscription: " +
                                         std::string(registered.GetMessage()));
        }
        uiHostRetirementSubscriberRegistered = true;
        return Result<void>::Ok();
    }

    [[nodiscard]] auto DrainUiFramesForTransition(app::EngineContext& engine) -> Result<void> {
        if (!lifecycle.has_value() ||
            lifecycle->State() != render::RenderFrameLifecycleState::Idle) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "ProjectManager UI transition requires an idle render lifecycle");
        }
        if (uiHost == nullptr || uiHost->HasFinalizedFrame()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "ProjectManager UI transition requires no finalized UI frame");
        }
        if (engine.rhiDevice == nullptr) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "ProjectManager UI transition requires an RHI device");
        }
        retirementWaiter.SetDevice(engine.rhiDevice);
        return lifecycle->DrainInFlightFrames();
    }

    [[nodiscard]] auto PrepareUiTransitionsBeforeRenderFrame(app::EngineContext& engine)
        -> Result<void> {
        if (uiHost == nullptr || !uiHost->IsInitialized()) {
            return Result<void>::Ok();
        }
        auto dpiScale = engine.window->GetDisplayScale();
        if (dpiScale.IsErr()) {
            return Result<void>::Err(dpiScale.GetError(), "ProjectManager dpi scale: " +
                                                              std::string(dpiScale.GetMessage()));
        }
        const bool rebuildPending = uiHost->State() == EditorUiHostState::RebuildPending;
        const bool dpiChanged = std::abs(dpiScale.Unwrap() - uiHost->DpiScale()) > 0.01F;
        if (rebuildPending || dpiChanged) {
            if (!rebuildPending) {
                auto requested = uiHost->RequestDpiRebuild(dpiScale.Unwrap());
                if (requested.IsErr()) {
                    return Result<void>::Err(requested.GetError(),
                                             "ProjectManager DPI rebuild request: " +
                                                 std::string(requested.GetMessage()));
                }
                pendingDpiScale = dpiScale.Unwrap();
            }
            if (!pendingDpiScale.has_value()) {
                return Result<void>::Err(
                    ErrorCode::InvalidData,
                    "ProjectManager lost the requested scale for a pending DPI rebuild");
            }
            auto drained = DrainUiFramesForTransition(engine);
            if (drained.IsErr()) {
                return Result<void>::Err(drained.GetError(), "ProjectManager DPI drain: " +
                                                                 std::string(drained.GetMessage()));
            }
            auto rebuilt = uiHost->RebuildAfterDrain(engine, *pendingDpiScale);
            if (rebuilt.IsErr()) {
                return Result<void>::Err(rebuilt.GetError(), "ProjectManager DPI rebuild: " +
                                                                 std::string(rebuilt.GetMessage()));
            }
            pendingDpiScale.reset();
            return Result<void>::Ok();
        }

        if (!uiHost->HasPendingResizeCommit()) {
            return Result<void>::Ok();
        }
        auto drained = DrainUiFramesForTransition(engine);
        if (drained.IsErr()) {
            return Result<void>::Err(drained.GetError(), "ProjectManager resize drain: " +
                                                             std::string(drained.GetMessage()));
        }
        auto committed = uiHost->CommitPendingResizeAfterDrain();
        if (committed.IsErr()) {
            return Result<void>::Err(committed.GetError(), "ProjectManager resize commit: " +
                                                               std::string(committed.GetMessage()));
        }
        return Result<void>::Ok();
    }

    // Open a recent project and launch the editor. On failure the error is recorded against the
    // recent entry (so its row can surface the failure) instead of being thrown away.
    [[nodiscard]] auto OpenRecentEntry(app::EngineContext& engine,
                                       const editor_project::EditorProjectIndexEntry& entry)
        -> Result<void> {
        actionError.clear();
        actionMessage.clear();
        if (IsPreviewMode()) {
            actionError = "Preview mode does not open projects.";
            return Result<void>::Ok();
        }
        auto opened = controller.OpenProjectPath(entry.projectFilePath);
        if (opened.IsOk()) {
            auto action = std::move(opened).Unwrap();
            LogProjectManagerIndexWarning("Recent project open", action.indexWarning);
            result->selectedProject = std::move(action.project);
            engine.applicationControl->RequestQuit();
            return Result<void>::Ok();
        }
        const std::string message(opened.GetMessage());
        if (auto recorded =
                controller.RecordRecentOpenFailure(entry.projectId, opened.GetError(), message);
            recorded.IsErr()) {
            return Result<void>::Err(recorded.GetError(), std::string(recorded.GetMessage()));
        }
        actionError = message;
        return Result<void>::Ok();
    }

    [[nodiscard]] auto FindEntryByGuid(std::string_view guid) const
        -> const editor_project::EditorProjectIndexEntry* {
        if (guid.empty()) {
            return nullptr;
        }
        for (const auto& entry : CurrentIndex().entries) {
            if (core::FormatGuid(entry.projectId) == guid) {
                return &entry;
            }
        }
        return nullptr;
    }

    void ReportUnknownRecentAction(std::string_view actionName, std::string_view stableId) {
        actionMessage.clear();
        actionError = "Project Manager action failed: ";
        actionError += actionName;
        actionError += " referenced an unknown recent project";
        if (!stableId.empty()) {
            actionError += " (";
            actionError += stableId;
            actionError += ")";
        }
        actionError += ".";
    }

    [[nodiscard]] auto BuildSurfaceViewModel() -> editor::ui::ProjectManagerSurfaceViewModel {
        return BuildProjectManagerSurfaceViewModel(
            ProjectManagerSurfaceAdapterDesc{
                .indexState = CurrentIndexState(),
                .index = CurrentIndex(),
                .lastError = CurrentLastError(),
                .actionError = actionError,
                .actionMessage = actionMessage,
                .selectedProjectGuid = selectedProjectGuid,
                .pendingModalKind = pendingModalKind,
                .searchText = searchText.c_str(),
                .searchBuffer = searchBuffer.data(),
                .searchBufferSize = searchBuffer.size(),
                .projectNameBuffer = createProjectName.data(),
                .projectNameBufferSize = createProjectName.size(),
                .parentFolderBuffer = createParentPath.data(),
                .parentFolderBufferSize = createParentPath.size(),
                .importProjectPathBuffer = importProjectPath.data(),
                .importProjectPathBufferSize = importProjectPath.size(),
                .scanFolderPathBuffer = scanFolderPath.data(),
                .scanFolderPathBufferSize = scanFolderPath.size(),
                .openProjectPathBuffer = openProjectPath.data(),
                .openProjectPathBufferSize = openProjectPath.size(),
                .detailDrawerOpen = &detailDrawerOpen,
            },
            surfaceAdapterStorage);
    }

    [[nodiscard]] auto RequestModal(editor::ui::ProjectManagerDialogKind kind) -> Result<void> {
        if (kind == editor::ui::ProjectManagerDialogKind::None) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Project Manager cannot request an empty modal intent");
        }
        if (pendingModalKind == kind) {
            return Result<void>::Ok();
        }
        if (pendingModalKind != editor::ui::ProjectManagerDialogKind::None) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "Project Manager modal replacement requires closing the active modal first");
        }
        pendingModalKind = kind;
        actionError.clear();
        actionMessage.clear();
        return Result<void>::Ok();
    }

    [[nodiscard]] auto CloseModal(const dgui::DguiContext& context) -> Result<void> {
        auto closed = dgui::CloseCurrentPopup(context);
        if (closed.IsErr()) {
            return Result<void>::Err(closed.GetError(), "Project Manager modal close: " +
                                                            std::string(closed.GetMessage()));
        }
        pendingModalKind = editor::ui::ProjectManagerDialogKind::None;
        return Result<void>::Ok();
    }

    [[nodiscard]] auto HandleSurfaceAction(app::EngineContext& engine,
                                           const dgui::DguiContext& dguiContext,
                                           const editor::ui::ProjectManagerAction& action)
        -> Result<void> {
        using AK = editor::ui::ProjectManagerActionKind;
        switch (action.kind) {
        case AK::None:
            return Result<void>::Ok();
        case AK::SearchChanged:
            searchText = action.text;
            CopyTextToBuffer(searchText, searchBuffer);
            return Result<void>::Ok();
        case AK::SelectRecent:
            if (FindEntryByGuid(action.stableId) == nullptr) {
                ReportUnknownRecentAction("select recent", action.stableId);
                return Result<void>::Ok();
            }
            selectedProjectGuid = action.stableId;
            actionError.clear();
            return Result<void>::Ok();
        case AK::OpenRecent: {
            const auto* entry = FindEntryByGuid(action.stableId);
            if (entry != nullptr) {
                return OpenRecentEntry(engine, *entry);
            }
            ReportUnknownRecentAction("open recent", action.stableId);
            return Result<void>::Ok();
        }
        case AK::ToggleFavorite: {
            const auto* entry = FindEntryByGuid(action.stableId);
            if (entry != nullptr) {
                const auto fav = IsPreviewMode() ? mockDataSource->ToggleFavorite(entry->projectId)
                                                 : controller.ToggleFavorite(entry->projectId);
                if (fav.IsErr()) {
                    return Result<void>::Err(fav.GetError(), std::string(fav.GetMessage()));
                }
                actionError.clear();
                actionMessage.clear();
                return Result<void>::Ok();
            }
            ReportUnknownRecentAction("toggle favorite", action.stableId);
            return Result<void>::Ok();
        }
        case AK::NewProjectRequested:
            return RequestModal(editor::ui::ProjectManagerDialogKind::NewProject);
        case AK::ImportProjectRequested:
            return RequestModal(editor::ui::ProjectManagerDialogKind::ImportProject);
        case AK::ScanFolderRequested:
            return RequestModal(editor::ui::ProjectManagerDialogKind::ScanFolder);
        case AK::OpenPathRequested:
            return RequestModal(editor::ui::ProjectManagerDialogKind::OpenProjectPath);
        case AK::BrowseCreateParent:
            return BrowseCreateParent(engine);
        case AK::BrowseImportProject:
            return BrowseImportProject(engine);
        case AK::BrowseScanFolder:
            return BrowseScanFolder(engine);
        case AK::BrowseOpenProject:
            return BrowseOpenProject(engine);
        case AK::CreateProjectConfirmed: {
            CopyBufferToText(createProjectName, createProjectNameText);
            CopyBufferToText(createParentPath, createParentPathText);
            actionError.clear();
            actionMessage.clear();
            if (IsPreviewMode()) {
                actionError = "Preview mode cannot create a project.";
                return Result<void>::Ok();
            }
            auto created = controller.CreateProject(createProjectNameText,
                                                    std::filesystem::path{createParentPathText});
            if (created.IsOk()) {
                auto createdAction = std::move(created).Unwrap();
                LogProjectManagerIndexWarning("Project create", createdAction.indexWarning);
                result->selectedProject = std::move(createdAction.project);
                auto closed = CloseModal(dguiContext);
                if (closed.IsErr()) {
                    return closed;
                }
                engine.applicationControl->RequestQuit();
            } else {
                actionError = std::string(created.GetMessage());
            }
            return Result<void>::Ok();
        }
        case AK::ImportProjectConfirmed: {
            CopyBufferToText(importProjectPath, importProjectPathText);
            actionError.clear();
            actionMessage.clear();
            if (IsPreviewMode()) {
                actionError = "Preview mode cannot import a project.";
                return Result<void>::Ok();
            }
            auto imported =
                controller.ImportProjectPath(std::filesystem::path{importProjectPathText});
            if (imported.IsOk()) {
                auto importAction = std::move(imported).Unwrap();
                LogProjectManagerIndexWarning("Project import", importAction.indexWarning);
                actionMessage = "Project imported: " + importAction.project.name;
                if (!importAction.indexWarning.empty()) {
                    actionMessage += ". ";
                    actionMessage += importAction.indexWarning;
                }
                auto closed = CloseModal(dguiContext);
                if (closed.IsErr()) {
                    return closed;
                }
            } else {
                actionError = std::string(imported.GetMessage());
            }
            return Result<void>::Ok();
        }
        case AK::ScanFolderConfirmed: {
            CopyBufferToText(scanFolderPath, scanFolderPathText);
            actionError.clear();
            actionMessage.clear();
            if (IsPreviewMode()) {
                actionError = "Preview mode cannot scan folders.";
                return Result<void>::Ok();
            }
            auto scanned = controller.ScanProjectFolder(std::filesystem::path{scanFolderPathText});
            if (scanned.IsOk()) {
                actionMessage = FormatScanResult(std::move(scanned).Unwrap());
                auto closed = CloseModal(dguiContext);
                if (closed.IsErr()) {
                    return closed;
                }
            } else {
                actionError = std::string(scanned.GetMessage());
            }
            return Result<void>::Ok();
        }
        case AK::OpenPathConfirmed: {
            CopyBufferToText(openProjectPath, openProjectPathText);
            actionError.clear();
            actionMessage.clear();
            if (IsPreviewMode()) {
                actionError = "Preview mode cannot open a project path.";
                return Result<void>::Ok();
            }
            auto opened = controller.OpenProjectPath(std::filesystem::path{openProjectPathText});
            if (opened.IsOk()) {
                auto openAction = std::move(opened).Unwrap();
                LogProjectManagerIndexWarning("Project path open", openAction.indexWarning);
                result->selectedProject = std::move(openAction.project);
                auto closed = CloseModal(dguiContext);
                if (closed.IsErr()) {
                    return closed;
                }
                engine.applicationControl->RequestQuit();
            } else {
                actionError = std::string(opened.GetMessage());
            }
            return Result<void>::Ok();
        }
        case AK::EditSelected: {
            const auto* entry = FindEntryByGuid(action.stableId);
            if (entry != nullptr) {
                return OpenRecentEntry(engine, *entry);
            }
            ReportUnknownRecentAction("edit selected", action.stableId);
            return Result<void>::Ok();
        }
        case AK::RevealSelected: {
            const auto* entry = FindEntryByGuid(action.stableId);
            if (entry == nullptr) {
                ReportUnknownRecentAction("reveal selected", action.stableId);
                return Result<void>::Ok();
            }
            if (IsPreviewMode()) {
                actionError = "Preview mode does not reveal filesystem paths.";
                return Result<void>::Ok();
            }
            auto root = controller.ProjectRootForReveal(entry->projectId);
            if (root.IsErr()) {
                actionError = std::string(root.GetMessage());
            } else if (auto revealed = platform::RevealPathInFileManager(root.Unwrap());
                       revealed.IsErr()) {
                actionError = std::string(revealed.GetMessage());
            } else {
                actionError.clear();
                actionMessage = "Project location opened.";
            }
            return Result<void>::Ok();
        }
        case AK::RefreshSelected: {
            const auto* entry = FindEntryByGuid(action.stableId);
            if (entry == nullptr) {
                ReportUnknownRecentAction("refresh selected", action.stableId);
                return Result<void>::Ok();
            }
            if (IsPreviewMode()) {
                actionError.clear();
                actionMessage = "Preview project status is static.";
                return Result<void>::Ok();
            }
            if (auto refreshed = controller.RefreshProjectStatus(entry->projectId);
                refreshed.IsErr()) {
                actionError = std::string(refreshed.GetMessage());
            } else {
                actionError.clear();
                actionMessage = "Project status refreshed.";
            }
            return Result<void>::Ok();
        }
        case AK::RemoveSelected: {
            const auto* entry = FindEntryByGuid(action.stableId);
            if (entry == nullptr) {
                ReportUnknownRecentAction("remove selected", action.stableId);
                return Result<void>::Ok();
            }
            const auto removed = IsPreviewMode() ? mockDataSource->RemoveRecent(entry->projectId)
                                                 : controller.RemoveRecent(entry->projectId);
            if (removed.IsErr()) {
                return Result<void>::Err(removed.GetError(), std::string(removed.GetMessage()));
            }
            selectedProjectGuid.clear();
            actionError.clear();
            actionMessage = "Project removed from the manager.";
            return Result<void>::Ok();
        }
        case AK::ResetIndex:
            if (IsPreviewMode()) {
                mockDataSource->Reset();
                selectedProjectGuid.clear();
                actionError.clear();
                actionMessage = "Preview projects restored.";
            } else if (auto reset = controller.ResetRecentIndex(); reset.IsErr()) {
                actionError = std::string(reset.GetMessage());
            } else {
                actionError.clear();
                actionMessage = "Recent project index reset.";
            }
            return Result<void>::Ok();
        case AK::CloseDialog:
            return CloseModal(dguiContext);
        }
        return Result<void>::Ok();
    }

    [[nodiscard]] auto DrawManager(app::EngineContext& engine, EditorUiFrameSession& uiSession)
        -> Result<void> {
        if (engine.applicationControl == nullptr) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "ProjectManager frame requires application control");
        }
        auto advancedDialog = AdvancePendingDialog();
        if (advancedDialog.IsErr()) {
            return Result<void>::Err(advancedDialog.GetError(),
                                     std::string(advancedDialog.GetMessage()));
        }

        const bool customChrome =
            chromeController.ChromeMode() == platform::WindowChromeMode::CustomEditorChrome;
        const bool visualPreview = IsPreviewMode();
        const float chromeInset =
            customChrome ? static_cast<float>(chromeController.LayoutTokens().titleBarHeight)
                         : 0.0F;
        const float windowTopInset = visualPreview ? 0.0F : chromeInset;
        auto dguiFrameResult = uiSession.ActiveDguiFrame();
        if (dguiFrameResult.IsErr()) {
            return Result<void>::Err(dguiFrameResult.GetError(),
                                     std::string(dguiFrameResult.GetMessage()));
        }
        auto& dguiFrame = dguiFrameResult.Unwrap().get();
        auto windowResult = dgui::DguiWindowScope::Begin(
            dguiFrame, dgui::DguiWindowDesc{
                           .stableId = "duct.project_manager",
                           .title = "Duct Project Manager",
                           .placement = dgui::DguiWindowPlacement::MainWorkArea,
                           .topInset = windowTopInset,
                           .noSavedState = true,
                           .noTitleBar = true,
                           .noCollapse = true,
                           .noResize = true,
                           .noMove = true,
                           .noBringToFront = true,
                           .noScrollbar = true,
                           .noScrollWithMouse = true,
                       });
        if (windowResult.IsErr()) {
            return Result<void>::Err(windowResult.GetError(),
                                     std::string(windowResult.GetMessage()));
        }
        auto window = std::move(windowResult).Unwrap();

        Result<void> contentResult = Result<void>::Ok();
        if (visualPreview) {
            auto chrome = DrawVisualPreviewChrome(engine, dguiFrame, chromeInset);
            if (chrome.IsErr()) {
                contentResult = Result<void>::Err(chrome.GetError(),
                                                  std::string(chrome.GetMessage()));
            } else {
                contentResult = DrawProjectManagerVisualPreview(dguiFrame, visualPreviewFonts,
                                                                 visualPreviewState, chromeInset);
            }
        } else {
            auto model = BuildSurfaceViewModel();
            auto surfaceResult = editor::ui::DrawProjectManagerSurface(dguiFrame.Context(), model);
            if (surfaceResult.IsErr()) {
                contentResult = Result<void>::Err(surfaceResult.GetError(),
                                                  std::string(surfaceResult.GetMessage()));
            } else {
                auto surfaceData = std::move(surfaceResult).Unwrap();
                for (const auto& action : surfaceData.actions) {
                    auto handled = HandleSurfaceAction(engine, dguiFrame.Context(), action);
                    if (handled.IsErr()) {
                        contentResult = handled;
                        break;
                    }
                }
            }
        }
        if (contentResult.IsErr()) {
            auto windowEnd = window.End();
            if (windowEnd.IsErr()) {
                return Result<void>::Err(windowEnd.GetError(), std::string(windowEnd.GetMessage()));
            }
            return Result<void>::Err(contentResult.GetError(),
                                     std::string(contentResult.GetMessage()));
        }
        auto windowEnd = window.End();
        if (windowEnd.IsErr()) {
            return Result<void>::Err(windowEnd.GetError(), std::string(windowEnd.GetMessage()));
        }
        if (!visualPreview) {
            auto chrome = DrawCustomChrome(engine, dguiFrame);
            if (chrome.IsErr()) {
                return Result<void>::Err(chrome.GetError(), std::string(chrome.GetMessage()));
            }
        }
        return Result<void>::Ok();
    }
};

ProjectManagerRenderPath::ProjectManagerRenderPath() noexcept = default;
ProjectManagerRenderPath::~ProjectManagerRenderPath() = default;

auto ProjectManagerRenderPath::Create(app::EngineContext& context, const std::string& shaderDir,
                                      ProjectManagerRenderPathDesc desc)
    -> Result<std::unique_ptr<ProjectManagerRenderPath>> {
    auto validate = ValidateManagerContext(context);
    if (validate.IsErr()) {
        return Result<std::unique_ptr<ProjectManagerRenderPath>>::Err(
            validate.GetError(), std::string(validate.GetMessage()));
    }
    if (desc.result == nullptr) {
        return Result<std::unique_ptr<ProjectManagerRenderPath>>::Err(
            ErrorCode::InvalidData, "ProjectManager result sink is null");
    }
    auto setupDescResult = BuildProjectManagerSetupDesc(context);
    if (setupDescResult.IsErr()) {
        return Result<std::unique_ptr<ProjectManagerRenderPath>>::Err(
            setupDescResult.GetError(),
            "ProjectManager RenderSetup: " + std::string(setupDescResult.GetMessage()));
    }
    auto setupDesc = std::move(setupDescResult).Unwrap();
    auto setupValidation = render::ValidateRenderSetupDesc(setupDesc, ProjectManagerCapabilities());
    if (setupValidation.IsErr()) {
        return Result<std::unique_ptr<ProjectManagerRenderPath>>::Err(
            setupValidation.GetError(),
            "ProjectManager RenderSetup validation: " + std::string(setupValidation.GetMessage()));
    }
    auto path = std::make_unique<ProjectManagerRenderPath>();
    path->impl_ = std::make_unique<Impl>();

    auto chromeTokens = path->impl_->chromeController.LayoutTokens();
    chromeTokens.titleBarHeight =
        desc.visualPreview ? static_cast<std::int32_t>(kProjectManagerVisualPreviewChromeHeight)
                           : 52;
    chromeTokens.buttonWidth = 46;
    chromeTokens.dragWidth = std::numeric_limits<std::int32_t>::max();
    auto chromeTokensResult = path->impl_->chromeController.SetLayoutTokens(chromeTokens);
    if (chromeTokensResult.IsErr()) {
        return Result<std::unique_ptr<ProjectManagerRenderPath>>::Err(
            chromeTokensResult.GetError(),
            "ProjectManager chrome layout: " + std::string(chromeTokensResult.GetMessage()));
    }

    editor_framework::EditorWindowSettings windowSettings;
    windowSettings.chromeMode = DefaultManagerChromeMode();
    auto chrome = path->impl_->chromeController.Initialize(*context.window, windowSettings);
    if (chrome.IsErr()) {
        return Result<std::unique_ptr<ProjectManagerRenderPath>>::Err(
            chrome.GetError(), "ProjectManager chrome: " + std::string(chrome.GetMessage()));
    }

    auto lifecycleResult = render::RenderFrameLifecycle::Create(render::RenderFrameLifecycleDesc{
        .framesInFlight = setupDesc.framesInFlight,
        .backPressurePolicy = setupDesc.backPressurePolicy,
        .ownerThreadPolicy = setupDesc.ownerThreadPolicy,
        .ownerToken = kProjectManagerRenderOwner,
        .retirementWaiter = &path->impl_->retirementWaiter,
    });
    if (lifecycleResult.IsErr()) {
        return Result<std::unique_ptr<ProjectManagerRenderPath>>::Err(
            lifecycleResult.GetError(),
            "ProjectManager lifecycle: " + std::string(lifecycleResult.GetMessage()));
    }

    path->impl_->shaderDir = shaderDir;
    path->impl_->uiHost = std::make_unique<EditorProductUiHost>();
    path->impl_->result = desc.result;
    path->impl_->setupDesc = std::move(setupDesc);
    path->impl_->lifecycle = std::move(lifecycleResult).Unwrap();
    if (desc.visualPreview) {
        path->impl_->mockDataSource = ProjectManagerMockDataSource::CreateDefault();
        auto scenario = MakeDefaultProjectManagerPreviewScenario(*path->impl_->mockDataSource);
        if (scenario.IsErr()) {
            return Result<std::unique_ptr<ProjectManagerRenderPath>>::Err(
                scenario.GetError(), std::string(scenario.GetMessage()));
        }
        auto previewScenario = std::move(scenario).Unwrap();
        path->impl_->selectedProjectGuid = std::move(previewScenario.selectedProjectGuid);
        path->impl_->detailDrawerOpen = previewScenario.detailDrawerOpen;
        path->impl_->searchText = std::move(previewScenario.searchText);
        CopyTextToBuffer(path->impl_->searchText, path->impl_->searchBuffer);
    } else {
        auto init = path->impl_->controller.Initialize(std::move(desc.manager));
        if (init.IsErr()) {
            return Result<std::unique_ptr<ProjectManagerRenderPath>>::Err(
                init.GetError(), std::string(init.GetMessage()));
        }
    }

    DUCT_LOG_INFO(kLogCategory, desc.visualPreview
                                    ? "Project Manager mock-preview data source created"
                                    : "Project Manager real data source created");
    return Result<std::unique_ptr<ProjectManagerRenderPath>>::Ok(std::move(path));
}

auto ProjectManagerRenderPath::Name() const noexcept -> std::string_view {
    return "project_manager";
}

auto ProjectManagerRenderPath::Tick(app::EngineContext& engine) -> Result<void> {
    auto init = impl_->EnsureProductUiHostInitialized(engine);
    if (init.IsErr()) {
        return init;
    }
    auto previewFonts = impl_->EnsureVisualPreviewFonts();
    if (previewFonts.IsErr()) {
        return previewFonts;
    }

    const auto now = std::chrono::steady_clock::now();
    float dt = 1.0F / 60.0F;
    if (impl_->haveLastTime) {
        dt = std::chrono::duration<float>(now - impl_->lastTime).count();
        if (dt <= 0.0F) {
            dt = 1.0F / 60.0F;
        }
    }
    impl_->lastTime = now;
    impl_->haveLastTime = true;

    auto sessionResult = impl_->uiHost->BeginFrame(*engine.window, dt);
    if (sessionResult.IsErr()) {
        return Result<void>::Err(sessionResult.GetError(), std::string(sessionResult.GetMessage()));
    }
    auto uiSession = std::move(sessionResult).Unwrap();

    auto draw = impl_->DrawManager(engine, uiSession);
    if (draw.IsErr()) {
        auto aborted = impl_->uiHost->AbortFrame(std::move(uiSession));
        if (aborted.IsErr()) {
            return aborted;
        }
        return Result<void>::Err(draw.GetError(), std::string(draw.GetMessage()));
    }

    auto end = impl_->uiHost->FinalizeFrame(std::move(uiSession));
    if (end.IsErr()) {
        return Result<void>::Err(end.GetError(), std::string(end.GetMessage()));
    }
    return Result<void>::Ok();
}

auto ProjectManagerRenderPath::BuildFrameGraph(app::RenderPathFrameContext& context)
    -> Result<void> {
    if (!impl_->uiHost || !impl_->uiHost->IsInitialized()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ProjectManager frame graph requested before ImGui init");
    }
    if (!impl_->uiHost->HasFinalizedFrame()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ProjectManager requires a finalized UI frame token");
    }
    const auto discardFinalizedUiFrame = [this](ErrorCode error,
                                                std::string message) -> Result<void> {
        auto discarded = impl_->uiHost->DiscardFinalizedFrame();
        if (discarded.IsErr()) {
            message += "; Project Manager UI finalized frame discard failed: " +
                       std::string(discarded.GetMessage());
        }
        return Result<void>::Err(error, std::move(message));
    };

    auto& builder = context.frameGraph.GetBuilder();
    if (!context.renderFrameResource.has_value()) {
        return discardFinalizedUiFrame(
            ErrorCode::InvalidData,
            "ProjectManager: requires frame resource context for UI descriptors");
    }
    const std::uint32_t renderFrameSlot = context.renderFrameResource->frameSlot;
    const auto backbuffer = builder.ImportBackbuffer(
        "swapchain", frame_graph::FrameGraphTextureDesc{
                         .width = impl_->setupDesc.outputSet.outputs[0].extent.width,
                         .height = impl_->setupDesc.outputSet.outputs[0].extent.height,
                         .format = impl_->setupDesc.outputSet.outputs[0].format,
                         .initialState = rhi::ResourceState::Present,
                         .debugName = "project_manager.swapchain",
                         .importedOwnership = frame_graph::ImportedResourceOwnership::Swapchain,
                         .lifetime = frame_graph::FrameResourceLifetime::ImportedCurrentFrame,
                         .outputKind = frame_graph::FrameOutputKind::Swapchain,
                         .outputPolicy = frame_graph::FrameOutputPolicy::DirectPresent,
                         .frameSerial = context.renderFrameResource->frameSerial,
                         .frameSlot = context.renderFrameResource->frameSlot,
                     });

    auto resizeResources = impl_->uiHost->PrepareFrameGraph(builder, renderFrameSlot);
    if (resizeResources.IsErr()) {
        return discardFinalizedUiFrame(resizeResources.GetError(),
                                       std::string(resizeResources.GetMessage()));
    }

    auto pass = builder.BeginPass(
        "project_manager_swapchain", frame_graph::PassType::Graphics,
        [this, renderFrameSlot](frame_graph::ExecuteContext& ctx) -> Result<void> {
            const auto discardFinalizedUiFrame = [this](ErrorCode error,
                                                        std::string message) -> Result<void> {
                auto discarded = impl_->uiHost->DiscardFinalizedFrame();
                if (discarded.IsErr()) {
                    message += "; Project Manager UI finalized frame discard failed: " +
                               std::string(discarded.GetMessage());
                }
                return Result<void>::Err(error, std::move(message));
            };
            auto swapchainResult = ctx.device.GetSwapchain();
            if (swapchainResult.IsErr()) {
                return discardFinalizedUiFrame(swapchainResult.GetError(),
                                               "ProjectManager swapchain pass: " +
                                                   std::string(swapchainResult.GetMessage()));
            }
            const auto& swapchain = swapchainResult.Unwrap().get();

            rhi::RenderingInfo renderingInfo;
            renderingInfo.colorAttachment.target.kind =
                rhi::RenderingAttachmentTargetKind::Swapchain;
            renderingInfo.colorAttachment.format = swapchain.GetFormat();
            renderingInfo.colorAttachment.clearColor = {0.03F, 0.035F, 0.04F, 1.0F};
            renderingInfo.colorAttachment.loadOp = rhi::LoadOp::Clear;
            renderingInfo.colorAttachment.storeOp = rhi::StoreOp::Store;
            renderingInfo.colorAttachment.finalState = rhi::ResourceState::Present;
            renderingInfo.renderWidth = swapchain.GetWidth();
            renderingInfo.renderHeight = swapchain.GetHeight();
            renderingInfo.transitionPolicy = rhi::RenderingTransitionPolicy::External;

            auto begin = ctx.commandList.BeginRendering(renderingInfo);
            if (begin.IsErr()) {
                return discardFinalizedUiFrame(begin.GetError(),
                                               "ProjectManager swapchain BeginRendering: " +
                                                   std::string(begin.GetMessage()));
            }
            auto render = impl_->uiHost->RenderFinalizedFrame(ctx.commandList, renderFrameSlot,
                                                              impl_->activeSerial);
            if (render.IsErr()) {
                (void)ctx.commandList.EndRendering();
                return render;
            }
            return ctx.commandList.EndRendering();
        });
    if (pass.IsErr()) {
        return discardFinalizedUiFrame(pass.GetError(), std::string(pass.GetMessage()));
    }
    if (resizeResources.Unwrap().sampledResizeSnapshot.has_value()) {
        auto snapshotRead = builder.Read(
            *resizeResources.Unwrap().sampledResizeSnapshot, rhi::ResourceState::ShaderRead,
            frame_graph::FrameAccessStage::FragmentShader, frame_graph::FrameQueueIntent::Graphics);
        if (snapshotRead.IsErr()) {
            return discardFinalizedUiFrame(snapshotRead.GetError(),
                                           std::string(snapshotRead.GetMessage()));
        }
    }
    auto attachment =
        builder.SetColorAttachment(backbuffer, rhi::LoadOp::Clear, rhi::StoreOp::Store);
    if (attachment.IsErr()) {
        return discardFinalizedUiFrame(attachment.GetError(), std::string(attachment.GetMessage()));
    }
    auto capture = impl_->uiHost->AppendResizeCapturePass(
        builder, backbuffer, impl_->setupDesc.outputSet.outputs[0].extent.width,
        impl_->setupDesc.outputSet.outputs[0].extent.height);
    if (capture.IsErr()) {
        return discardFinalizedUiFrame(capture.GetError(), std::string(capture.GetMessage()));
    }
    return Result<void>::Ok();
}

void ProjectManagerRenderPath::OnFramebufferResized(app::EngineContext& engine, std::uint32_t width,
                                                    std::uint32_t height) {
    if (engine.rhiDevice == nullptr || engine.window == nullptr) {
        return;
    }
    auto swapchain = engine.rhiDevice->GetSwapchain();
    if (swapchain.IsErr()) {
        return;
    }
    if (!impl_->uiHost) {
        return;
    }
    auto resize = impl_->uiHost->HandleFramebufferResized(
        *engine.rhiDevice, *engine.window, width, height, swapchain.Unwrap().get().GetFormat());
    if (resize.IsErr()) {
        DUCT_LOG_ERROR(kLogCategory, "ProjectManager resize snapshot failed: %s",
                       std::string(resize.GetMessage()).c_str());
    }
}

void ProjectManagerRenderPath::Shutdown(app::EngineContext& engine) {
    if (impl_->uiHost) {
        if (impl_->uiHost->HasFinalizedFrame()) {
            auto discarded = impl_->uiHost->DiscardFinalizedFrame();
            if (discarded.IsErr()) {
                DUCT_LOG_FATAL(kLogCategory,
                               "Project Manager Product UI Host finalized frame discard during "
                               "shutdown failed: %s",
                               std::string(discarded.GetMessage()).c_str());
                std::terminate();
            }
        }
        auto drained = impl_->DrainUiFramesForTransition(engine);
        if (drained.IsErr()) {
            DUCT_LOG_FATAL(kLogCategory,
                           "Project Manager Product UI Host drain during shutdown failed: %s",
                           std::string(drained.GetMessage()).c_str());
            std::terminate();
        }
        if (impl_->uiHostRetirementSubscriberRegistered) {
            auto unregistered =
                impl_->lifecycle->UnregisterRetirementSubscriber(impl_->uiHost.get());
            if (unregistered.IsErr()) {
                DUCT_LOG_FATAL(kLogCategory,
                               "Project Manager Product UI Host retirement unsubscribe during "
                               "shutdown failed: %s",
                               std::string(unregistered.GetMessage()).c_str());
                std::terminate();
            }
            impl_->uiHostRetirementSubscriberRegistered = false;
        }
        auto shutdown = impl_->uiHost->ShutdownAfterDrain(engine);
        if (shutdown.IsErr()) {
            DUCT_LOG_FATAL(kLogCategory, "Project Manager Product UI Host shutdown failed: %s",
                           std::string(shutdown.GetMessage()).c_str());
            std::terminate();
        }
    }
    impl_->uiHost.reset();
    impl_->activeToken.reset();
    impl_->activeFrameResource.reset();
    impl_->retirementWaiter.Reset();
    impl_->ResetProductUiState();
}

auto ProjectManagerRenderPath::BeginRenderFrame(app::EngineContext& engine) -> Result<void> {
    if (!impl_->lifecycle.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ProjectManager lifecycle is not initialized");
    }
    if (impl_->activeToken.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ProjectManager already has an active lifecycle frame");
    }
    auto transitions = impl_->PrepareUiTransitionsBeforeRenderFrame(engine);
    if (transitions.IsErr()) {
        return transitions;
    }
    impl_->retirementWaiter.SetDevice(engine.rhiDevice);
    impl_->activeFrameResource.reset();
    auto outputSet = BuildProjectManagerOutputSet(engine);
    if (outputSet.IsErr()) {
        return Result<void>::Err(outputSet.GetError(), std::string(outputSet.GetMessage()));
    }
    impl_->setupDesc.outputSet = std::move(outputSet).Unwrap();
    auto validation =
        render::ValidateRenderSetupDesc(impl_->setupDesc, ProjectManagerCapabilities());
    if (validation.IsErr()) {
        return Result<void>::Err(validation.GetError(),
                                 "ProjectManager per-frame RenderSetup validation: " +
                                     std::string(validation.GetMessage()));
    }
    auto token = impl_->lifecycle->BeginFrame(render::RenderFrameBeginDesc{
        .kind = render::RenderFrameKind::UiOnly,
        .ownerToken = kProjectManagerRenderOwner,
        .outputSet = impl_->setupDesc.outputSet,
    });
    if (token.IsErr()) {
        return Result<void>::Err(token.GetError(), std::string(token.GetMessage()));
    }
    impl_->activeToken = std::move(token).Unwrap();
    auto serial = impl_->activeToken->GetFrameSerial();
    if (serial.IsErr()) {
        return Result<void>::Err(serial.GetError(), std::string(serial.GetMessage()));
    }
    impl_->activeSerial = serial.Unwrap();
    return Result<void>::Ok();
}

auto ProjectManagerRenderPath::BindFrameResourceContext(app::RenderFrameResourceContext context)
    -> Result<void> {
    const auto validation =
        app::ValidateRenderFrameResourceBinding(app::RenderFrameResourceBindingDesc{
            .ownerName = "ProjectManager",
            .activeToken = impl_->activeToken.has_value() ? &*impl_->activeToken : nullptr,
            .expectedFramesInFlight = impl_->setupDesc.framesInFlight.maxFramesInFlight,
            .context = context,
        });
    if (validation.IsErr()) {
        return validation;
    }
    impl_->activeFrameResource = context;
    return Result<void>::Ok();
}

auto ProjectManagerRenderPath::AcquireFrameOutputs(app::EngineContext&) -> Result<void> {
    if (!impl_->activeToken.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ProjectManager AcquireOutputs without active frame");
    }
    return impl_->lifecycle->AcquireOutputs(*impl_->activeToken);
}

auto ProjectManagerRenderPath::BeginFrameGraphBuild(app::EngineContext&) -> Result<void> {
    if (!impl_->activeToken.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ProjectManager BeginGraphBuild without active frame");
    }
    return impl_->lifecycle->BeginGraphBuild(*impl_->activeToken);
}

auto ProjectManagerRenderPath::AbortRenderFrame(render::RenderFrameAbortReason reason)
    -> Result<void> {
    if (!impl_->activeToken.has_value()) {
        return Result<void>::Ok();
    }
    Result<void> discard = Result<void>::Ok();
    if (impl_->uiHost != nullptr && impl_->uiHost->HasFinalizedFrame()) {
        discard = impl_->uiHost->DiscardFinalizedFrame();
    }
    auto abort = impl_->lifecycle->Abort(*impl_->activeToken, reason);
    impl_->activeToken.reset();
    const auto frameResource = impl_->activeFrameResource;
    impl_->activeFrameResource.reset();
    auto retire = impl_->lifecycle->RetireFrame(impl_->activeSerial);
    auto fence =
        frameResource.has_value()
            ? impl_->retirementWaiter.TrackSubmittedFrame(impl_->activeSerial, *frameResource)
            : impl_->lifecycle->MarkGpuFenceRetired(impl_->activeSerial);
    if (discard.IsErr()) {
        return discard;
    }
    if (abort.IsErr()) {
        return abort;
    }
    if (retire.IsErr()) {
        return retire;
    }
    return fence;
}

auto ProjectManagerRenderPath::AbortSubmittedRenderFrameWithoutGpuWork(
    render::RenderFrameAbortReason reason) -> Result<void> {
    (void)reason;
    if (!impl_->activeToken.has_value()) {
        return Result<void>::Ok();
    }
    Result<void> discard = Result<void>::Ok();
    if (impl_->uiHost != nullptr && impl_->uiHost->HasFinalizedFrame()) {
        discard = impl_->uiHost->DiscardFinalizedFrame();
    }
    auto retire = impl_->lifecycle->RetireFrame(impl_->activeSerial);
    impl_->activeToken.reset();
    impl_->activeFrameResource.reset();
    if (retire.IsErr()) {
        return retire;
    }
    if (discard.IsErr()) {
        return discard;
    }
    return impl_->lifecycle->MarkGpuFenceRetired(impl_->activeSerial);
}

auto ProjectManagerRenderPath::NotifySubmittedRenderFrameDeviceLost(std::string_view message)
    -> Result<void> {
    if (!impl_->activeToken.has_value()) {
        return Result<void>::Ok();
    }
    Result<void> discard = Result<void>::Ok();
    if (impl_->uiHost != nullptr && impl_->uiHost->HasFinalizedFrame()) {
        discard = impl_->uiHost->DiscardFinalizedFrame();
    }
    auto notify = impl_->lifecycle->NotifyDeviceLost(std::string(message));
    impl_->activeToken.reset();
    impl_->activeFrameResource.reset();
    if (discard.IsErr()) {
        return discard;
    }
    return notify;
}

auto ProjectManagerRenderPath::SubmitRenderFrame() -> Result<void> {
    if (!impl_->activeToken.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ProjectManager Submit without active frame");
    }
    return impl_->lifecycle->Submit(*impl_->activeToken);
}

auto ProjectManagerRenderPath::PresentRenderFrame() -> Result<void> {
    auto present = impl_->lifecycle->Present();
    if (present.IsOk() && impl_->uiHost) {
        impl_->uiHost->NotifyPresentSucceeded();
    }
    return present;
}

auto ProjectManagerRenderPath::RetireRenderFrame() -> Result<void> {
    if (!impl_->activeFrameResource.has_value()) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "ProjectManager RetireRenderFrame requires a bound RHI frame resource context");
    }
    const auto frameResource = *impl_->activeFrameResource;
    auto retire = impl_->lifecycle->RetireFrame(impl_->activeSerial);
    impl_->activeToken.reset();
    impl_->activeFrameResource.reset();
    auto track = impl_->retirementWaiter.TrackSubmittedFrame(impl_->activeSerial, frameResource);
    if (retire.IsErr()) {
        return retire;
    }
    return track;
}

auto ProjectManagerRenderPath::CurrentRenderFrameSlot() const -> Result<std::uint32_t> {
    if (!impl_->activeToken.has_value()) {
        return Result<std::uint32_t>::Err(ErrorCode::InvalidData,
                                          "ProjectManager frame slot without active frame");
    }
    if (!impl_->activeFrameResource.has_value()) {
        return Result<std::uint32_t>::Err(
            ErrorCode::InvalidData,
            "ProjectManager frame slot requested before RHI frame resource binding");
    }
    return Result<std::uint32_t>::Ok(impl_->activeFrameResource->frameSlot);
}

auto ProjectManagerRenderPath::HandleEvent(app::EngineContext& /*engine*/,
                                           const platform::Event& event)
    -> Result<app::EventRouteResult> {
    using ET = platform::EventType;
    using ER = app::EventRouteResult;

    if (!impl_->uiHost) {
        return Result<ER>::Ok(ER::PassThrough);
    }
    auto eventResult = impl_->uiHost->ProcessEvent(event);
    if (eventResult.IsErr()) {
        return Result<ER>::Err(eventResult.GetError(), std::string(eventResult.GetMessage()));
    }

    switch (event.type) {
    case ET::Quit:
    case ET::WindowClose:
    case ET::WindowFramebufferResize:
        return Result<ER>::Ok(ER::PassThrough);
    default:
        break;
    }

    if (eventResult.Unwrap().interactionFrozen || eventResult.Unwrap().capture.wantCaptureMouse ||
        eventResult.Unwrap().capture.wantCaptureKeyboard) {
        return Result<ER>::Ok(ER::Consumed);
    }
    return Result<ER>::Ok(ER::PassThrough);
}

} // namespace duct::editor
