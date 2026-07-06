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
                                                      .label = "Search recent projects",
                                                      .buffer = searchBuffer.data(),
                                                      .bufferSize = searchBuffer.size(),
                                                      .placeholder = "Search recent projects",
                                                      .width = contentWidth,
                                                  });
        if (search.IsErr()) {
            ImGui::End();
            return Result<void>::Err(search.GetError(), std::string(search.GetMessage()));
        }
        CopyBufferToText(searchBuffer, searchText);

        ImGui::SeparatorText("Recent");
        const std::string searchNeedle = ToLowerAscii(searchText);
        if (controller.IndexState() == ProjectLauncherIndexState::IndexError) {
            ImGui::TextUnformatted("Recent projects are unavailable until the index is repaired.");
            auto resetButton = editor_widgets::DuctTextButton(
                ui.Unwrap(), editor_widgets::DuctButtonDesc{
                                 .label = "Reset Recent Projects",
                                 .variant = editor_widgets::DuctButtonVariant::Secondary,
                             });
            if (resetButton.IsErr()) {
                ImGui::End();
                return Result<void>::Err(resetButton.GetError(),
                                         std::string(resetButton.GetMessage()));
            }
            if (resetButton.Unwrap().clicked) {
                if (auto reset = controller.ResetRecentIndex(); reset.IsErr()) {
                    actionError = std::string(reset.GetMessage());
                } else {
                    actionError.clear();
                }
            }
        } else if (controller.Index().entries.empty()) {
            auto empty = editor_widgets::DuctEmptyState(
                ui.Unwrap(), editor_widgets::DuctEmptyStateDesc{
                                 .iconRole = imgui_theme::EditorIconRole::History,
                                 .title = "No recent projects",
                                 .detail = "Create a project or enter an existing .ductproj path.",
                                 .width = contentWidth,
                             });
            if (empty.IsErr()) {
                ImGui::End();
                return Result<void>::Err(empty.GetError(), std::string(empty.GetMessage()));
            }
        } else {
            for (const auto& entry : controller.Index().entries) {
                if (!MatchesSearch(entry, searchNeedle)) {
                    continue;
                }
                const std::string pathText = entry.projectFilePath.string();
                const std::string rowId = core::FormatGuid(entry.projectId);
                ImGui::PushID(rowId.c_str());
                auto row = editor_widgets::DuctProjectRow(
                    ui.Unwrap(),
                    editor_widgets::DuctProjectRowDesc{
                        .displayName = entry.displayName.c_str(),
                        .path = pathText.c_str(),
                        .state = ToRowState(entry.state),
                        .favorite = entry.favorite,
                        .lastOpenedText = pathText.c_str(),
                        .disabled =
                            entry.state != editor_project::EditorProjectIndexEntryState::Valid,
                        .favoriteActionId = editor_widgets::DuctWidgetActionId{1},
                        .width = std::max(0.0F, contentWidth - 248.0F),
                    });
                if (row.IsErr()) {
                    ImGui::PopID();
                    ImGui::End();
                    return Result<void>::Err(row.GetError(), std::string(row.GetMessage()));
                }
                const auto rowResult = row.Unwrap();
                if (editor_widgets::IsValid(rowResult.clickedActionId)) {
                    if (auto fav = controller.ToggleFavorite(entry.projectId); fav.IsErr()) {
                        ImGui::PopID();
                        ImGui::End();
                        return Result<void>::Err(fav.GetError(), std::string(fav.GetMessage()));
                    }
                    ImGui::PopID();
                    break;
                }
                ImGui::SameLine();
                auto revealButton = editor_widgets::DuctTextButton(
                    ui.Unwrap(), editor_widgets::DuctButtonDesc{
                                     .label = "Reveal",
                                     .variant = editor_widgets::DuctButtonVariant::Secondary,
                                 });
                if (revealButton.IsErr()) {
                    ImGui::PopID();
                    ImGui::End();
                    return Result<void>::Err(revealButton.GetError(),
                                             std::string(revealButton.GetMessage()));
                }
                if (revealButton.Unwrap().clicked) {
                    auto root = controller.ProjectRootForReveal(entry.projectId);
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
                ImGui::SameLine();
                auto refreshButton = editor_widgets::DuctTextButton(
                    ui.Unwrap(), editor_widgets::DuctButtonDesc{
                                     .label = "Refresh",
                                     .variant = editor_widgets::DuctButtonVariant::Secondary,
                                 });
                if (refreshButton.IsErr()) {
                    ImGui::PopID();
                    ImGui::End();
                    return Result<void>::Err(refreshButton.GetError(),
                                             std::string(refreshButton.GetMessage()));
                }
                if (refreshButton.Unwrap().clicked) {
                    if (auto refreshed = controller.RefreshProjectStatus(entry.projectId);
                        refreshed.IsErr()) {
                        actionError = std::string(refreshed.GetMessage());
                    } else {
                        actionError.clear();
                        actionMessage = "Project status refreshed.";
                    }
                    ImGui::PopID();
                    break;
                }
                ImGui::SameLine();
                auto removeButton = editor_widgets::DuctTextButton(
                    ui.Unwrap(), editor_widgets::DuctButtonDesc{
                                     .label = "Remove",
                                     .variant = editor_widgets::DuctButtonVariant::Secondary,
                                 });
                if (removeButton.IsErr()) {
                    ImGui::PopID();
                    ImGui::End();
                    return Result<void>::Err(removeButton.GetError(),
                                             std::string(removeButton.GetMessage()));
                }
                if (removeButton.Unwrap().clicked) {
                    if (auto removed = controller.RemoveRecent(entry.projectId); removed.IsErr()) {
                        ImGui::PopID();
                        ImGui::End();
                        return Result<void>::Err(removed.GetError(),
                                                 std::string(removed.GetMessage()));
                    }
                    actionMessage = "Project removed from the manager.";
                    ImGui::PopID();
                    break;
                }
                if (rowResult.clicked) {
                    auto opened = controller.OpenProjectPath(entry.projectFilePath);
                    if (opened.IsOk()) {
                        auto action = std::move(opened).Unwrap();
                        LogProjectLauncherIndexWarning("Recent project open", action.indexWarning);
                        result->selectedProject = std::move(action.project);
                        engine.applicationControl->RequestQuit();
                    } else if (auto recorded = controller.RecordRecentOpenFailure(
                                   entry.projectId, opened.GetError(),
                                   std::string(opened.GetMessage()));
                               recorded.IsErr()) {
                        ImGui::PopID();
                        ImGui::End();
                        return Result<void>::Err(recorded.GetError(),
                                                 std::string(recorded.GetMessage()));
                    }
                    ImGui::PopID();
                    break;
                }
                ImGui::PopID();
            }
        }

        ImGui::SeparatorText("Open Project");
        ImGui::TextUnformatted("Project path");
        ImGui::SetNextItemWidth(std::max(0.0F, contentWidth - 104.0F));
        if (ImGui::InputText("##project_path", openProjectPath.data(), openProjectPath.size())) {
            CopyBufferToText(openProjectPath, openProjectPathText);
        }
        ImGui::SameLine();
        auto browseOpenButton = editor_widgets::DuctTextButton(
            ui.Unwrap(), editor_widgets::DuctButtonDesc{
                             .label = "Browse",
                             .variant = editor_widgets::DuctButtonVariant::Secondary,
                         });
        if (browseOpenButton.IsErr()) {
            ImGui::End();
            return Result<void>::Err(browseOpenButton.GetError(),
                                     std::string(browseOpenButton.GetMessage()));
        }
        if (browseOpenButton.Unwrap().clicked) {
            auto browsed = BrowseOpenProject(engine);
            if (browsed.IsErr()) {
                ImGui::End();
                return browsed;
            }
        }
        auto openButton = editor_widgets::DuctTextButton(
            ui.Unwrap(), editor_widgets::DuctButtonDesc{
                             .label = "Open",
                             .variant = editor_widgets::DuctButtonVariant::Primary,
                         });
        if (openButton.IsErr()) {
            ImGui::End();
            return Result<void>::Err(openButton.GetError(), std::string(openButton.GetMessage()));
        }
        if (openButton.Unwrap().clicked) {
            actionError.clear();
            actionMessage.clear();
            auto opened = controller.OpenProjectPath(std::filesystem::path{openProjectPathText});
            if (opened.IsOk()) {
                auto action = std::move(opened).Unwrap();
                LogProjectLauncherIndexWarning("Project path open", action.indexWarning);
                result->selectedProject = std::move(action.project);
                engine.applicationControl->RequestQuit();
            } else {
                actionError = std::string(opened.GetMessage());
            }
        }

        ImGui::SeparatorText("Project Manager");
        ImGui::TextUnformatted("Import project path");
        ImGui::SetNextItemWidth(std::max(0.0F, contentWidth - 104.0F));
        if (ImGui::InputText("##import_project_path", importProjectPath.data(),
                             importProjectPath.size())) {
            CopyBufferToText(importProjectPath, importProjectPathText);
        }
        ImGui::SameLine();
        auto browseImportButton = editor_widgets::DuctTextButton(
            ui.Unwrap(), editor_widgets::DuctButtonDesc{
                             .label = "Browse",
                             .variant = editor_widgets::DuctButtonVariant::Secondary,
                         });
        if (browseImportButton.IsErr()) {
            ImGui::End();
            return Result<void>::Err(browseImportButton.GetError(),
                                     std::string(browseImportButton.GetMessage()));
        }
        if (browseImportButton.Unwrap().clicked) {
            auto browsed = BrowseImportProject(engine);
            if (browsed.IsErr()) {
                ImGui::End();
                return browsed;
            }
        }
        auto importButton = editor_widgets::DuctTextButton(
            ui.Unwrap(), editor_widgets::DuctButtonDesc{
                             .label = "Import",
                             .variant = editor_widgets::DuctButtonVariant::Secondary,
                         });
        if (importButton.IsErr()) {
            ImGui::End();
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
        }

        ImGui::TextUnformatted("Scan folder");
        ImGui::SetNextItemWidth(std::max(0.0F, contentWidth - 104.0F));
        if (ImGui::InputText("##scan_folder", scanFolderPath.data(), scanFolderPath.size())) {
            CopyBufferToText(scanFolderPath, scanFolderPathText);
        }
        ImGui::SameLine();
        auto browseScanButton = editor_widgets::DuctTextButton(
            ui.Unwrap(), editor_widgets::DuctButtonDesc{
                             .label = "Browse",
                             .variant = editor_widgets::DuctButtonVariant::Secondary,
                         });
        if (browseScanButton.IsErr()) {
            ImGui::End();
            return Result<void>::Err(browseScanButton.GetError(),
                                     std::string(browseScanButton.GetMessage()));
        }
        if (browseScanButton.Unwrap().clicked) {
            auto browsed = BrowseScanFolder(engine);
            if (browsed.IsErr()) {
                ImGui::End();
                return browsed;
            }
        }
        auto scanButton = editor_widgets::DuctTextButton(
            ui.Unwrap(), editor_widgets::DuctButtonDesc{
                             .label = "Scan",
                             .variant = editor_widgets::DuctButtonVariant::Secondary,
                         });
        if (scanButton.IsErr()) {
            ImGui::End();
            return Result<void>::Err(scanButton.GetError(), std::string(scanButton.GetMessage()));
        }
        if (scanButton.Unwrap().clicked) {
            actionError.clear();
            actionMessage.clear();
            auto scanned = controller.ScanProjectFolder(std::filesystem::path{scanFolderPathText});
            if (scanned.IsOk()) {
                auto scanValue = std::move(scanned).Unwrap();
                actionMessage = FormatScanResult(scanValue);
            } else {
                actionError = std::string(scanned.GetMessage());
            }
        }

        ImGui::SeparatorText("Create Project");
        ImGui::TextUnformatted("Project name");
        ImGui::SetNextItemWidth(contentWidth);
        if (ImGui::InputText("##project_name", createProjectName.data(),
                             createProjectName.size())) {
            CopyBufferToText(createProjectName, createProjectNameText);
        }
        ImGui::TextUnformatted("Parent folder");
        ImGui::SetNextItemWidth(std::max(0.0F, contentWidth - 104.0F));
        if (ImGui::InputText("##parent_folder", createParentPath.data(), createParentPath.size())) {
            CopyBufferToText(createParentPath, createParentPathText);
        }
        ImGui::SameLine();
        auto browseCreateButton = editor_widgets::DuctTextButton(
            ui.Unwrap(), editor_widgets::DuctButtonDesc{
                             .label = "Browse",
                             .variant = editor_widgets::DuctButtonVariant::Secondary,
                         });
        if (browseCreateButton.IsErr()) {
            ImGui::End();
            return Result<void>::Err(browseCreateButton.GetError(),
                                     std::string(browseCreateButton.GetMessage()));
        }
        if (browseCreateButton.Unwrap().clicked) {
            auto browsed = BrowseCreateParent(engine);
            if (browsed.IsErr()) {
                ImGui::End();
                return browsed;
            }
        }
        auto createButton = editor_widgets::DuctTextButton(
            ui.Unwrap(), editor_widgets::DuctButtonDesc{
                             .label = "Create",
                             .variant = editor_widgets::DuctButtonVariant::Secondary,
                         });
        if (createButton.IsErr()) {
            ImGui::End();
            return Result<void>::Err(createButton.GetError(),
                                     std::string(createButton.GetMessage()));
        }
        if (createButton.Unwrap().clicked) {
            actionError.clear();
            actionMessage.clear();
            auto created = controller.CreateProject(createProjectNameText,
                                                    std::filesystem::path{createParentPathText});
            if (created.IsOk()) {
                auto action = std::move(created).Unwrap();
                LogProjectLauncherIndexWarning("Project create", action.indexWarning);
                result->selectedProject = std::move(action.project);
                engine.applicationControl->RequestQuit();
            } else {
                actionError = std::string(created.GetMessage());
            }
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
