#include "labs/ui/workbench_lab/ui_workbench_render_path.h"

#include "engine/application/engine_context.h"
#include "engine/core/error/error_code.h"
#include "engine/core/log/log.h"
#include "engine/platform/event.h"
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/rhi/rhi_command_list.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_rendering.h"
#include "engine/rendering/rhi/rhi_swapchain.h"
#include "engine/tools/ui_authoring/ui_authoring_document.h"
#include "engine/ui/dgui/dgui_context.h"
#include "engine/ui/dgui/dgui_widgets.h"
#include "labs/ui/workbench_lab/runtime/ui_workbench_runtime_host.h"
#include "labs/ui/workbench_lab/ui_workbench_app_state.h"

#include <imgui.h>

#include <array>
#include <cstddef>
#include <memory>
#include <string>
#include <string_view>
#include <utility>

namespace duct::ui_workbench_lab {

namespace {

constexpr log::Category kLogCategory{"UiWorkbenchLab"};

constexpr std::array<ui_authoring::UiButtonState, 6> kButtonStates = {
    ui_authoring::UiButtonState::Idle,     ui_authoring::UiButtonState::Hovered,
    ui_authoring::UiButtonState::Pressed,  ui_authoring::UiButtonState::Disabled,
    ui_authoring::UiButtonState::Selected, ui_authoring::UiButtonState::Focused,
};

[[nodiscard]] auto ValidateContext(const app::EngineContext& context) -> Result<void> {
    if (context.window == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData, "UI Workbench requires a Window");
    }
    return app::ValidateRenderDeviceContext(context);
}

[[nodiscard]] auto ToDguiVariant(ui_authoring::UiButtonVariant variant) noexcept
    -> dgui::DguiButtonVariant {
    switch (variant) {
    case ui_authoring::UiButtonVariant::Primary:
        return dgui::DguiButtonVariant::Primary;
    case ui_authoring::UiButtonVariant::Secondary:
        return dgui::DguiButtonVariant::Secondary;
    case ui_authoring::UiButtonVariant::Danger:
        return dgui::DguiButtonVariant::Danger;
    case ui_authoring::UiButtonVariant::Ghost:
        return dgui::DguiButtonVariant::Ghost;
    }
    return dgui::DguiButtonVariant::Secondary;
}

[[nodiscard]] auto ToDguiForcedState(const UiWorkbenchAppState& state) noexcept
    -> dgui::DguiButtonInteractionState {
    if (state.previewDisabled) {
        return dgui::DguiButtonInteractionState::Disabled;
    }
    if (state.previewSelected) {
        return dgui::DguiButtonInteractionState::Selected;
    }
    return dgui::DguiButtonInteractionState::Idle;
}

void DrawTopBar(UiWorkbenchAppState& state) {
    if (ImGui::Button("New Button")) {
        CreateNewButtonDocument(state);
    }
    ImGui::SameLine();
    if (ImGui::Button("Open")) {
        (void)OpenCurrentDuctWidget(state);
    }
    ImGui::SameLine();
    if (ImGui::Button("Save")) {
        (void)SaveCurrentDuctWidget(state);
    }
    ImGui::SameLine();
    if (ImGui::Button("Validate")) {
        ValidateCurrentDocument(state);
    }
    ImGui::SameLine();
    ImGui::SetNextItemWidth(360.0F);
    ImGui::InputText("Path", state.pathBuffer.data(), state.pathBuffer.size());
}

void DrawLibraryPanel(UiWorkbenchAppState& state) {
    ImGui::BeginChild("Library", ImVec2(0.0F, 0.0F), true);
    ImGui::TextUnformatted("Library");
    ImGui::Separator();
    if (ImGui::Selectable("Button Component", state.hasDocument)) {
        if (!state.hasDocument) {
            CreateNewButtonDocument(state);
        }
    }
    ImGui::Spacing();
    ImGui::TextUnformatted("Assets");
    ImGui::BulletText(".ductwidget v1");
    ImGui::BulletText("Component / Button");
    ImGui::EndChild();
}

void DrawCanvasPanel(UiWorkbenchAppState& state, const dgui::DguiContext* dguiContext) {
    ImGui::BeginChild("Canvas", ImVec2(0.0F, 0.0F), true);
    ImGui::TextUnformatted("Canvas");
    ImGui::Separator();
    if (!state.hasDocument) {
        ImGui::TextUnformatted("Create or open a Button Component.");
        ImGui::EndChild();
        return;
    }

    ApplyEditorFieldsToDocument(state);
    ImGui::Text("AssetId: %s", core::FormatGuid(state.document.assetId).c_str());
    ImGui::Spacing();
    ImGui::Checkbox("Disabled preview", &state.previewDisabled);
    ImGui::SameLine();
    ImGui::Checkbox("Selected preview", &state.previewSelected);
    ImGui::Spacing();

    if (dguiContext == nullptr) {
        ImGui::TextUnformatted("DGUI preview unavailable.");
        ImGui::EndChild();
        return;
    }

    dgui::DguiButtonDesc desc{
        .label = state.document.component.button.label.c_str(),
        .variant = ToDguiVariant(state.document.component.button.variant),
        .forcedState = ToDguiForcedState(state),
        .selected = state.previewSelected,
        .disabled = state.previewDisabled,
        .hasIcon = false,
        .width = 220.0F,
        .height = 36.0F,
    };
    auto button = dgui::Button(*dguiContext, desc);
    if (button.IsErr()) {
        state.diagnostics.dgui = "Preview button: " + std::string(button.GetMessage());
        ImGui::TextWrapped("%s", state.diagnostics.dgui.c_str());
    }
    ImGui::EndChild();
}

void DrawInspectorPanel(UiWorkbenchAppState& state) {
    ImGui::BeginChild("Inspector", ImVec2(0.0F, 0.0F), true);
    ImGui::TextUnformatted("Inspector");
    ImGui::Separator();
    if (!state.hasDocument) {
        ImGui::TextUnformatted("No active document.");
        ImGui::EndChild();
        return;
    }

    ImGui::InputText("Name", state.nameBuffer.data(), state.nameBuffer.size());
    ImGui::InputText("Label", state.labelBuffer.data(), state.labelBuffer.size());

    int publishIndex = static_cast<int>(state.publishState);
    constexpr const char* kPublishStates[] = {"Draft", "Approved", "Deprecated"};
    if (ImGui::Combo("Publish", &publishIndex, kPublishStates, IM_ARRAYSIZE(kPublishStates))) {
        state.publishState = static_cast<ui_authoring::UiPublishState>(publishIndex);
    }

    int variantIndex = static_cast<int>(state.variant);
    constexpr const char* kVariants[] = {"Primary", "Secondary", "Danger", "Ghost"};
    if (ImGui::Combo("Variant", &variantIndex, kVariants, IM_ARRAYSIZE(kVariants))) {
        state.variant = static_cast<ui_authoring::UiButtonVariant>(variantIndex);
    }

    ImGui::TextUnformatted("State Coverage");
    for (const auto buttonState : kButtonStates) {
        const std::size_t index = static_cast<std::size_t>(buttonState);
        bool enabled = state.stateCoverage[index];
        if (ImGui::Checkbox(ui_authoring::ToString(buttonState).data(), &enabled)) {
            state.stateCoverage[index] = enabled;
        }
    }

    ApplyEditorFieldsToDocument(state);
    ImGui::EndChild();
}

void DrawDiagnosticsPanel(UiWorkbenchAppState& state) {
    ImGui::BeginChild("Diagnostics", ImVec2(0.0F, 0.0F), true);
    ImGui::TextUnformatted("Diagnostics");
    ImGui::Separator();
    if (!state.diagnostics.runtime.empty()) {
        ImGui::TextWrapped("Runtime: %s", state.diagnostics.runtime.c_str());
    }
    if (!state.diagnostics.io.empty()) {
        ImGui::TextWrapped("IO: %s", state.diagnostics.io.c_str());
    }
    if (!state.diagnostics.document.empty()) {
        ImGui::TextWrapped("Document: %s", state.diagnostics.document.c_str());
    }
    if (!state.diagnostics.dgui.empty()) {
        ImGui::TextWrapped("DGUI: %s", state.diagnostics.dgui.c_str());
    }
    if (state.diagnostics.validation.issues.empty()) {
        ImGui::TextUnformatted("No validation issues.");
    } else {
        for (const auto& issue : state.diagnostics.validation.issues) {
            ImGui::BulletText("[%s] %s: %s",
                              std::string(ui_authoring::ToString(issue.severity)).c_str(),
                              issue.path.c_str(), issue.message.c_str());
        }
    }
    ImGui::EndChild();
}

void DrawWorkbench(UiWorkbenchAppState& state, const dgui::DguiContext* dguiContext) {
    ImGui::SetNextWindowPos(ImVec2(12.0F, 12.0F), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(ImVec2(1180.0F, 720.0F), ImGuiCond_FirstUseEver);
    ImGui::Begin("UI Authoring Workbench");
    DrawTopBar(state);
    ImGui::Separator();

    if (ImGui::BeginTable("workbench_layout", 3, ImGuiTableFlags_Resizable)) {
        ImGui::TableSetupColumn("Library", ImGuiTableColumnFlags_WidthFixed, 220.0F);
        ImGui::TableSetupColumn("Canvas", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("Inspector", ImGuiTableColumnFlags_WidthFixed, 320.0F);
        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex(0);
        DrawLibraryPanel(state);
        ImGui::TableSetColumnIndex(1);
        DrawCanvasPanel(state, dguiContext);
        ImGui::TableSetColumnIndex(2);
        DrawInspectorPanel(state);
        ImGui::EndTable();
    }

    ImGui::Separator();
    DrawDiagnosticsPanel(state);
    ImGui::End();
}

class FrameScope {
  public:
    FrameScope(UiWorkbenchRuntimeHost& runtime, app::EngineContext& engine) noexcept
        : runtime_(runtime), engine_(engine) {}

    FrameScope(const FrameScope&) = delete;
    auto operator=(const FrameScope&) -> FrameScope& = delete;

    ~FrameScope() {
        if (!active_) {
            return;
        }
        if (auto result = runtime_.EndFrame(engine_); result.IsErr()) {
            DUCT_LOG_WARN(kLogCategory, "UI Workbench ImGui frame auto-close failed: %s",
                          std::string(result.GetMessage()).c_str());
        }
    }

    [[nodiscard]] auto End() -> Result<void> {
        active_ = false;
        return runtime_.EndFrame(engine_);
    }

  private:
    UiWorkbenchRuntimeHost& runtime_;
    app::EngineContext& engine_;
    bool active_ = true;
};

} // namespace

struct UiWorkbenchRenderPath::Impl {
    UiWorkbenchRuntimeHost runtime;
    UiWorkbenchAppState state;

    [[nodiscard]] auto EnsureInitialized(app::EngineContext& engine) -> Result<void> {
        auto init = runtime.EnsureInitialized(engine, state.diagnostics.runtime);
        if (init.IsErr()) {
            return init;
        }
        if (!state.hasDocument) {
            CreateNewButtonDocument(state);
            ValidateCurrentDocument(state);
        }
        return Result<void>::Ok();
    }
};

UiWorkbenchRenderPath::UiWorkbenchRenderPath() noexcept = default;
UiWorkbenchRenderPath::~UiWorkbenchRenderPath() = default;

auto UiWorkbenchRenderPath::Create(app::EngineContext& context, const std::string& shaderDir)
    -> Result<std::unique_ptr<UiWorkbenchRenderPath>> {
    auto validate = ValidateContext(context);
    if (validate.IsErr()) {
        return Result<std::unique_ptr<UiWorkbenchRenderPath>>::Err(
            validate.GetError(), std::string(validate.GetMessage()));
    }
    auto path = std::make_unique<UiWorkbenchRenderPath>();
    path->impl_ = std::make_unique<Impl>();
    path->impl_->runtime.SetShaderDir(shaderDir);
    return Result<std::unique_ptr<UiWorkbenchRenderPath>>::Ok(std::move(path));
}

auto UiWorkbenchRenderPath::Name() const noexcept -> std::string_view {
    return "ui_workbench_lab";
}

auto UiWorkbenchRenderPath::Tick(app::EngineContext& engine) -> Result<void> {
    auto init = impl_->EnsureInitialized(engine);
    if (init.IsErr()) {
        return init;
    }
    auto begin = impl_->runtime.BeginFrame(engine);
    if (begin.IsErr()) {
        return begin;
    }
    FrameScope frame{impl_->runtime, engine};

    auto drawContext = impl_->runtime.CreateDrawContext();
    if (drawContext.IsErr()) {
        return Result<void>::Err(drawContext.GetError(), "UI Workbench draw context: " +
                                                             std::string(drawContext.GetMessage()));
    }
    auto ui = drawContext.Unwrap();
    auto dguiContext = dgui::BeginDguiFrame(ui);
    const dgui::DguiContext* dgui = nullptr;
    impl_->state.diagnostics.dgui.clear();
    if (dguiContext.IsOk()) {
        dgui = &dguiContext.Unwrap();
    } else {
        impl_->state.diagnostics.dgui = "DGUI frame: " + std::string(dguiContext.GetMessage());
    }

    DrawWorkbench(impl_->state, dgui);

    auto end = frame.End();
    if (end.IsErr()) {
        return end;
    }
    return Result<void>::Ok();
}

auto UiWorkbenchRenderPath::BuildFrameGraph(app::RenderPathFrameContext& context) -> Result<void> {
    auto& builder = context.frameGraph.GetBuilder();
    if (context.engine.rhiDevice == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData, "UI Workbench requires an RHI device");
    }
    if (!context.renderFrameResource.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "UI Workbench requires a render frame resource context");
    }
    if (context.renderFrameResource->framesInFlight != UiWorkbenchRuntimeHost::kFramesInFlight) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "UI Workbench render frame resource framesInFlight does not match ImGui setup");
    }
    auto swapchainResult = context.engine.rhiDevice->GetSwapchain();
    if (swapchainResult.IsErr()) {
        return Result<void>::Err(swapchainResult.GetError(),
                                 "UI Workbench swapchain declaration failed: " +
                                     std::string(swapchainResult.GetMessage()));
    }
    const auto& swapchain = swapchainResult.Unwrap().get();
    const auto backbuffer = builder.ImportBackbuffer(
        "swapchain", frame_graph::FrameGraphTextureDesc{
                         .width = swapchain.GetWidth(),
                         .height = swapchain.GetHeight(),
                         .format = swapchain.GetFormat(),
                         .initialState = rhi::ResourceState::Present,
                         .debugName = "swapchain",
                         .importedOwnership = frame_graph::ImportedResourceOwnership::Swapchain,
                         .lifetime = frame_graph::FrameResourceLifetime::ImportedCurrentFrame,
                         .outputKind = frame_graph::FrameOutputKind::Swapchain,
                         .outputPolicy = frame_graph::FrameOutputPolicy::DirectPresent,
                         .frameSerial = context.renderFrameResource->frameSerial,
                         .frameSlot = context.renderFrameResource->frameSlot,
                     });
    const std::uint32_t renderFrameSlot = context.renderFrameResource->frameSlot;

    auto passResult = builder.BeginPass(
        "ui_workbench_lab_swapchain", frame_graph::PassType::Graphics,
        [this, renderFrameSlot](frame_graph::ExecuteContext& ctx) -> Result<void> {
            auto swapchainResult = ctx.device.GetSwapchain();
            if (swapchainResult.IsErr()) {
                return Result<void>::Err(swapchainResult.GetError(),
                                         "UI Workbench swapchain pass: " +
                                             std::string(swapchainResult.GetMessage()));
            }
            const auto& swapchain = swapchainResult.Unwrap().get();

            rhi::RenderingInfo renderingInfo;
            renderingInfo.colorAttachment.target.kind =
                rhi::RenderingAttachmentTargetKind::Swapchain;
            renderingInfo.colorAttachment.format = swapchain.GetFormat();
            renderingInfo.colorAttachment.clearColor = {0.015F, 0.016F, 0.018F, 1.0F};
            renderingInfo.colorAttachment.loadOp = rhi::LoadOp::Clear;
            renderingInfo.colorAttachment.storeOp = rhi::StoreOp::Store;
            renderingInfo.colorAttachment.finalState = rhi::ResourceState::Present;
            renderingInfo.renderWidth = swapchain.GetWidth();
            renderingInfo.renderHeight = swapchain.GetHeight();
            renderingInfo.transitionPolicy = rhi::RenderingTransitionPolicy::External;

            auto beginResult = ctx.commandList.BeginRendering(renderingInfo);
            if (beginResult.IsErr()) {
                return beginResult;
            }
            auto renderResult = impl_->runtime.Render(ctx.commandList, renderFrameSlot);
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

void UiWorkbenchRenderPath::OnFramebufferResized(app::EngineContext&, std::uint32_t,
                                                 std::uint32_t) {}

void UiWorkbenchRenderPath::Shutdown(app::EngineContext&) {
    impl_->runtime.Shutdown();
    DUCT_LOG_INFO(kLogCategory, "UI Workbench render path shut down");
}

auto UiWorkbenchRenderPath::HandleEvent(app::EngineContext&, const platform::Event& event)
    -> Result<app::EventRouteResult> {
    using ET = platform::EventType;
    using ER = app::EventRouteResult;

    if (!impl_->runtime.IsInitialized()) {
        return Result<ER>::Ok(ER::PassThrough);
    }

    auto process = impl_->runtime.ProcessEvent(event);
    if (process.IsErr()) {
        return Result<ER>::Err(process.GetError(), std::string(process.GetMessage()));
    }

    switch (event.type) {
    case ET::Quit:
    case ET::WindowClose:
    case ET::WindowFramebufferResize:
        return Result<ER>::Ok(ER::PassThrough);
    default:
        break;
    }

    if (impl_->runtime.WantCaptureMouse() || impl_->runtime.WantCaptureKeyboard()) {
        return Result<ER>::Ok(ER::Consumed);
    }
    return Result<ER>::Ok(ER::PassThrough);
}

} // namespace duct::ui_workbench_lab
