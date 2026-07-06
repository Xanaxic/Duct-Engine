#include "project_launcher_render_path.h"

#include "editor-app/app/render/editor_imgui_frame_scope.h"
#include "editor-app/app/render/editor_product_ui_backend.h"
#include "editor-app/app/render/editor_ui_runtime_assets.h"
#include "editor-app/app/workbench/chrome/editor_chrome_controller.h"
#include "project_launcher_dialogs.h"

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
#include "engine/ui/dgui/dgui_context.h"
#include "engine/ui/dgui/dgui_widgets.h"
#include "engine/ui/editor_widgets/duct_button.h"
#include "engine/ui/editor_widgets/duct_feedback.h"
#include "engine/ui/editor_widgets/duct_panel_shell.h"
#include "engine/ui/editor_widgets/duct_project_widgets.h"
#include "engine/ui/imgui_backend/imgui_backend.h"
#include "engine/ui/ui_runtime/generated/editor_icon_manifest.generated.h"
#include "engine/ui/ui_runtime/ui_runtime.h"

#include <imgui.h>

#include <algorithm>
#include <array>
#include <cctype>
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

constexpr log::Category kLogCategory{"ProjectLauncher"};
constexpr std::size_t kPathBufferSize = 1024;
constexpr std::size_t kNameBufferSize = 128;
constexpr render::OwnerThreadToken kProjectLauncherRenderOwner{1};
constexpr std::uint32_t kProjectLauncherFramesInFlight = 2;

// Godot-style launcher layout constants.
constexpr float kActionColumnWidth = 168.0F;
constexpr float kModalContentWidth = 420.0F;
constexpr const char* kNewProjectModalId = "New Project##launcher_new";
constexpr const char* kImportModalId = "Import Project##launcher_import";
constexpr const char* kScanModalId = "Scan Folder##launcher_scan";
constexpr const char* kOpenPathModalId = "Open Project##launcher_open";

[[nodiscard]] auto DefaultLauncherChromeMode() noexcept -> platform::WindowChromeMode {
#if defined(DUCT_PLATFORM_WINDOWS)
    return platform::WindowChromeMode::CustomEditorChrome;
#else
    return platform::WindowChromeMode::NativeDecorated;
#endif
}

[[nodiscard]] auto ValidateLauncherContext(const app::EngineContext& context) -> Result<void> {
    if (context.window == nullptr || context.vfs == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ProjectLauncher requires window and VFS services");
    }
    return app::ValidateRenderDeviceContext(context);
}

[[nodiscard]] auto ProjectLauncherCapabilities() -> std::vector<render::RenderCapability> {
    return {
        render::RenderCapability::SwapchainOutput,
        render::RenderCapability::FrameGraphBuild,
    };
}

[[nodiscard]] auto BuildProjectLauncherOutputSet(app::EngineContext& engine)
    -> Result<render::RenderOutputSetDesc> {
    if (engine.rhiDevice == nullptr) {
        return Result<render::RenderOutputSetDesc>::Err(
            ErrorCode::InvalidData, "ProjectLauncher setup requires an RHI device");
    }
    auto swapchainResult = engine.rhiDevice->GetSwapchain();
    if (swapchainResult.IsErr()) {
        return Result<render::RenderOutputSetDesc>::Err(
            swapchainResult.GetError(),
            "ProjectLauncher swapchain query failed: " + std::string(swapchainResult.GetMessage()));
    }
    const auto& swapchain = swapchainResult.Unwrap().get();
    render::RenderOutputSetDesc outputSet;
    outputSet.outputs.push_back(render::RenderOutputDesc{
        .outputId = render::RenderOutputId{"project_launcher.swapchain"},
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

[[nodiscard]] auto BuildProjectLauncherSetupDesc(app::EngineContext& engine)
    -> Result<render::RenderSetupDesc> {
    auto outputSetResult = BuildProjectLauncherOutputSet(engine);
    if (outputSetResult.IsErr()) {
        return Result<render::RenderSetupDesc>::Err(outputSetResult.GetError(),
                                                    std::string(outputSetResult.GetMessage()));
    }
    render::RenderSetupDesc desc;
    desc.pipelineId = render::RenderPipelineId{"duct.editor.project_launcher.migration"};
    desc.outputSet = std::move(outputSetResult).Unwrap();
    desc.capabilityRequest.required = {
        render::RenderCapability::SwapchainOutput,
        render::RenderCapability::FrameGraphBuild,
    };
    desc.framesInFlight = render::FramesInFlightConfig{
        .maxFramesInFlight = kProjectLauncherFramesInFlight, .cpuSubmitLead = 1};
    desc.backPressurePolicy = render::FrameBackPressurePolicy::WaitForRetirement;
    desc.ownerThreadPolicy = render::OwnerThreadAccessPolicy::SingleOwnerThread;
    desc.pacing =
        render::FramePacingPolicy{.maxQueuedPresents = 1, .ownsInterpolationAlpha = false};
    desc.setupName = "project_launcher_ui_only_migration";
    return Result<render::RenderSetupDesc>::Ok(std::move(desc));
}

[[nodiscard]] auto ToRowState(editor_project::EditorProjectIndexEntryState state) noexcept
    -> editor_widgets::DuctProjectRowState {
    switch (state) {
    case editor_project::EditorProjectIndexEntryState::Missing:
        return editor_widgets::DuctProjectRowState::Missing;
    case editor_project::EditorProjectIndexEntryState::Corrupt:
        return editor_widgets::DuctProjectRowState::Corrupt;
    case editor_project::EditorProjectIndexEntryState::Valid:
        break;
    }
    return editor_widgets::DuctProjectRowState::Valid;
}

[[nodiscard]] auto ToLowerAscii(std::string_view value) -> std::string {
    std::string out{value};
    std::transform(out.begin(), out.end(), out.begin(),
                   [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
    return out;
}

[[nodiscard]] auto MatchesSearch(const editor_project::EditorProjectIndexEntry& entry,
                                 std::string_view needleLower) -> bool {
    if (needleLower.empty()) {
        return true;
    }
    const std::string display = ToLowerAscii(entry.displayName);
    if (display.find(needleLower) != std::string::npos) {
        return true;
    }
    const std::string path = ToLowerAscii(entry.projectFilePath.string());
    return path.find(needleLower) != std::string::npos;
}

[[nodiscard]] auto FormatScanResult(const ProjectLauncherScanResult& result) -> std::string {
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

struct ProjectLauncherRenderPath::Impl {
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

    ProjectLauncherController controller;
    ProjectLauncherResult* result = nullptr;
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
            "ProjectLauncher");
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
            return Result<void>::Err(runtime.GetError(), "ProjectLauncher UI runtime: " +
                                                             std::string(runtime.GetMessage()));
        }

        fontDpiScale = uiBackendInfo.dpiScale;
        imguiInitialized = true;
        DUCT_LOG_INFO(kLogCategory,
                      "Project Launcher ImGui backend initialized (%u frames in flight)",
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

    [[nodiscard]] auto FindSelectedEntry() const
        -> const editor_project::EditorProjectIndexEntry* {
        if (selectedProjectGuid.empty()) {
            return nullptr;
        }
        for (const auto& entry : controller.Index().entries) {
            if (core::FormatGuid(entry.projectId) == selectedProjectGuid) {
                return &entry;
            }
        }
        return nullptr;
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
            LogProjectLauncherIndexWarning("Recent project open", action.indexWarning);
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

    // Left pane: the scrollable project list that occupies the bulk of the launcher. A single click
    // selects a row; a double click on a valid project opens it. The favorite (pin) action is the
    // only inline row action; every other operation lives in the right-hand action column.
    [[nodiscard]] auto DrawProjectList(app::EngineContext& engine,
                                       const ui_runtime::UiDrawContext& uiCtx,
                                       const std::string& searchNeedle) -> Result<void> {
        if (controller.IndexState() == ProjectLauncherIndexState::IndexError) {
            ImGui::TextWrapped(
                "Recent projects are unavailable until the index is repaired. Use Reset Index in "
                "the action column to rebuild it.");
            return Result<void>::Ok();
        }

        const float rowWidth = ImGui::GetContentRegionAvail().x;
        if (controller.Index().entries.empty()) {
            auto empty = editor_widgets::DuctEmptyState(
                uiCtx, editor_widgets::DuctEmptyStateDesc{
                           .iconRole = imgui_theme::EditorIconRole::History,
                           .title = "No recent projects",
                           .detail = "Use New Project, Import, or Open to get started.",
                           .width = rowWidth,
                       });
            if (empty.IsErr()) {
                return Result<void>::Err(empty.GetError(), std::string(empty.GetMessage()));
            }
            return Result<void>::Ok();
        }

        std::size_t matchCount = 0;
        for (const auto& entry : controller.Index().entries) {
            if (!MatchesSearch(entry, searchNeedle)) {
                continue;
            }
            ++matchCount;
            const std::string pathText = entry.projectFilePath.string();
            const std::string rowId = core::FormatGuid(entry.projectId);
            const bool isSelected = rowId == selectedProjectGuid;
            const bool isValid =
                entry.state == editor_project::EditorProjectIndexEntryState::Valid;

            ImGui::PushID(rowId.c_str());
            auto row = editor_widgets::DuctProjectRow(
                uiCtx, editor_widgets::DuctProjectRowDesc{
                           .displayName = entry.displayName.c_str(),
                           .path = pathText.c_str(),
                           .state = ToRowState(entry.state),
                           .favorite = entry.favorite,
                           .lastOpenedText = pathText.c_str(),
                           .selected = isSelected,
                           .disabled = false,
                           .favoriteActionId = editor_widgets::DuctWidgetActionId{1},
                           .width = std::max(0.0F, rowWidth - 56.0F),
                       });
            if (row.IsErr()) {
                ImGui::PopID();
                return Result<void>::Err(row.GetError(), std::string(row.GetMessage()));
            }
            const auto rowResult = row.Unwrap();
            if (editor_widgets::IsValid(rowResult.clickedActionId)) {
                if (auto fav = controller.ToggleFavorite(entry.projectId); fav.IsErr()) {
                    ImGui::PopID();
                    return Result<void>::Err(fav.GetError(), std::string(fav.GetMessage()));
                }
                ImGui::PopID();
                break;
            }
            if (rowResult.clicked) {
                selectedProjectGuid = rowId;
            }
            if (rowResult.hovered && isValid &&
                ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                selectedProjectGuid = rowId;
                auto opened = OpenRecentEntry(engine, entry);
                if (opened.IsErr()) {
                    ImGui::PopID();
                    return opened;
                }
                ImGui::PopID();
                break;
            }
            ImGui::PopID();
        }

        if (matchCount == 0) {
            ImGui::TextDisabled("No projects match your search.");
        }
        return Result<void>::Ok();
    }

    // Right pane: a fixed-width column of actions. Global actions (New/Import/Scan/Open) open
    // modals; the remaining actions operate on the currently selected project row.
    [[nodiscard]] auto DrawActionColumn(app::EngineContext& engine,
                                        const ui_runtime::UiDrawContext& uiCtx) -> Result<void> {
        const float columnWidth = ImGui::GetContentRegionAvail().x;
        const auto stacked = [columnWidth](const char* label,
                                           editor_widgets::DuctButtonVariant variant,
                                           bool disabled) {
            return editor_widgets::DuctButtonDesc{
                .label = label,
                .variant = variant,
                .state = disabled ? editor_widgets::DuctButtonStateFlags::Disabled
                                  : editor_widgets::DuctButtonStateFlags::None,
                .width = columnWidth,
            };
        };
        const auto emit = [&](const char* label, editor_widgets::DuctButtonVariant variant,
                              bool disabled, bool& clickedOut) -> Result<void> {
            auto button = editor_widgets::DuctTextButton(uiCtx, stacked(label, variant, disabled));
            if (button.IsErr()) {
                return Result<void>::Err(button.GetError(), std::string(button.GetMessage()));
            }
            clickedOut = !disabled && button.Unwrap().clicked;
            return Result<void>::Ok();
        };

        // Copy the selected entry so subsequent index mutations (remove/refresh) can never leave us
        // dereferencing a dangling pointer within this frame.
        const auto* selectedPtr = FindSelectedEntry();
        const bool hasSelection = selectedPtr != nullptr;
        editor_project::EditorProjectIndexEntry selected{};
        if (hasSelection) {
            selected = *selectedPtr;
        }
        const bool canOpenSelection =
            hasSelection &&
            selected.state == editor_project::EditorProjectIndexEntryState::Valid;

        bool newClicked = false;
        bool importClicked = false;
        bool scanClicked = false;
        bool openPathClicked = false;
        if (auto r = emit("New Project", editor_widgets::DuctButtonVariant::Primary, false,
                          newClicked);
            r.IsErr()) {
            return r;
        }
        if (auto r = emit("Import", editor_widgets::DuctButtonVariant::Secondary, false,
                          importClicked);
            r.IsErr()) {
            return r;
        }
        if (auto r = emit("Scan", editor_widgets::DuctButtonVariant::Secondary, false, scanClicked);
            r.IsErr()) {
            return r;
        }
        if (auto r = emit("Open Path", editor_widgets::DuctButtonVariant::Secondary, false,
                          openPathClicked);
            r.IsErr()) {
            return r;
        }
        if (newClicked) {
            ImGui::OpenPopup(kNewProjectModalId);
        }
        if (importClicked) {
            ImGui::OpenPopup(kImportModalId);
        }
        if (scanClicked) {
            ImGui::OpenPopup(kScanModalId);
        }
        if (openPathClicked) {
            ImGui::OpenPopup(kOpenPathModalId);
        }

        ImGui::Separator();

        bool editClicked = false;
        bool revealClicked = false;
        bool refreshClicked = false;
        bool favoriteClicked = false;
        bool removeClicked = false;
        if (auto r = emit("Edit", editor_widgets::DuctButtonVariant::Primary, !canOpenSelection,
                          editClicked);
            r.IsErr()) {
            return r;
        }
        if (auto r = emit("Reveal", editor_widgets::DuctButtonVariant::Secondary, !hasSelection,
                          revealClicked);
            r.IsErr()) {
            return r;
        }
        if (auto r = emit("Refresh", editor_widgets::DuctButtonVariant::Secondary, !hasSelection,
                          refreshClicked);
            r.IsErr()) {
            return r;
        }
        if (auto r = emit(selected.favorite ? "Unpin" : "Pin",
                          editor_widgets::DuctButtonVariant::Secondary, !hasSelection,
                          favoriteClicked);
            r.IsErr()) {
            return r;
        }
        if (auto r = emit("Remove", editor_widgets::DuctButtonVariant::Danger, !hasSelection,
                          removeClicked);
            r.IsErr()) {
            return r;
        }

        if (editClicked) {
            auto opened = OpenRecentEntry(engine, selected);
            if (opened.IsErr()) {
                return opened;
            }
        }
        if (revealClicked) {
            auto root = controller.ProjectRootForReveal(selected.projectId);
            if (root.IsErr()) {
                actionError = std::string(root.GetMessage());
            } else if (auto revealed = platform::RevealPathInFileManager(root.Unwrap());
                       revealed.IsErr()) {
                actionError = std::string(revealed.GetMessage());
            } else {
                actionError.clear();
                actionMessage = "Project location opened.";
            }
        }
        if (refreshClicked) {
            if (auto refreshed = controller.RefreshProjectStatus(selected.projectId);
                refreshed.IsErr()) {
                actionError = std::string(refreshed.GetMessage());
            } else {
                actionError.clear();
                actionMessage = "Project status refreshed.";
            }
        }
        if (favoriteClicked) {
            if (auto fav = controller.ToggleFavorite(selected.projectId); fav.IsErr()) {
                return Result<void>::Err(fav.GetError(), std::string(fav.GetMessage()));
            }
        }
        if (removeClicked) {
            if (auto removed = controller.RemoveRecent(selected.projectId); removed.IsErr()) {
                return Result<void>::Err(removed.GetError(), std::string(removed.GetMessage()));
            }
            selectedProjectGuid.clear();
            actionError.clear();
            actionMessage = "Project removed from the manager.";
        }

        if (controller.IndexState() == ProjectLauncherIndexState::IndexError) {
            ImGui::Separator();
            bool resetClicked = false;
            if (auto r = emit("Reset Index", editor_widgets::DuctButtonVariant::Danger, false,
                              resetClicked);
                r.IsErr()) {
                return r;
            }
            if (resetClicked) {
                if (auto reset = controller.ResetRecentIndex(); reset.IsErr()) {
                    actionError = std::string(reset.GetMessage());
                } else {
                    actionError.clear();
                    actionMessage = "Recent project index reset.";
                }
            }
        }
        return Result<void>::Ok();
    }

    struct ModalPathFieldDesc {
        const char* label = nullptr;
        const char* inputId = nullptr;
        const char* browseId = nullptr;
    };

    // A single labelled path input row with a trailing Browse button, shared by every modal.
    template <std::size_t Size>
    [[nodiscard]] auto DrawModalPathField(const ModalPathFieldDesc& field,
                                          std::array<char, Size>& buffer, std::string& text,
                                          app::EngineContext& engine,
                                          Result<void> (Impl::*browse)(app::EngineContext&))
        -> Result<void> {
        ImGui::TextUnformatted(field.label);
        ImGui::SetNextItemWidth(std::max(0.0F, kModalContentWidth - 96.0F));
        if (ImGui::InputText(field.inputId, buffer.data(), buffer.size())) {
            CopyBufferToText(buffer, text);
        }
        ImGui::SameLine();
        ImGui::PushID(field.browseId);
        const bool browseClicked = ImGui::Button("Browse");
        ImGui::PopID();
        if (browseClicked) {
            return (this->*browse)(engine);
        }
        return Result<void>::Ok();
    }

    // Modal dialogs for the global actions. Kept out of the main body so the launcher window stays
    // a clean list-plus-actions surface; only one modal is ever open at a time.
    [[nodiscard]] auto DrawModals(app::EngineContext& engine,
                                  const ui_runtime::UiDrawContext& uiCtx) -> Result<void> {
        ImGui::SetNextWindowSize(ImVec2{kModalContentWidth + 32.0F, 0.0F}, ImGuiCond_Appearing);
        if (ImGui::BeginPopupModal(kNewProjectModalId, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
            ImGui::TextUnformatted("Project name");
            ImGui::SetNextItemWidth(kModalContentWidth);
            if (ImGui::InputText("##modal_project_name", createProjectName.data(),
                                 createProjectName.size())) {
                CopyBufferToText(createProjectName, createProjectNameText);
            }
            if (auto field = DrawModalPathField(
                    ModalPathFieldDesc{.label = "Parent folder",
                                       .inputId = "##modal_parent_folder",
                                       .browseId = "modal_browse_parent"},
                    createParentPath, createParentPathText, engine, &Impl::BrowseCreateParent);
                field.IsErr()) {
                ImGui::EndPopup();
                return field;
            }
            ImGui::Separator();
            auto createButton = editor_widgets::DuctTextButton(
                uiCtx, editor_widgets::DuctButtonDesc{
                           .label = "Create",
                           .variant = editor_widgets::DuctButtonVariant::Primary,
                       });
            if (createButton.IsErr()) {
                ImGui::EndPopup();
                return Result<void>::Err(createButton.GetError(),
                                         std::string(createButton.GetMessage()));
            }
            if (createButton.Unwrap().clicked) {
                actionError.clear();
                actionMessage.clear();
                auto created = controller.CreateProject(
                    createProjectNameText, std::filesystem::path{createParentPathText});
                if (created.IsOk()) {
                    auto action = std::move(created).Unwrap();
                    LogProjectLauncherIndexWarning("Project create", action.indexWarning);
                    result->selectedProject = std::move(action.project);
                    engine.applicationControl->RequestQuit();
                } else {
                    actionError = std::string(created.GetMessage());
                }
                ImGui::CloseCurrentPopup();
            }
            ImGui::SameLine();
            if (ImGui::Button("Cancel")) {
                ImGui::CloseCurrentPopup();
            }
            ImGui::EndPopup();
        }

        ImGui::SetNextWindowSize(ImVec2{kModalContentWidth + 32.0F, 0.0F}, ImGuiCond_Appearing);
        if (ImGui::BeginPopupModal(kImportModalId, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
            if (auto field = DrawModalPathField(
                    ModalPathFieldDesc{.label = "Project path (.ductproj)",
                                       .inputId = "##modal_import_path",
                                       .browseId = "modal_browse_import"},
                    importProjectPath, importProjectPathText, engine, &Impl::BrowseImportProject);
                field.IsErr()) {
                ImGui::EndPopup();
                return field;
            }
            ImGui::Separator();
            auto importButton = editor_widgets::DuctTextButton(
                uiCtx, editor_widgets::DuctButtonDesc{
                           .label = "Import",
                           .variant = editor_widgets::DuctButtonVariant::Primary,
                       });
            if (importButton.IsErr()) {
                ImGui::EndPopup();
                return Result<void>::Err(importButton.GetError(),
                                         std::string(importButton.GetMessage()));
            }
            if (importButton.Unwrap().clicked) {
                actionError.clear();
                actionMessage.clear();
                auto imported =
                    controller.ImportProjectPath(std::filesystem::path{importProjectPathText});
                if (imported.IsOk()) {
                    auto action = std::move(imported).Unwrap();
                    LogProjectLauncherIndexWarning("Project import", action.indexWarning);
                    actionMessage = "Project imported: " + action.project.name;
                    if (!action.indexWarning.empty()) {
                        actionMessage += ". ";
                        actionMessage += action.indexWarning;
                    }
                } else {
                    actionError = std::string(imported.GetMessage());
                }
                ImGui::CloseCurrentPopup();
            }
            ImGui::SameLine();
            if (ImGui::Button("Cancel")) {
                ImGui::CloseCurrentPopup();
            }
            ImGui::EndPopup();
        }

        ImGui::SetNextWindowSize(ImVec2{kModalContentWidth + 32.0F, 0.0F}, ImGuiCond_Appearing);
        if (ImGui::BeginPopupModal(kScanModalId, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
            if (auto field = DrawModalPathField(
                    ModalPathFieldDesc{.label = "Scan folder",
                                       .inputId = "##modal_scan_folder",
                                       .browseId = "modal_browse_scan"},
                    scanFolderPath, scanFolderPathText, engine, &Impl::BrowseScanFolder);
                field.IsErr()) {
                ImGui::EndPopup();
                return field;
            }
            ImGui::Separator();
            auto scanButton = editor_widgets::DuctTextButton(
                uiCtx, editor_widgets::DuctButtonDesc{
                           .label = "Scan",
                           .variant = editor_widgets::DuctButtonVariant::Primary,
                       });
            if (scanButton.IsErr()) {
                ImGui::EndPopup();
                return Result<void>::Err(scanButton.GetError(),
                                         std::string(scanButton.GetMessage()));
            }
            if (scanButton.Unwrap().clicked) {
                actionError.clear();
                actionMessage.clear();
                auto scanned =
                    controller.ScanProjectFolder(std::filesystem::path{scanFolderPathText});
                if (scanned.IsOk()) {
                    actionMessage = FormatScanResult(std::move(scanned).Unwrap());
                } else {
                    actionError = std::string(scanned.GetMessage());
                }
                ImGui::CloseCurrentPopup();
            }
            ImGui::SameLine();
            if (ImGui::Button("Cancel")) {
                ImGui::CloseCurrentPopup();
            }
            ImGui::EndPopup();
        }

        ImGui::SetNextWindowSize(ImVec2{kModalContentWidth + 32.0F, 0.0F}, ImGuiCond_Appearing);
        if (ImGui::BeginPopupModal(kOpenPathModalId, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
            if (auto field = DrawModalPathField(
                    ModalPathFieldDesc{.label = "Project path (.ductproj)",
                                       .inputId = "##modal_open_path",
                                       .browseId = "modal_browse_open"},
                    openProjectPath, openProjectPathText, engine, &Impl::BrowseOpenProject);
                field.IsErr()) {
                ImGui::EndPopup();
                return field;
            }
            ImGui::Separator();
            auto openButton = editor_widgets::DuctTextButton(
                uiCtx, editor_widgets::DuctButtonDesc{
                           .label = "Open",
                           .variant = editor_widgets::DuctButtonVariant::Primary,
                       });
            if (openButton.IsErr()) {
                ImGui::EndPopup();
                return Result<void>::Err(openButton.GetError(),
                                         std::string(openButton.GetMessage()));
            }
            if (openButton.Unwrap().clicked) {
                actionError.clear();
                actionMessage.clear();
                auto opened =
                    controller.OpenProjectPath(std::filesystem::path{openProjectPathText});
                if (opened.IsOk()) {
                    auto action = std::move(opened).Unwrap();
                    LogProjectLauncherIndexWarning("Project path open", action.indexWarning);
                    result->selectedProject = std::move(action.project);
                    engine.applicationControl->RequestQuit();
                } else {
                    actionError = std::string(opened.GetMessage());
                }
                ImGui::CloseCurrentPopup();
            }
            ImGui::SameLine();
            if (ImGui::Button("Cancel")) {
                ImGui::CloseCurrentPopup();
            }
            ImGui::EndPopup();
        }
        return Result<void>::Ok();
    }

    [[nodiscard]] auto DrawLauncher(app::EngineContext& engine) -> Result<void> {
        if (engine.applicationControl == nullptr) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "ProjectLauncher frame requires application control");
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
        ImGui::Begin("Duct Project Launcher", nullptr,
                     ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoCollapse |
                         ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                         ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus);

        const float contentWidth = ImGui::GetContentRegionAvail().x;
        const auto header = editor_widgets::DuctPanelHeader(
            ui.Unwrap(), editor_widgets::DuctPanelHeaderDesc{
                             .title = "Project Launcher",
                             .subtitle = "Open a recent project or enter a project path.",
                             .hasLeadingIcon = true,
                             .leadingIconRole = imgui_theme::EditorIconRole::DuctLogo,
                             .width = contentWidth,
                         });
        if (header.IsErr()) {
            ImGui::End();
            return Result<void>::Err(header.GetError(), std::string(header.GetMessage()));
        }

        if (!controller.LastError().empty()) {
            auto banner = editor_widgets::DuctFeedbackBanner(
                ui.Unwrap(), editor_widgets::DuctFeedbackBannerDesc{
                                 .kind = editor_widgets::DuctFeedbackKind::Error,
                                 .message = controller.LastError().c_str(),
                                 .width = contentWidth,
                             });
            if (banner.IsErr()) {
                ImGui::End();
                return Result<void>::Err(banner.GetError(), std::string(banner.GetMessage()));
            }
        }
        if (!actionError.empty()) {
            auto banner = editor_widgets::DuctFeedbackBanner(
                ui.Unwrap(), editor_widgets::DuctFeedbackBannerDesc{
                                 .kind = editor_widgets::DuctFeedbackKind::Error,
                                 .message = actionError.c_str(),
                                 .width = contentWidth,
                             });
            if (banner.IsErr()) {
                ImGui::End();
                return Result<void>::Err(banner.GetError(), std::string(banner.GetMessage()));
            }
        }
        if (!actionMessage.empty()) {
            auto banner = editor_widgets::DuctFeedbackBanner(
                ui.Unwrap(), editor_widgets::DuctFeedbackBannerDesc{
                                 .kind = editor_widgets::DuctFeedbackKind::Info,
                                 .message = actionMessage.c_str(),
                                 .width = contentWidth,
                             });
            if (banner.IsErr()) {
                ImGui::End();
                return Result<void>::Err(banner.GetError(), std::string(banner.GetMessage()));
            }
        }

        auto dguiContext = dgui::BeginDguiFrame(ui.Unwrap());
        if (dguiContext.IsErr()) {
            ImGui::End();
            return Result<void>::Err(dguiContext.GetError(), std::string(dguiContext.GetMessage()));
        }
        auto search =
            dgui::SearchBox(dguiContext.Unwrap(), dgui::DguiSearchBoxDesc{
                                                      .label = "Search projects",
                                                      .buffer = searchBuffer.data(),
                                                      .bufferSize = searchBuffer.size(),
                                                      .placeholder = "Search projects",
                                                      .width = contentWidth,
                                                  });
        if (search.IsErr()) {
            ImGui::End();
            return Result<void>::Err(search.GetError(), std::string(search.GetMessage()));
        }
        CopyBufferToText(searchBuffer, searchText);
        const std::string searchNeedle = ToLowerAscii(searchText);

        ImGui::Separator();

        // Godot-style body: a project list that fills the remaining space on the left, and a
        // fixed-width action column on the right. The list is the primary surface; every action
        // lives in the column or a modal instead of being interleaved into each row.
        const float bodyHeight = ImGui::GetContentRegionAvail().y;
        Result<void> listResult = Result<void>::Ok();
        if (ImGui::BeginChild(
                "launcher_project_list",
                ImVec2{std::max(0.0F, contentWidth - kActionColumnWidth - 8.0F), bodyHeight},
                ImGuiChildFlags_Borders)) {
            listResult = DrawProjectList(engine, ui.Unwrap(), searchNeedle);
        }
        ImGui::EndChild();
        if (listResult.IsErr()) {
            ImGui::End();
            return listResult;
        }

        ImGui::SameLine();

        Result<void> columnResult = Result<void>::Ok();
        if (ImGui::BeginChild("launcher_action_column", ImVec2{kActionColumnWidth, bodyHeight})) {
            columnResult = DrawActionColumn(engine, ui.Unwrap());
        }
        ImGui::EndChild();
        if (columnResult.IsErr()) {
            ImGui::End();
            return columnResult;
        }

        auto modalResult = DrawModals(engine, ui.Unwrap());
        if (modalResult.IsErr()) {
            ImGui::End();
            return modalResult;
        }

        ImGui::End();
        return DrawCustomChrome(engine);
    }
};

ProjectLauncherRenderPath::ProjectLauncherRenderPath() noexcept = default;
ProjectLauncherRenderPath::~ProjectLauncherRenderPath() = default;

auto ProjectLauncherRenderPath::Create(app::EngineContext& context, const std::string& shaderDir,
                                       ProjectLauncherRenderPathDesc desc)
    -> Result<std::unique_ptr<ProjectLauncherRenderPath>> {
    auto validate = ValidateLauncherContext(context);
    if (validate.IsErr()) {
        return Result<std::unique_ptr<ProjectLauncherRenderPath>>::Err(
            validate.GetError(), std::string(validate.GetMessage()));
    }
    if (desc.result == nullptr) {
        return Result<std::unique_ptr<ProjectLauncherRenderPath>>::Err(
            ErrorCode::InvalidData, "ProjectLauncher result sink is null");
    }
    auto setupDescResult = BuildProjectLauncherSetupDesc(context);
    if (setupDescResult.IsErr()) {
        return Result<std::unique_ptr<ProjectLauncherRenderPath>>::Err(
            setupDescResult.GetError(),
            "ProjectLauncher RenderSetup: " + std::string(setupDescResult.GetMessage()));
    }
    auto setupDesc = std::move(setupDescResult).Unwrap();
    auto setupValidation =
        render::ValidateRenderSetupDesc(setupDesc, ProjectLauncherCapabilities());
    if (setupValidation.IsErr()) {
        return Result<std::unique_ptr<ProjectLauncherRenderPath>>::Err(
            setupValidation.GetError(),
            "ProjectLauncher RenderSetup validation: " + std::string(setupValidation.GetMessage()));
    }
    auto path = std::make_unique<ProjectLauncherRenderPath>();
    path->impl_ = std::make_unique<Impl>();

    auto chromeTokens = path->impl_->chromeController.LayoutTokens();
    chromeTokens.dragWidth = std::numeric_limits<std::int32_t>::max();
    auto chromeTokensResult = path->impl_->chromeController.SetLayoutTokens(chromeTokens);
    if (chromeTokensResult.IsErr()) {
        return Result<std::unique_ptr<ProjectLauncherRenderPath>>::Err(
            chromeTokensResult.GetError(),
            "ProjectLauncher chrome layout: " + std::string(chromeTokensResult.GetMessage()));
    }

    editor_framework::EditorWindowSettings windowSettings;
    windowSettings.chromeMode = DefaultLauncherChromeMode();
    auto chrome = path->impl_->chromeController.Initialize(*context.window, windowSettings);
    if (chrome.IsErr()) {
        return Result<std::unique_ptr<ProjectLauncherRenderPath>>::Err(
            chrome.GetError(), "ProjectLauncher chrome: " + std::string(chrome.GetMessage()));
    }

    auto lifecycleResult = render::RenderFrameLifecycle::Create(render::RenderFrameLifecycleDesc{
        .framesInFlight = setupDesc.framesInFlight,
        .backPressurePolicy = setupDesc.backPressurePolicy,
        .ownerThreadPolicy = setupDesc.ownerThreadPolicy,
        .ownerToken = kProjectLauncherRenderOwner,
        .retirementWaiter = &path->impl_->retirementWaiter,
    });
    if (lifecycleResult.IsErr()) {
        return Result<std::unique_ptr<ProjectLauncherRenderPath>>::Err(
            lifecycleResult.GetError(),
            "ProjectLauncher lifecycle: " + std::string(lifecycleResult.GetMessage()));
    }

    path->impl_->shaderDir = shaderDir;
    path->impl_->imgui = std::make_unique<imgui_backend::ImGuiBackend>();
    path->impl_->result = desc.result;
    path->impl_->setupDesc = std::move(setupDesc);
    path->impl_->lifecycle = std::move(lifecycleResult).Unwrap();
    auto init = path->impl_->controller.Initialize(std::move(desc.launcher));
    if (init.IsErr()) {
        return Result<std::unique_ptr<ProjectLauncherRenderPath>>::Err(
            init.GetError(), std::string(init.GetMessage()));
    }

    DUCT_LOG_INFO(kLogCategory, "Project Launcher render path created");
    return Result<std::unique_ptr<ProjectLauncherRenderPath>>::Ok(std::move(path));
}

auto ProjectLauncherRenderPath::Name() const noexcept -> std::string_view {
    return "project_launcher";
}

auto ProjectLauncherRenderPath::Tick(app::EngineContext& engine) -> Result<void> {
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
                                     "ProjectLauncher"};

    auto dpiScale = engine.window->GetDisplayScale();
    if (dpiScale.IsErr()) {
        return Result<void>::Err(dpiScale.GetError(), "ProjectLauncher dpi scale: " +
                                                          std::string(dpiScale.GetMessage()));
    }
    if (std::abs(dpiScale.Unwrap() - impl_->fontDpiScale) > 0.01F) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "ProjectLauncher dpi scale changed after ImGui font atlas initialization");
    }

    auto draw = impl_->DrawLauncher(engine);
    if (draw.IsErr()) {
        return draw;
    }

    return imguiFrame.End();
}

auto ProjectLauncherRenderPath::BuildFrameGraph(app::RenderPathFrameContext& context)
    -> Result<void> {
    if (!impl_->imguiInitialized || !impl_->imgui) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ProjectLauncher frame graph requested before ImGui init");
    }

    auto& builder = context.frameGraph.GetBuilder();
    if (!context.renderFrameResource.has_value()) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "ProjectLauncher: requires frame resource context for UI descriptors");
    }
    const std::uint32_t renderFrameSlot = context.renderFrameResource->frameSlot;
    const auto backbuffer = builder.ImportBackbuffer(
        "swapchain", frame_graph::FrameGraphTextureDesc{
                         .width = impl_->setupDesc.outputSet.outputs[0].extent.width,
                         .height = impl_->setupDesc.outputSet.outputs[0].extent.height,
                         .format = impl_->setupDesc.outputSet.outputs[0].format,
                         .initialState = rhi::ResourceState::Present,
                         .debugName = "project_launcher.swapchain",
                         .importedOwnership = frame_graph::ImportedResourceOwnership::Swapchain,
                         .lifetime = frame_graph::FrameResourceLifetime::ImportedCurrentFrame,
                         .outputKind = frame_graph::FrameOutputKind::Swapchain,
                         .outputPolicy = frame_graph::FrameOutputPolicy::DirectPresent,
                         .frameSerial = context.renderFrameResource->frameSerial,
                         .frameSlot = context.renderFrameResource->frameSlot,
                     });

    auto pass = builder.BeginPass(
        "project_launcher_swapchain", frame_graph::PassType::Graphics,
        [this, renderFrameSlot](frame_graph::ExecuteContext& ctx) -> Result<void> {
            auto swapchainResult = ctx.device.GetSwapchain();
            if (swapchainResult.IsErr()) {
                return Result<void>::Err(swapchainResult.GetError(),
                                         "ProjectLauncher swapchain pass: " +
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

void ProjectLauncherRenderPath::OnFramebufferResized(app::EngineContext& /*engine*/,
                                                     std::uint32_t /*width*/,
                                                     std::uint32_t /*height*/) {}

void ProjectLauncherRenderPath::Shutdown(app::EngineContext& /*engine*/) {
    if (impl_->imgui && impl_->imguiInitialized) {
        impl_->imgui->Shutdown();
    }
    impl_->imgui.reset();
    impl_->activeToken.reset();
    impl_->activeFrameResource.reset();
    impl_->retirementWaiter.Reset();
    impl_->ResetUiRuntimeState();
}

auto ProjectLauncherRenderPath::BeginRenderFrame(app::EngineContext& engine) -> Result<void> {
    if (!impl_->lifecycle.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ProjectLauncher lifecycle is not initialized");
    }
    if (impl_->activeToken.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ProjectLauncher already has an active lifecycle frame");
    }
    impl_->retirementWaiter.SetDevice(engine.rhiDevice);
    impl_->activeFrameResource.reset();
    auto outputSet = BuildProjectLauncherOutputSet(engine);
    if (outputSet.IsErr()) {
        return Result<void>::Err(outputSet.GetError(), std::string(outputSet.GetMessage()));
    }
    impl_->setupDesc.outputSet = std::move(outputSet).Unwrap();
    auto validation =
        render::ValidateRenderSetupDesc(impl_->setupDesc, ProjectLauncherCapabilities());
    if (validation.IsErr()) {
        return Result<void>::Err(validation.GetError(),
                                 "ProjectLauncher per-frame RenderSetup validation: " +
                                     std::string(validation.GetMessage()));
    }
    auto token = impl_->lifecycle->BeginFrame(render::RenderFrameBeginDesc{
        .kind = render::RenderFrameKind::UiOnly,
        .ownerToken = kProjectLauncherRenderOwner,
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

auto ProjectLauncherRenderPath::BindFrameResourceContext(app::RenderFrameResourceContext context)
    -> Result<void> {
    const auto validation =
        app::ValidateRenderFrameResourceBinding(app::RenderFrameResourceBindingDesc{
            .ownerName = "ProjectLauncher",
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

auto ProjectLauncherRenderPath::AcquireFrameOutputs(app::EngineContext&) -> Result<void> {
    if (!impl_->activeToken.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ProjectLauncher AcquireOutputs without active frame");
    }
    return impl_->lifecycle->AcquireOutputs(*impl_->activeToken);
}

auto ProjectLauncherRenderPath::BeginFrameGraphBuild(app::EngineContext&) -> Result<void> {
    if (!impl_->activeToken.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ProjectLauncher BeginGraphBuild without active frame");
    }
    return impl_->lifecycle->BeginGraphBuild(*impl_->activeToken);
}

auto ProjectLauncherRenderPath::AbortRenderFrame(render::RenderFrameAbortReason reason)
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

auto ProjectLauncherRenderPath::AbortSubmittedRenderFrameWithoutGpuWork(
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

auto ProjectLauncherRenderPath::NotifySubmittedRenderFrameDeviceLost(std::string_view message)
    -> Result<void> {
    if (!impl_->activeToken.has_value()) {
        return Result<void>::Ok();
    }
    auto notify = impl_->lifecycle->NotifyDeviceLost(std::string(message));
    impl_->activeToken.reset();
    impl_->activeFrameResource.reset();
    return notify;
}

auto ProjectLauncherRenderPath::SubmitRenderFrame() -> Result<void> {
    if (!impl_->activeToken.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ProjectLauncher Submit without active frame");
    }
    return impl_->lifecycle->Submit(*impl_->activeToken);
}

auto ProjectLauncherRenderPath::PresentRenderFrame() -> Result<void> {
    return impl_->lifecycle->Present();
}

auto ProjectLauncherRenderPath::RetireRenderFrame() -> Result<void> {
    if (!impl_->activeFrameResource.has_value()) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "ProjectLauncher RetireRenderFrame requires a bound RHI frame resource context");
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

auto ProjectLauncherRenderPath::CurrentRenderFrameSlot() const -> Result<std::uint32_t> {
    if (!impl_->activeToken.has_value()) {
        return Result<std::uint32_t>::Err(ErrorCode::InvalidData,
                                          "ProjectLauncher frame slot without active frame");
    }
    if (!impl_->activeFrameResource.has_value()) {
        return Result<std::uint32_t>::Err(
            ErrorCode::InvalidData,
            "ProjectLauncher frame slot requested before RHI frame resource binding");
    }
    return Result<std::uint32_t>::Ok(impl_->activeFrameResource->frameSlot);
}

auto ProjectLauncherRenderPath::HandleEvent(app::EngineContext& /*engine*/,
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
