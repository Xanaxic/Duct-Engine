#include "tests/unit/dgui/dgui_test_frame.h"

#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/dgui/dgui_gizmo.h"
#include "engine/ui/ui_runtime/generated/editor_icon_manifest.generated.h"
#include "engine/ui/ui_runtime/ui_icon_registry.h"
#include "engine/ui/ui_runtime/ui_texture_policy.h"

#include <gtest/gtest.h>
#include <imgui.h>

#include <algorithm>
#include <array>
#include <limits>
#include <string_view>
#include <utility>

namespace {

class ImGuiContextGuard {
  public:
    ImGuiContextGuard() {
        IMGUI_CHECKVERSION();
        context_ = ImGui::CreateContext();
        ImGui::SetCurrentContext(context_);
        duct::dgui::test::AddLogicalTestFont();
        unsigned char* pixels = nullptr;
        int width = 0;
        int height = 0;
        ImGui::GetIO().Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);
        ImGui::GetIO().Fonts->SetTexID(static_cast<ImTextureID>(1));
        ImGui::GetIO().DisplaySize = ImVec2{320.0F, 240.0F};
    }

    ~ImGuiContextGuard() {
        if (context_ != nullptr) {
            ImGui::DestroyContext(context_);
        }
    }

    ImGuiContextGuard(const ImGuiContextGuard&) = delete;
    auto operator=(const ImGuiContextGuard&) -> ImGuiContextGuard& = delete;

  private:
    ImGuiContext* context_ = nullptr;
};

class StubFontResolver final : public duct::ui_theme::IUiFontResolver {
  public:
    auto ResolveFont(const duct::ui_theme::UiFontSpec& spec)
        -> duct::Result<duct::ui_theme::UiFontBinding> override {
        if (spec.family.empty() || spec.style.empty() || spec.sizePx <= 0.0F) {
            return duct::Result<duct::ui_theme::UiFontBinding>::Err(
                duct::ErrorCode::InvalidData, "StubFontResolver: invalid font spec",
                duct::ErrorSubsystem::Editor);
        }
        return duct::Result<duct::ui_theme::UiFontBinding>::Ok(duct::ui_theme::UiFontBinding{
            .handle = duct::ui_theme::UiFontHandle{.slot = 1, .generation = 1},
            .sizePx = spec.sizePx,
        });
    }
};

struct DguiFrameFixture {
    duct::ui_theme::UiThemeRuntimeStore theme{};
    duct::ui_runtime::UiIconRegistry icons{};
    duct::ui_runtime::UiTexturePolicy texturePolicy{};
    duct::ui_runtime::UiDrawContext ui{};

    DguiFrameFixture() {
        StubFontResolver fonts;
        auto source = duct::ui_theme::MakeThemeSource(duct::ui_theme::UiThemeId::EditorGraphite);
        EXPECT_TRUE(source.IsOk()) << source.GetError().Message();
        auto tokens = duct::ui_theme::ResolveThemeTokens(source.Unwrap(), fonts, 1.0F, 1.0F);
        EXPECT_TRUE(tokens.IsOk()) << tokens.GetError().Message();
        auto appliedTheme = theme.Apply(tokens.Unwrap());
        EXPECT_TRUE(appliedTheme.IsOk()) << appliedTheme.GetError().Message();

        std::array<duct::ui_runtime::UiIconAtlasDesc,
                   duct::ui_runtime::kGeneratedEditorIconAtlasLayouts.size()>
            atlases{};
        for (std::size_t i = 0; i < atlases.size(); ++i) {
            const auto& layout = duct::ui_runtime::kGeneratedEditorIconAtlasLayouts[i];
            atlases[i] = duct::ui_runtime::UiIconAtlasDesc{
                .texture = duct::ui_runtime::UiTextureHandle::Unpack(0x0000000200000001ULL + i),
                .width = layout.width,
                .height = layout.height,
            };
        }
        auto appliedIcons =
            icons.ApplyAtlases(atlases, duct::ui_runtime::GeneratedEditorIconManifest());
        EXPECT_TRUE(appliedIcons.IsOk()) << appliedIcons.GetError().Message();

        const duct::ui_runtime::UiTextureRoleAvailabilityDesc availability{
            .role = duct::ui_runtime::UiTextureRole::IconAtlas,
            .availableSlots = 1,
        };
        duct::ui_runtime::UiTexturePolicyDesc policyDesc{};
        policyDesc.availability = &availability;
        policyDesc.availabilityCount = 1;
        auto initializedPolicy = texturePolicy.Initialize(policyDesc);
        EXPECT_TRUE(initializedPolicy.IsOk()) << initializedPolicy.GetError().Message();

        ui = duct::ui_runtime::UiDrawContext{
            .theme = &theme,
            .icons = &icons,
            .texturePolicy = &texturePolicy,
        };
    }
};

[[nodiscard]] auto ValidGizmoDesc() -> duct::dgui::DguiGizmoDesc {
    return duct::dgui::DguiGizmoDesc{
        .view = duct::math::float4x4::Identity(),
        .projection = duct::math::float4x4::Identity(),
        .objectMatrix = duct::math::float4x4::Identity(),
        .viewportRect =
            duct::dgui::DguiRect{
                .min = {.x = 0.0F, .y = 0.0F},
                .max = {.x = 320.0F, .y = 240.0F},
            },
    };
}

} // namespace

TEST(DguiGizmo, InvalidOperationIsRejectedBeforeNativeContext) {
    auto desc = ValidGizmoDesc();
    desc.operation = static_cast<duct::dgui::DguiGizmoOperation>(255);
    duct::dgui::DguiCanvas canvas;

    auto result = duct::dgui::DrawGizmo(canvas, duct::dgui::DguiFrame{}.Context(), desc);

    ASSERT_TRUE(result.IsErr());
    EXPECT_NE(result.GetError().Message().find("operation"), std::string_view::npos);
}

TEST(DguiGizmo, MissingContextIsExplicitError) {
    duct::dgui::DguiCanvas canvas;
    auto result =
        duct::dgui::DrawGizmo(canvas, duct::dgui::DguiFrame{}.Context(), ValidGizmoDesc());

    ASSERT_TRUE(result.IsErr());
    EXPECT_NE(result.GetError().Message().find("DguiContext"), std::string_view::npos);
}

TEST(DguiGizmo, InvalidViewWidgetSizeIsRejected) {
    duct::dgui::DguiViewGizmoDesc desc{};
    desc.view = duct::math::float4x4::Identity();
    desc.viewportRect = ValidGizmoDesc().viewportRect;
    desc.widgetSize = 0.0F;
    duct::dgui::DguiCanvas canvas;

    auto result = duct::dgui::DrawViewGizmo(canvas, duct::dgui::DguiFrame{}.Context(), desc);

    ASSERT_TRUE(result.IsErr());
    EXPECT_NE(result.GetError().Message().find("widget size"), std::string_view::npos);
}

TEST(DguiGizmo, ValidGizmoUsesTheBoundCanvasDrawList) {
    ImGuiContextGuard guard;
    DguiFrameFixture fixture;
    duct::dgui::DguiRuntime runtime;
    auto frameResult = duct::dgui::test::BeginFrame(runtime, fixture.ui);
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();

    ImGui::NewFrame();
    ImGui::SetNextWindowPos(ImVec2{0.0F, 0.0F});
    ImGui::SetNextWindowSize(ImVec2{320.0F, 240.0F});
    ImGui::Begin("DGUI gizmo");
    auto canvasResult = duct::dgui::DguiCanvas::Create(frame);
    ASSERT_TRUE(canvasResult.IsOk()) << canvasResult.GetError().Message();
    auto canvas = std::move(canvasResult).Unwrap();
    auto result = duct::dgui::DrawGizmo(canvas, frame.Context(), ValidGizmoDesc());
    ImGui::End();
    auto ended = frame.End();
    EXPECT_TRUE(ended.IsOk()) << ended.GetError().Message();
    ImGui::Render();

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_FALSE(result.Unwrap().changed);
}

TEST(DguiGizmo, VulkanProjectionPlacesTheGizmoAtTheRenderedScreenAnchor) {
    ImGuiContextGuard guard;
    DguiFrameFixture fixture;
    duct::dgui::DguiRuntime runtime;
    auto frameResult = duct::dgui::test::BeginFrame(runtime, fixture.ui);
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();

    ImGui::NewFrame();
    ImGui::SetNextWindowPos(ImVec2{0.0F, 0.0F});
    ImGui::SetNextWindowSize(ImVec2{320.0F, 240.0F});
    ImGui::Begin("DGUI gizmo projection");
    auto canvasResult = duct::dgui::DguiCanvas::Create(frame);
    ASSERT_TRUE(canvasResult.IsOk()) << canvasResult.GetError().Message();
    auto canvas = std::move(canvasResult).Unwrap();

    auto desc = ValidGizmoDesc();
    desc.objectMatrix.m[3][1] = 0.5F;
    desc.objectMatrix.m[3][2] = 0.5F;

    ImDrawList* drawList = ImGui::GetWindowDrawList();
    const int firstGizmoVertex = drawList->VtxBuffer.Size;
    auto result = duct::dgui::DrawGizmo(canvas, frame.Context(), desc);

    float minimumWhiteY = std::numeric_limits<float>::max();
    float maximumWhiteY = std::numeric_limits<float>::lowest();
    int whiteVertexCount = 0;
    for (int index = firstGizmoVertex; index < drawList->VtxBuffer.Size; ++index) {
        const ImDrawVert& vertex = drawList->VtxBuffer[index];
        if (vertex.col != IM_COL32_WHITE) {
            continue;
        }
        minimumWhiteY = std::min(minimumWhiteY, vertex.pos.y);
        maximumWhiteY = std::max(maximumWhiteY, vertex.pos.y);
        ++whiteVertexCount;
    }

    ImGui::End();
    auto ended = frame.End();
    EXPECT_TRUE(ended.IsOk()) << ended.GetError().Message();
    ImGui::Render();

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    ASSERT_GT(whiteVertexCount, 0);
    constexpr float kExpectedRenderedScreenY = 180.0F;
    EXPECT_NEAR((minimumWhiteY + maximumWhiteY) * 0.5F, kExpectedRenderedScreenY, 0.5F);
}

TEST(DguiGizmo, DrawRejectsACanvasBoundToAnotherWindow) {
    ImGuiContextGuard guard;
    DguiFrameFixture fixture;
    duct::dgui::DguiRuntime runtime;
    auto frameResult = duct::dgui::test::BeginFrame(runtime, fixture.ui);
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();

    ImGui::NewFrame();
    ImGui::SetNextWindowPos(ImVec2{0.0F, 0.0F});
    ImGui::SetNextWindowSize(ImVec2{160.0F, 120.0F});
    ImGui::Begin("DGUI gizmo host");
    auto canvasResult = duct::dgui::DguiCanvas::Create(frame);
    ASSERT_TRUE(canvasResult.IsOk()) << canvasResult.GetError().Message();
    auto canvas = std::move(canvasResult).Unwrap();
    ImGui::End();

    ImGui::SetNextWindowPos(ImVec2{160.0F, 0.0F});
    ImGui::SetNextWindowSize(ImVec2{160.0F, 120.0F});
    ImGui::Begin("DGUI gizmo other");
    auto result = duct::dgui::DrawGizmo(canvas, frame.Context(), ValidGizmoDesc());
    ImGui::End();
    auto ended = frame.End();
    EXPECT_TRUE(ended.IsOk()) << ended.GetError().Message();
    ImGui::Render();

    ASSERT_TRUE(result.IsErr());
    EXPECT_NE(result.GetError().Message().find("bound native window"), std::string_view::npos);
}
