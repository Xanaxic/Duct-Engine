#include "project_launcher_render_path.h"

#include "editor_imgui_frame_scope.h"

#include "engine/application/engine_context.h"
#include "engine/core/error/error_code.h"
#include "engine/core/log/log.h"
#include "engine/platform/event.h"
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/rhi/rhi_command_list.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_rendering.h"
#include "engine/rendering/rhi/rhi_resource_desc.h"
#include "engine/rendering/rhi/rhi_swapchain.h"
#include "engine/ui/imgui_backend/imgui_backend.h"

#include <imgui.h>

#include <chrono>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>

namespace duct::editor {

namespace {

constexpr log::Category kLogCategory{"ProjectLauncher"};

[[nodiscard]] auto ValidateLauncherRenderContext(const app::EngineContext& context)
    -> Result<void> {
    if (context.window == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData, "EngineContext is missing Window");
    }

    auto renderDeviceResult = app::ValidateRenderDeviceContext(context);
    if (renderDeviceResult.IsErr()) {
        return renderDeviceResult;
    }

    return Result<void>::Ok();
}

void DrawProjectLauncherShell(const std::string& startupError) {
    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(viewport->WorkPos);
    ImGui::SetNextWindowSize(viewport->WorkSize);

    constexpr ImGuiWindowFlags windowFlags =
        ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
        ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoNavFocus;

    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0F);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0F);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4{0.11F, 0.12F, 0.13F, 1.0F});

    if (ImGui::Begin("Project Launcher###duct.project_launcher", nullptr, windowFlags)) {
        ImGui::SetCursorPos(ImVec2{32.0F, 28.0F});
        ImGui::TextUnformatted("Duct Project Launcher");

        ImGui::SetCursorPosX(32.0F);
        ImGui::TextDisabled("Recent projects");
        ImGui::SameLine();
        ImGui::TextDisabled("|");
        ImGui::SameLine();
        ImGui::TextDisabled("Native workspace entry");

        if (!startupError.empty()) {
            ImGui::SetCursorPosX(32.0F);
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4{1.0F, 0.36F, 0.30F, 1.0F});
            ImGui::TextWrapped("%s", startupError.c_str());
            ImGui::PopStyleColor();
        }

        ImGui::Dummy(ImVec2{0.0F, 20.0F});
        ImGui::SetCursorPosX(32.0F);

        const float availableWidth = ImGui::GetContentRegionAvail().x - 32.0F;
        const float actionWidth = 220.0F;
        const float projectWidth = availableWidth - actionWidth - 28.0F;

        ImGui::BeginGroup();
        ImGui::TextUnformatted("Projects");
        ImGui::Separator();
        ImGui::BeginChild("duct.project_launcher.projects",
                          ImVec2{projectWidth > 260.0F ? projectWidth : 260.0F, 320.0F}, false);
        ImGui::TextDisabled("No projects indexed");
        ImGui::EndChild();
        ImGui::EndGroup();

        ImGui::SameLine(0.0F, 28.0F);
        ImGui::BeginGroup();
        ImGui::TextUnformatted("Actions");
        ImGui::Separator();
        ImGui::BeginDisabled();
        ImGui::Button("New Project", ImVec2{actionWidth, 0.0F});
        ImGui::Button("Open Project", ImVec2{actionWidth, 0.0F});
        ImGui::Button("Import", ImVec2{actionWidth, 0.0F});
        ImGui::Button("Scan", ImVec2{actionWidth, 0.0F});
        ImGui::EndDisabled();
        ImGui::EndGroup();
    }

    ImGui::End();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(2);
}

} // namespace

struct ProjectLauncherRenderPath::Impl {
    std::string shaderDir;
    std::string startupError;
    std::unique_ptr<imgui_backend::ImGuiBackend> imgui;
    bool imguiInitialized = false;
    std::chrono::steady_clock::time_point lastTime{};
    bool haveLastTime = false;

    [[nodiscard]] auto EnsureImGuiInitialized(app::EngineContext& engine) -> Result<void> {
        if (imguiInitialized) {
            return Result<void>::Ok();
        }

        auto frameCtxResult = engine.rhiDevice->GetFrameResourceContext();
        if (frameCtxResult.IsErr()) {
            return Result<void>::Err(frameCtxResult.GetError(),
                                     "ProjectLauncher ImGui init: " +
                                         std::string(frameCtxResult.GetMessage()));
        }
        const auto frameCtx = frameCtxResult.Unwrap();

        auto swapchainResult = engine.rhiDevice->GetSwapchain();
        if (swapchainResult.IsErr()) {
            return Result<void>::Err(swapchainResult.GetError(),
                                     "ProjectLauncher ImGui init: " +
                                         std::string(swapchainResult.GetMessage()));
        }
        const auto& swapchain = swapchainResult.Unwrap().get();

        imgui_backend::ImGuiBackendDesc desc;
        desc.device = engine.rhiDevice;
        desc.shaderDir = shaderDir;
        desc.colorFormat = swapchain.GetFormat();
        desc.framesInFlight = frameCtx.framesInFlight;

        auto initResult = imgui->Initialize(desc);
        if (initResult.IsErr()) {
            return initResult;
        }

        imguiInitialized = true;
        DUCT_LOG_INFO(kLogCategory,
                      "Project Launcher ImGui backend initialized (%u frames in flight)",
                      frameCtx.framesInFlight);
        return Result<void>::Ok();
    }
};

ProjectLauncherRenderPath::ProjectLauncherRenderPath() noexcept = default;
ProjectLauncherRenderPath::~ProjectLauncherRenderPath() = default;

auto ProjectLauncherRenderPath::Create(app::EngineContext& context, const std::string& shaderDir,
                                       ProjectLauncherRenderPathDesc desc)
    -> Result<std::unique_ptr<ProjectLauncherRenderPath>> {
    auto validateResult = ValidateLauncherRenderContext(context);
    if (validateResult.IsErr()) {
        return Result<std::unique_ptr<ProjectLauncherRenderPath>>::Err(
            validateResult.GetError(), std::string(validateResult.GetMessage()));
    }

    auto path = std::make_unique<ProjectLauncherRenderPath>();
    path->impl_ = std::make_unique<Impl>();
    path->impl_->shaderDir = shaderDir;
    path->impl_->startupError = std::move(desc.startupError);
    path->impl_->imgui = std::make_unique<imgui_backend::ImGuiBackend>();

    DUCT_LOG_INFO(kLogCategory, "Project Launcher render path created");
    return Result<std::unique_ptr<ProjectLauncherRenderPath>>::Ok(std::move(path));
}

auto ProjectLauncherRenderPath::Name() const noexcept -> std::string_view {
    return "project_launcher";
}

auto ProjectLauncherRenderPath::Tick(app::EngineContext& engine) -> Result<void> {
    auto initResult = impl_->EnsureImGuiInitialized(engine);
    if (initResult.IsErr()) {
        return initResult;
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

    auto beginResult = impl_->imgui->BeginFrame(*engine.window, dt);
    if (beginResult.IsErr()) {
        return beginResult;
    }
    EditorImGuiFrameScope imguiFrame{*impl_->imgui, *engine.window, kLogCategory,
                                     "ProjectLauncher"};

    DrawProjectLauncherShell(impl_->startupError);

    auto endResult = imguiFrame.End();
    if (endResult.IsErr()) {
        return endResult;
    }

    return Result<void>::Ok();
}

auto ProjectLauncherRenderPath::BuildFrameGraph(app::RenderPathFrameContext& context)
    -> Result<void> {
    auto& builder = context.frameGraph.GetBuilder();
    const auto backbuffer = builder.ImportBackbuffer("swapchain");

    auto passResult = builder.BeginPass(
        "project_launcher_swapchain", frame_graph::PassType::Graphics,
        [this](frame_graph::ExecuteContext& ctx) -> Result<void> {
            auto swapchainResult = ctx.device.GetSwapchain();
            if (swapchainResult.IsErr()) {
                return Result<void>::Err(swapchainResult.GetError(),
                                         "Project Launcher swapchain pass: " +
                                             std::string(swapchainResult.GetMessage()));
            }
            const auto& swapchain = swapchainResult.Unwrap().get();

            auto frameCtxResult = ctx.device.GetFrameResourceContext();
            if (frameCtxResult.IsErr()) {
                return Result<void>::Err(frameCtxResult.GetError(),
                                         "Project Launcher swapchain pass: " +
                                             std::string(frameCtxResult.GetMessage()));
            }
            const std::uint32_t frameSlot = frameCtxResult.Unwrap().frameSlot;

            rhi::RenderingInfo renderingInfo;
            renderingInfo.colorAttachment.target.kind =
                rhi::RenderingAttachmentTargetKind::Swapchain;
            renderingInfo.colorAttachment.format = swapchain.GetFormat();
            renderingInfo.colorAttachment.clearColor = {0.11F, 0.12F, 0.13F, 1.0F};
            renderingInfo.colorAttachment.loadOp = rhi::LoadOp::Clear;
            renderingInfo.colorAttachment.storeOp = rhi::StoreOp::Store;
            renderingInfo.colorAttachment.finalState = rhi::ResourceState::Present;
            renderingInfo.renderWidth = swapchain.GetWidth();
            renderingInfo.renderHeight = swapchain.GetHeight();

            auto beginResult = ctx.commandList.BeginRendering(renderingInfo);
            if (beginResult.IsErr()) {
                return beginResult;
            }

            auto renderResult = impl_->imgui->Render(ctx.commandList, frameSlot);
            if (renderResult.IsErr()) {
                (void)ctx.commandList.EndRendering();
                return renderResult;
            }

            return ctx.commandList.EndRendering();
        });
    if (passResult.IsErr()) {
        return passResult;
    }

    return builder.SetColorAttachment(backbuffer, rhi::LoadOp::Clear, rhi::StoreOp::Store);
}

void ProjectLauncherRenderPath::OnFramebufferResized(app::EngineContext&, std::uint32_t,
                                                     std::uint32_t) {}

void ProjectLauncherRenderPath::Shutdown(app::EngineContext&) {
    if (impl_->imgui && impl_->imguiInitialized) {
        impl_->imgui->Shutdown();
    }
    impl_->imgui.reset();
    impl_->imguiInitialized = false;

    DUCT_LOG_INFO(kLogCategory, "Project Launcher render path destroyed");
}

auto ProjectLauncherRenderPath::HandleEvent(app::EngineContext&, const platform::Event& event)
    -> Result<app::EventRouteResult> {
    using ET = platform::EventType;
    using ER = app::EventRouteResult;

    if (!impl_->imguiInitialized) {
        return Result<ER>::Ok(ER::PassThrough);
    }

    auto processResult = impl_->imgui->ProcessEvent(event);
    if (processResult.IsErr()) {
        return Result<ER>::Err(processResult.GetError(), std::string(processResult.GetMessage()));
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
