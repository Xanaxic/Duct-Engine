#include "project_launcher_render_path.h"

#include "editor_imgui_frame_scope.h"
#include "editor_product_ui_backend.h"
#include "editor_ui_runtime_assets.h"

#include "engine/application/engine_context.h"
#include "engine/core/error/error_code.h"
#include "engine/core/identity/project_id.h"
#include "engine/core/io/vfs.h"
#include "engine/core/log/log.h"
#include "engine/platform/event.h"
#include "engine/platform/window.h"
#include "engine/rendering/frame_graph/frame_graph.h"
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
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <utility>

namespace duct::editor {

namespace {

constexpr log::Category kLogCategory{"ProjectLauncher"};
constexpr std::size_t kPathBufferSize = 1024;
constexpr std::size_t kNameBufferSize = 128;

[[nodiscard]] auto ValidateLauncherContext(const app::EngineContext& context) -> Result<void> {
    if (context.window == nullptr || context.vfs == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ProjectLauncher requires window and VFS services");
    }
    return app::ValidateRenderDeviceContext(context);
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

} // namespace

struct ProjectLauncherRenderPath::Impl {
    std::string shaderDir;
    std::unique_ptr<imgui_backend::ImGuiBackend> imgui;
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
    std::array<char, kPathBufferSize> openProjectPath{};
    std::array<char, kPathBufferSize> createParentPath{};
    std::array<char, kNameBufferSize> createProjectName{};
    std::array<char, 256> searchBuffer{};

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

        auto uiBackend =
            InitializeEditorProductUiBackend(*imgui, engine, shaderDir, "ProjectLauncher");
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

    [[nodiscard]] auto DrawLauncher(app::EngineContext& engine) -> Result<void> {
        if (engine.applicationControl == nullptr) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "ProjectLauncher frame requires application control");
        }
        auto ui = uiRuntime.CreateDrawContext();
        if (ui.IsErr()) {
            return Result<void>::Err(ui.GetError(), std::string(ui.GetMessage()));
        }

        const ImGuiViewport* viewport = ImGui::GetMainViewport();
        ImGui::SetNextWindowPos(viewport->WorkPos);
        ImGui::SetNextWindowSize(viewport->WorkSize);
        ImGui::Begin("Duct Project Launcher", nullptr,
                     ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoResize |
                         ImGuiWindowFlags_NoMove);

        const float contentWidth = ImGui::GetContentRegionAvail().x;
        const auto header = editor_widgets::DuctEmptyState(
            ui.Unwrap(), editor_widgets::DuctEmptyStateDesc{
                             .iconRole = imgui_theme::EditorIconRole::DuctLogo,
                             .title = "Project Launcher",
                             .detail = "Open a recent project or enter a project path.",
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

        ImGui::SeparatorText("Recent");
        const std::string searchNeedle = ToLowerAscii(searchBuffer.data());
        if (controller.IndexState() == ProjectLauncherIndexState::IndexError) {
            ImGui::TextUnformatted("Recent projects are unavailable until the index is repaired.");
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
                        .width = std::max(0.0F, contentWidth - 96.0F),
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
        ImGui::SetNextItemWidth(contentWidth);
        ImGui::InputText("Project path", openProjectPath.data(), openProjectPath.size());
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
            auto opened = controller.OpenProjectPath(std::filesystem::path{openProjectPath.data()});
            if (opened.IsOk()) {
                auto action = std::move(opened).Unwrap();
                LogProjectLauncherIndexWarning("Project path open", action.indexWarning);
                result->selectedProject = std::move(action.project);
                engine.applicationControl->RequestQuit();
            }
        }

        ImGui::SeparatorText("Create Project");
        ImGui::SetNextItemWidth(contentWidth);
        ImGui::InputText("Project name", createProjectName.data(), createProjectName.size());
        ImGui::SetNextItemWidth(contentWidth);
        ImGui::InputText("Parent folder", createParentPath.data(), createParentPath.size());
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
            auto created = controller.CreateProject(createProjectName.data(),
                                                    std::filesystem::path{createParentPath.data()});
            if (created.IsOk()) {
                auto action = std::move(created).Unwrap();
                LogProjectLauncherIndexWarning("Project create", action.indexWarning);
                result->selectedProject = std::move(action.project);
                engine.applicationControl->RequestQuit();
            }
        }

        ImGui::End();
        return Result<void>::Ok();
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

    auto path = std::make_unique<ProjectLauncherRenderPath>();
    path->impl_ = std::make_unique<Impl>();
    path->impl_->shaderDir = shaderDir;
    path->impl_->imgui = std::make_unique<imgui_backend::ImGuiBackend>();
    path->impl_->result = desc.result;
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
    const auto backbuffer = builder.ImportBackbuffer("swapchain");

    auto pass = builder.BeginPass(
        "project_launcher_swapchain", frame_graph::PassType::Graphics,
        [this](frame_graph::ExecuteContext& ctx) -> Result<void> {
            auto swapchainResult = ctx.device.GetSwapchain();
            if (swapchainResult.IsErr()) {
                return Result<void>::Err(swapchainResult.GetError(),
                                         "ProjectLauncher swapchain pass: " +
                                             std::string(swapchainResult.GetMessage()));
            }
            const auto& swapchain = swapchainResult.Unwrap().get();

            auto frameCtxResult = ctx.device.GetFrameResourceContext();
            if (frameCtxResult.IsErr()) {
                return Result<void>::Err(frameCtxResult.GetError(),
                                         "ProjectLauncher swapchain pass: " +
                                             std::string(frameCtxResult.GetMessage()));
            }
            const std::uint32_t frameSlot = frameCtxResult.Unwrap().frameSlot;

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

            auto begin = ctx.commandList.BeginRendering(renderingInfo);
            if (begin.IsErr()) {
                return begin;
            }
            auto render = impl_->imgui->Render(ctx.commandList, frameSlot);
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
    impl_->ResetUiRuntimeState();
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
