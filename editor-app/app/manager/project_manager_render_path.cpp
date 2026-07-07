#include "project_manager_render_path.h"

#include "editor-app/app/render/editor_imgui_frame_scope.h"
#include "editor-app/app/render/editor_product_ui_backend.h"
#include "editor-app/app/render/editor_ui_runtime_assets.h"
#include "engine/ui/editor_surfaces/project_manager_surface.h"
#include "editor-app/app/workbench/chrome/editor_chrome_controller.h"
#include "project_manager_dialogs.h"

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
#include "engine/ui/imgui_backend/imgui_backend.h"
#include "engine/ui/ui_runtime/generated/editor_icon_manifest.generated.h"
#include "engine/ui/ui_runtime/ui_runtime.h"

#include <imgui.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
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
    desc.pipelineId = render::RenderPipelineId{"duct.editor.project_manager.migration"};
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
    desc.setupName = "project_manager_ui_only_migration";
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
    std::unique_ptr<imgui_backend::ImGuiBackend> imgui;
    render::RenderSetupDesc setupDesc;
    app::RhiFrameRetirementWaiter retirementWaiter;
    std::optional<render::RenderFrameLifecycle> lifecycle;
    std::optional<render::FrameToken> activeToken;
    std::optional<app::RenderFrameResourceContext> activeFrameResource;
    render::RenderFrameSerial activeSerial{};
    bool imguiInitialized = false;
    float fontDpiScale = 1.0F;
    std::chrono::steady_clock::time_point lastTime{};
    bool haveLastTime = false;

    imgui_backend::ImGuiIconAtlasInfo iconAtlasInfo{};
    EditorUiEffectTextureArray effectTextures{};
    std::size_t effectTextureCount = 0;
    ui_runtime::UiTexturePolicyDesc texturePolicy{};
    ui_runtime::EditorUiRuntime uiRuntime{};

    ProjectManagerController controller;
    ProjectManagerResult* result = nullptr;
    EditorChromeController chromeController;
    std::string openProjectPathText;
    std::string importProjectPathText;
    std::string scanFolderPathText;
    std::string createParentPathText;
    std::string createProjectNameText;
    std::string searchText;
    std::string selectedProjectGuid;
    std::array<char, kPathBufferSize> openProjectPath{};
    std::array<char, kPathBufferSize> importProjectPath{};
    std::array<char, kPathBufferSize> scanFolderPath{};
    std::array<char, kPathBufferSize> createParentPath{};
    std::array<char, kNameBufferSize> createProjectName{};
    std::array<char, 256> searchBuffer{};
    std::optional<PendingDialog> pendingDialog;
    std::string actionError;
    std::string actionMessage;

    // Surface view model storage. The string_views in RowView/BannerView point
    // into these owning containers; they must outlive the surface call.
    struct SurfaceRowStorage {
        std::string stableId;
        std::string displayName;
        std::string path;
        std::string lastOpenedText;
    };
    struct SurfaceBannerStorage {
        std::string message;
    };
    std::vector<SurfaceRowStorage> surfaceRowStorage;
    std::vector<editor::ui::ProjectManagerRowView> surfaceRows;
    std::vector<SurfaceBannerStorage> surfaceBannerStorage;
    std::vector<editor::ui::ProjectManagerBannerView> surfaceBanners;
    editor::ui::ProjectManagerDialogKind pendingModalKind =
        editor::ui::ProjectManagerDialogKind::None;

    void ResetUiRuntimeState() noexcept {
        imguiInitialized = false;
        fontDpiScale = 1.0F;
        haveLastTime = false;
        iconAtlasInfo = imgui_backend::ImGuiIconAtlasInfo{};
        effectTextures = EditorUiEffectTextureArray{};
        effectTextureCount = 0;
        texturePolicy = ui_runtime::UiTexturePolicyDesc{};
        uiRuntime.Reset();
    }

    [[nodiscard]] auto EnsureImGuiInitialized(app::EngineContext& engine) -> Result<void> {
        if (imguiInitialized) {
            return Result<void>::Ok();
        }
        if (!imgui) {
            imgui = std::make_unique<imgui_backend::ImGuiBackend>();
        }

        auto uiBackend = InitializeEditorProductUiBackend(
            *imgui, engine, setupDesc.framesInFlight.maxFramesInFlight, shaderDir,
            "ProjectManager");
        if (uiBackend.IsErr()) {
            imgui.reset();
            ResetUiRuntimeState();
            return Result<void>::Err(uiBackend.GetError(), std::string(uiBackend.GetMessage()));
        }
        auto uiBackendInfo = uiBackend.Unwrap();
        iconAtlasInfo = uiBackendInfo.iconAtlasInfo;
        effectTextures = uiBackendInfo.effectTextures;
        effectTextureCount = uiBackendInfo.effectTextureCount;
        texturePolicy = uiBackendInfo.texturePolicy;

        ui_runtime::EditorUiRuntimeDesc runtimeDesc{
            .fontResolver = &imgui->GetFontResolver(),
            .iconAtlas =
                ui_runtime::UiIconAtlasDesc{
                    .textureId = iconAtlasInfo.textureId.Pack(),
                    .width = iconAtlasInfo.width,
                    .height = iconAtlasInfo.height,
                },
            .iconManifest = ui_runtime::GeneratedEditorIconManifest(),
            .texturePolicy = texturePolicy,
            .effectTextures = effectTextures.data(),
            .effectTextureCount = effectTextureCount,
            .dpiScale = uiBackendInfo.dpiScale,
        };
        auto runtime = uiRuntime.Initialize(runtimeDesc);
        if (runtime.IsErr()) {
            imgui->Shutdown();
            ResetUiRuntimeState();
            return Result<void>::Err(runtime.GetError(), "ProjectManager UI runtime: " +
                                                             std::string(runtime.GetMessage()));
        }

        fontDpiScale = uiBackendInfo.dpiScale;
        imguiInitialized = true;
        DUCT_LOG_INFO(kLogCategory,
                      "Project Manager ImGui backend initialized (%u frames in flight)",
                      uiBackendInfo.framesInFlight);
        return Result<void>::Ok();
    }

    [[nodiscard]] auto BrowseOpenProject(app::EngineContext& engine) -> Result<void> {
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

    [[nodiscard]] auto DrawCustomChrome(app::EngineContext& engine) -> Result<void> {
        if (!chromeController.IsInitialized() || engine.window == nullptr) {
            return Result<void>::Ok();
        }
        return chromeController.SubmitCustomChromeFrame(*engine.window);
    }

    // Open a recent project and launch the editor. On failure the error is recorded against the
    // recent entry (so its row can surface the failure) instead of being thrown away.
    [[nodiscard]] auto OpenRecentEntry(app::EngineContext& engine,
                                       const editor_project::EditorProjectIndexEntry& entry)
        -> Result<void> {
        actionError.clear();
        actionMessage.clear();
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
        for (const auto& entry : controller.Index().entries) {
            if (core::FormatGuid(entry.projectId) == guid) {
                return &entry;
            }
        }
        return nullptr;
    }

    [[nodiscard]] auto ToModelState(editor_project::EditorProjectIndexEntryState state) noexcept
        -> editor::ui::ProjectManagerRowState {
        switch (state) {
        case editor_project::EditorProjectIndexEntryState::Missing:
            return editor::ui::ProjectManagerRowState::Missing;
        case editor_project::EditorProjectIndexEntryState::Corrupt:
            return editor::ui::ProjectManagerRowState::Corrupt;
        case editor_project::EditorProjectIndexEntryState::Valid:
            break;
        }
        return editor::ui::ProjectManagerRowState::Valid;
    }

    [[nodiscard]] auto BuildSurfaceViewModel() -> editor::ui::ProjectManagerSurfaceViewModel {
        surfaceRowStorage.clear();
        surfaceRows.clear();
        surfaceBannerStorage.clear();
        surfaceBanners.clear();

        const bool indexError =
            controller.IndexState() == ProjectManagerIndexState::IndexError;
        if (!indexError) {
            for (const auto& entry : controller.Index().entries) {
                SurfaceRowStorage storage;
                storage.stableId = core::FormatGuid(entry.projectId);
                storage.displayName = entry.displayName;
                storage.path = entry.projectFilePath.string();
                storage.lastOpenedText = storage.path;
                surfaceRowStorage.push_back(std::move(storage));
                const auto& s = surfaceRowStorage.back();
                surfaceRows.push_back(editor::ui::ProjectManagerRowView{
                    .stableId = s.stableId,
                    .displayName = s.displayName,
                    .path = s.path,
                    .lastOpenedText = s.lastOpenedText,
                    .state = ToModelState(entry.state),
                    .favorite = entry.favorite,
                    .selected = s.stableId == selectedProjectGuid,
                });
            }
        }

        if (indexError) {
            surfaceBannerStorage.push_back(SurfaceBannerStorage{
                .message = "Recent projects are unavailable until the index is repaired. "
                           "Use Reset Index in the action column to rebuild it.",
            });
            surfaceBanners.push_back(editor::ui::ProjectManagerBannerView{
                .kind = editor::ui::ProjectManagerBannerKind::Error,
                .message = surfaceBannerStorage.back().message,
            });
        }
        if (!controller.LastError().empty()) {
            surfaceBannerStorage.push_back(SurfaceBannerStorage{.message = controller.LastError()});
            surfaceBanners.push_back(editor::ui::ProjectManagerBannerView{
                .kind = editor::ui::ProjectManagerBannerKind::Error,
                .message = surfaceBannerStorage.back().message,
            });
        }
        if (!actionError.empty()) {
            surfaceBannerStorage.push_back(SurfaceBannerStorage{.message = actionError});
            surfaceBanners.push_back(editor::ui::ProjectManagerBannerView{
                .kind = editor::ui::ProjectManagerBannerKind::Error,
                .message = surfaceBannerStorage.back().message,
            });
        }
        if (!actionMessage.empty()) {
            surfaceBannerStorage.push_back(SurfaceBannerStorage{.message = actionMessage});
            surfaceBanners.push_back(editor::ui::ProjectManagerBannerView{
                .kind = editor::ui::ProjectManagerBannerKind::Info,
                .message = surfaceBannerStorage.back().message,
            });
        }

        editor::ui::ProjectManagerDialogView dialog{
            .kind = pendingModalKind,
            .projectName = createProjectNameText,
            .projectNameBuffer = createProjectName.data(),
            .projectNameBufferSize = createProjectName.size(),
            .parentFolder = createParentPathText,
            .parentFolderBuffer = createParentPath.data(),
            .parentFolderBufferSize = createParentPath.size(),
            .importProjectPath = importProjectPathText,
            .importProjectPathBuffer = importProjectPath.data(),
            .importProjectPathBufferSize = importProjectPath.size(),
            .scanFolderPath = scanFolderPathText,
            .scanFolderPathBuffer = scanFolderPath.data(),
            .scanFolderPathBufferSize = scanFolderPath.size(),
            .openProjectPath = openProjectPathText,
            .openProjectPathBuffer = openProjectPath.data(),
            .openProjectPathBufferSize = openProjectPath.size(),
        };

        return editor::ui::ProjectManagerSurfaceViewModel{
            .title = "Project Manager",
            .subtitle = "Open a recent project or enter a project path.",
            .searchText = searchText,
            .searchBuffer = searchBuffer.data(),
            .searchBufferSize = searchBuffer.size(),
            .rows = surfaceRows,
            .banners = surfaceBanners,
            .dialog = dialog,
            .indexRepairAvailable = indexError,
        };
    }

    [[nodiscard]] auto HandleSurfaceAction(app::EngineContext& engine,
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
            selectedProjectGuid = action.stableId;
            return Result<void>::Ok();
        case AK::OpenRecent: {
            const auto* entry = FindEntryByGuid(action.stableId);
            if (entry != nullptr) {
                return OpenRecentEntry(engine, *entry);
            }
            return Result<void>::Ok();
        }
        case AK::ToggleFavorite: {
            const auto* entry = FindEntryByGuid(action.stableId);
            if (entry != nullptr) {
                if (auto fav = controller.ToggleFavorite(entry->projectId); fav.IsErr()) {
                    return Result<void>::Err(fav.GetError(), std::string(fav.GetMessage()));
                }
            }
            return Result<void>::Ok();
        }
        case AK::NewProjectRequested:
            pendingModalKind = editor::ui::ProjectManagerDialogKind::NewProject;
            return Result<void>::Ok();
        case AK::ImportProjectRequested:
            pendingModalKind = editor::ui::ProjectManagerDialogKind::ImportProject;
            return Result<void>::Ok();
        case AK::ScanFolderRequested:
            pendingModalKind = editor::ui::ProjectManagerDialogKind::ScanFolder;
            return Result<void>::Ok();
        case AK::OpenPathRequested:
            pendingModalKind = editor::ui::ProjectManagerDialogKind::OpenProjectPath;
            return Result<void>::Ok();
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
            auto created = controller.CreateProject(
                createProjectNameText, std::filesystem::path{createParentPathText});
            if (created.IsOk()) {
                auto createdAction = std::move(created).Unwrap();
                LogProjectManagerIndexWarning("Project create", createdAction.indexWarning);
                result->selectedProject = std::move(createdAction.project);
                engine.applicationControl->RequestQuit();
            } else {
                actionError = std::string(created.GetMessage());
            }
            pendingModalKind = editor::ui::ProjectManagerDialogKind::None;
            return Result<void>::Ok();
        }
        case AK::ImportProjectConfirmed: {
            CopyBufferToText(importProjectPath, importProjectPathText);
            actionError.clear();
            actionMessage.clear();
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
            } else {
                actionError = std::string(imported.GetMessage());
            }
            pendingModalKind = editor::ui::ProjectManagerDialogKind::None;
            return Result<void>::Ok();
        }
        case AK::ScanFolderConfirmed: {
            CopyBufferToText(scanFolderPath, scanFolderPathText);
            actionError.clear();
            actionMessage.clear();
            auto scanned =
                controller.ScanProjectFolder(std::filesystem::path{scanFolderPathText});
            if (scanned.IsOk()) {
                actionMessage = FormatScanResult(std::move(scanned).Unwrap());
            } else {
                actionError = std::string(scanned.GetMessage());
            }
            pendingModalKind = editor::ui::ProjectManagerDialogKind::None;
            return Result<void>::Ok();
        }
        case AK::OpenPathConfirmed: {
            CopyBufferToText(openProjectPath, openProjectPathText);
            actionError.clear();
            actionMessage.clear();
            auto opened =
                controller.OpenProjectPath(std::filesystem::path{openProjectPathText});
            if (opened.IsOk()) {
                auto openAction = std::move(opened).Unwrap();
                LogProjectManagerIndexWarning("Project path open", openAction.indexWarning);
                result->selectedProject = std::move(openAction.project);
                engine.applicationControl->RequestQuit();
            } else {
                actionError = std::string(opened.GetMessage());
            }
            pendingModalKind = editor::ui::ProjectManagerDialogKind::None;
            return Result<void>::Ok();
        }
        case AK::EditSelected: {
            const auto* entry = FindEntryByGuid(action.stableId);
            if (entry != nullptr) {
                return OpenRecentEntry(engine, *entry);
            }
            return Result<void>::Ok();
        }
        case AK::RevealSelected: {
            const auto* entry = FindEntryByGuid(action.stableId);
            if (entry == nullptr) {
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
                return Result<void>::Ok();
            }
            if (auto removed = controller.RemoveRecent(entry->projectId); removed.IsErr()) {
                return Result<void>::Err(removed.GetError(), std::string(removed.GetMessage()));
            }
            selectedProjectGuid.clear();
            actionError.clear();
            actionMessage = "Project removed from the manager.";
            return Result<void>::Ok();
        }
        case AK::ResetIndex:
            if (auto reset = controller.ResetRecentIndex(); reset.IsErr()) {
                actionError = std::string(reset.GetMessage());
            } else {
                actionError.clear();
                actionMessage = "Recent project index reset.";
            }
            return Result<void>::Ok();
        case AK::CloseDialog:
            pendingModalKind = editor::ui::ProjectManagerDialogKind::None;
            return Result<void>::Ok();
        }
        return Result<void>::Ok();
    }

    [[nodiscard]] auto DrawManager(app::EngineContext& engine) -> Result<void> {
        if (engine.applicationControl == nullptr) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "ProjectManager frame requires application control");
        }
        auto advancedDialog = AdvancePendingDialog();
        if (advancedDialog.IsErr()) {
            return advancedDialog;
        }
        auto ui = uiRuntime.CreateDrawContext();
        if (ui.IsErr()) {
            return Result<void>::Err(ui.GetError(), std::string(ui.GetMessage()));
        }

        const ImGuiViewport* viewport = ImGui::GetMainViewport();
        const bool customChrome =
            chromeController.ChromeMode() == platform::WindowChromeMode::CustomEditorChrome;
        const float chromeInset =
            customChrome ? static_cast<float>(chromeController.LayoutTokens().titleBarHeight)
                         : 0.0F;
        ImGui::SetNextWindowPos(ImVec2{viewport->WorkPos.x, viewport->WorkPos.y + chromeInset});
        ImGui::SetNextWindowSize(
            ImVec2{viewport->WorkSize.x, std::max(0.0F, viewport->WorkSize.y - chromeInset)});
        ImGui::Begin("Duct Project Manager", nullptr,
                     ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoCollapse |
                         ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                         ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus);

        auto model = BuildSurfaceViewModel();
        auto surfaceResult = editor::ui::DrawProjectManagerSurface(ui.Unwrap(), model);
        if (surfaceResult.IsErr()) {
            ImGui::End();
            return Result<void>::Err(surfaceResult.GetError(),
                                     std::string(surfaceResult.GetMessage()));
        }
        auto surfaceData = std::move(surfaceResult).Unwrap();
        for (const auto& action : surfaceData.actions) {
            auto handled = HandleSurfaceAction(engine, action);
            if (handled.IsErr()) {
                ImGui::End();
                return handled;
            }
        }

        ImGui::End();
        return DrawCustomChrome(engine);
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
    auto setupValidation =
        render::ValidateRenderSetupDesc(setupDesc, ProjectManagerCapabilities());
    if (setupValidation.IsErr()) {
        return Result<std::unique_ptr<ProjectManagerRenderPath>>::Err(
            setupValidation.GetError(),
            "ProjectManager RenderSetup validation: " + std::string(setupValidation.GetMessage()));
    }
    auto path = std::make_unique<ProjectManagerRenderPath>();
    path->impl_ = std::make_unique<Impl>();

    auto chromeTokens = path->impl_->chromeController.LayoutTokens();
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
    path->impl_->imgui = std::make_unique<imgui_backend::ImGuiBackend>();
    path->impl_->result = desc.result;
    path->impl_->setupDesc = std::move(setupDesc);
    path->impl_->lifecycle = std::move(lifecycleResult).Unwrap();
    auto init = path->impl_->controller.Initialize(std::move(desc.manager));
    if (init.IsErr()) {
        return Result<std::unique_ptr<ProjectManagerRenderPath>>::Err(
            init.GetError(), std::string(init.GetMessage()));
    }

    DUCT_LOG_INFO(kLogCategory, "Project Manager render path created");
    return Result<std::unique_ptr<ProjectManagerRenderPath>>::Ok(std::move(path));
}

auto ProjectManagerRenderPath::Name() const noexcept -> std::string_view {
    return "project_manager";
}

auto ProjectManagerRenderPath::Tick(app::EngineContext& engine) -> Result<void> {
    auto init = impl_->EnsureImGuiInitialized(engine);
    if (init.IsErr()) {
        return init;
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

    auto begin = impl_->imgui->BeginFrame(*engine.window, dt);
    if (begin.IsErr()) {
        return begin;
    }
    EditorImGuiFrameScope imguiFrame{*impl_->imgui, *engine.window, kLogCategory,
                                     "ProjectManager"};

    auto dpiScale = engine.window->GetDisplayScale();
    if (dpiScale.IsErr()) {
        return Result<void>::Err(dpiScale.GetError(), "ProjectManager dpi scale: " +
                                                          std::string(dpiScale.GetMessage()));
    }
    if (std::abs(dpiScale.Unwrap() - impl_->fontDpiScale) > 0.01F) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "ProjectManager dpi scale changed after ImGui font atlas initialization");
    }

    auto draw = impl_->DrawManager(engine);
    if (draw.IsErr()) {
        return draw;
    }

    return imguiFrame.End();
}

auto ProjectManagerRenderPath::BuildFrameGraph(app::RenderPathFrameContext& context)
    -> Result<void> {
    if (!impl_->imguiInitialized || !impl_->imgui) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ProjectManager frame graph requested before ImGui init");
    }

    auto& builder = context.frameGraph.GetBuilder();
    if (!context.renderFrameResource.has_value()) {
        return Result<void>::Err(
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

    auto pass = builder.BeginPass(
        "project_manager_swapchain", frame_graph::PassType::Graphics,
        [this, renderFrameSlot](frame_graph::ExecuteContext& ctx) -> Result<void> {
            auto swapchainResult = ctx.device.GetSwapchain();
            if (swapchainResult.IsErr()) {
                return Result<void>::Err(swapchainResult.GetError(),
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
                return begin;
            }
            auto render = impl_->imgui->Render(ctx.commandList, renderFrameSlot);
            if (render.IsErr()) {
                (void)ctx.commandList.EndRendering();
                return render;
            }
            return ctx.commandList.EndRendering();
        });
    if (pass.IsErr()) {
        return pass;
    }
    return builder.SetColorAttachment(backbuffer, rhi::LoadOp::Clear, rhi::StoreOp::Store);
}

void ProjectManagerRenderPath::OnFramebufferResized(app::EngineContext& /*engine*/,
                                                     std::uint32_t /*width*/,
                                                     std::uint32_t /*height*/) {}

void ProjectManagerRenderPath::Shutdown(app::EngineContext& /*engine*/) {
    if (impl_->imgui && impl_->imguiInitialized) {
        impl_->imgui->Shutdown();
    }
    impl_->imgui.reset();
    impl_->activeToken.reset();
    impl_->activeFrameResource.reset();
    impl_->retirementWaiter.Reset();
    impl_->ResetUiRuntimeState();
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
    auto abort = impl_->lifecycle->Abort(*impl_->activeToken, reason);
    impl_->activeToken.reset();
    const auto frameResource = impl_->activeFrameResource;
    impl_->activeFrameResource.reset();
    auto retire = impl_->lifecycle->RetireFrame(impl_->activeSerial);
    auto fence =
        frameResource.has_value()
            ? impl_->retirementWaiter.TrackSubmittedFrame(impl_->activeSerial, *frameResource)
            : impl_->lifecycle->MarkGpuFenceRetired(impl_->activeSerial);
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
    auto retire = impl_->lifecycle->RetireFrame(impl_->activeSerial);
    impl_->activeToken.reset();
    impl_->activeFrameResource.reset();
    if (retire.IsErr()) {
        return retire;
    }
    return impl_->lifecycle->MarkGpuFenceRetired(impl_->activeSerial);
}

auto ProjectManagerRenderPath::NotifySubmittedRenderFrameDeviceLost(std::string_view message)
    -> Result<void> {
    if (!impl_->activeToken.has_value()) {
        return Result<void>::Ok();
    }
    auto notify = impl_->lifecycle->NotifyDeviceLost(std::string(message));
    impl_->activeToken.reset();
    impl_->activeFrameResource.reset();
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
    return impl_->lifecycle->Present();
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

    if (!impl_->imguiInitialized) {
        return Result<ER>::Ok(ER::PassThrough);
    }
    auto processed = impl_->imgui->ProcessEvent(event);
    if (processed.IsErr()) {
        return Result<ER>::Err(processed.GetError(), std::string(processed.GetMessage()));
    }

    switch (event.type) {
    case ET::Quit:
    case ET::WindowClose:
    case ET::WindowFramebufferResize:
        return Result<ER>::Ok(ER::PassThrough);
    default:
        break;
    }

    if (impl_->imgui->WantCaptureMouse() || impl_->imgui->WantCaptureKeyboard()) {
        return Result<ER>::Ok(ER::Consumed);
    }
    return Result<ER>::Ok(ER::PassThrough);
}

} // namespace duct::editor
