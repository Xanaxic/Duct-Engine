#include "engine/ui/editor_widgets/duct_checkbox.h"
#include "tests/support/ui_layout_scale_test_support.h"
#include "tests/unit/dgui/dgui_test_frame.h"

#include "engine/ui/ui_runtime/generated/editor_icon_manifest.generated.h"
#include "engine/ui/ui_runtime/ui_icon_registry.h"
#include "engine/ui/ui_runtime/ui_texture_policy.h"
#include "engine/ui/ui_theme/ui_theme.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <utility>

namespace {

constexpr auto MakeGeneratedTestAtlases() {
    std::array<duct::ui_runtime::UiIconAtlasDesc,
               duct::ui_runtime::kGeneratedEditorIconAtlasLayouts.size()>
        atlases{};
    for (std::size_t index = 0; index < atlases.size(); ++index) {
        const auto& layout = duct::ui_runtime::kGeneratedEditorIconAtlasLayouts[index];
        atlases[index] = duct::ui_runtime::UiIconAtlasDesc{
            .texture = duct::ui_runtime::UiTextureHandle::Unpack(0x0000000200000001ULL + index),
            .width = layout.width,
            .height = layout.height,
        };
    }
    return atlases;
}

inline constexpr auto kGeneratedTestAtlases = MakeGeneratedTestAtlases();

class TestFontResolver final : public duct::ui_theme::IUiFontResolver {
  public:
    auto ResolveFont(const duct::ui_theme::UiFontSpec& spec)
        -> duct::Result<duct::ui_theme::UiFontBinding> override {
        return duct::Result<duct::ui_theme::UiFontBinding>::Ok({
            .handle = {.slot = 1, .generation = 1},
            .sizePx = spec.sizePx,
        });
    }
};

struct CheckboxFixture {
    duct::ui_theme::UiThemeRuntimeStore theme;
    duct::ui_runtime::UiIconRegistry icons;
    duct::ui_runtime::UiTexturePolicy texturePolicy;
    duct::ui_runtime::UiDrawContext ui;

    CheckboxFixture() {
        TestFontResolver resolver;
        auto source = duct::ui_theme::MakeThemeSource(duct::ui_theme::UiThemeId::EditorGraphite);
        EXPECT_TRUE(source.IsOk()) << source.GetError().Message();
        auto tokens = duct::ui_theme::ResolveThemeTokens(source.Unwrap(), resolver, 1.0F, 1.0F);
        EXPECT_TRUE(tokens.IsOk()) << tokens.GetError().Message();
        EXPECT_TRUE(theme.Apply(tokens.Unwrap()).IsOk());
        EXPECT_TRUE(icons
                        .ApplyAtlases(kGeneratedTestAtlases,
                                      duct::ui_runtime::GeneratedEditorIconManifest())
                        .IsOk());
        const duct::ui_runtime::UiTextureRoleAvailabilityDesc availability{
            .role = duct::ui_runtime::UiTextureRole::IconAtlas,
            .availableSlots = 1,
        };
        duct::ui_runtime::UiTexturePolicyDesc policy{};
        policy.availability = &availability;
        policy.availabilityCount = 1;
        EXPECT_TRUE(texturePolicy.Initialize(policy).IsOk());
        ui = {.theme = &theme, .icons = &icons, .texturePolicy = &texturePolicy};
    }
};

[[nodiscard]] auto CheckboxRect(float x, float y, duct::ui_runtime::UiLayoutScale scale)
    -> duct::dgui::DguiRect {
    const float extent = 18.0F * scale.Value();
    return {.min = {.x = x, .y = y}, .max = {.x = x + extent, .y = y + extent}};
}

[[nodiscard]] auto QuadBounds(const ImDrawList& drawList, int firstVertex) -> duct::dgui::DguiRect {
    const auto* vertices = drawList.VtxBuffer.Data + firstVertex;
    float minX = vertices[0].pos.x;
    float minY = vertices[0].pos.y;
    float maxX = minX;
    float maxY = minY;
    for (int index = 1; index < 4; ++index) {
        minX = std::min(minX, vertices[index].pos.x);
        minY = std::min(minY, vertices[index].pos.y);
        maxX = std::max(maxX, vertices[index].pos.x);
        maxY = std::max(maxY, vertices[index].pos.y);
    }
    return {.min = {.x = minX, .y = minY}, .max = {.x = maxX, .y = maxY}};
}

} // namespace

TEST(DuctCheckbox, RejectsGeometryOutsideTheCatalogContract) {
    const duct::dgui::DguiFrame inactiveFrame;
    duct::dgui::DguiCanvas inactiveCanvas;
    const auto scale = duct::test::MakeUiLayoutScale();
    const duct::editor_widgets::DuctCheckboxDesc desc{
        .rect = {.min = {.x = 10.0F, .y = 10.0F}, .max = {.x = 27.0F, .y = 28.0F}},
        .state = duct::editor_widgets::DuctCheckboxState::Unchecked,
        .scale = scale,
    };

    const auto result =
        duct::editor_widgets::DrawDuctCheckbox(inactiveFrame.Context(), inactiveCanvas, desc);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(DuctCheckbox, CheckedMarkUsesPixelAlignedIconGeometryAtSupportedScales) {
    duct::dgui::test::ImGuiContextGuard guard(360.0F, 220.0F);
    duct::dgui::test::ImGuiWindowScope window{"checkbox checked", 360.0F, 220.0F};
    CheckboxFixture fixture;
    duct::dgui::DguiRuntime runtime;
    auto frameResult = duct::dgui::test::BeginFrame(runtime, fixture.ui);
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();
    auto canvasResult = duct::dgui::DguiCanvas::Create(frame);
    ASSERT_TRUE(canvasResult.IsOk()) << canvasResult.GetError().Message();
    auto canvas = std::move(canvasResult).Unwrap();
    ImDrawList* drawList = ImGui::GetWindowDrawList();
    ASSERT_NE(drawList, nullptr);
    const auto accent = frame.Context().ResolveColor(duct::ui_theme::UiColorRole::Accent);
    ASSERT_TRUE(accent.IsOk()) << accent.GetError().Message();
    const std::array scales{
        duct::test::MakeUiLayoutScale(duct::ui_runtime::UiUserScale::Percent100),
        duct::test::MakeUiLayoutScale(duct::ui_runtime::UiUserScale::Percent125),
        duct::test::MakeUiLayoutScale(duct::ui_runtime::UiUserScale::Percent150),
    };

    float y = 20.25F;
    for (const auto scale : scales) {
        const auto result = duct::editor_widgets::DrawDuctCheckbox(
            frame.Context(), canvas,
            {.rect = CheckboxRect(20.25F, y, scale),
             .state = duct::editor_widgets::DuctCheckboxState::Checked,
             .scale = scale});
        ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
        ASSERT_GE(drawList->VtxBuffer.Size, 4);
        const auto mark = QuadBounds(*drawList, drawList->VtxBuffer.Size - 4);
        const float expectedExtent = std::round(12.0F * scale.Value());
        EXPECT_FLOAT_EQ(mark.Width(), expectedExtent);
        EXPECT_FLOAT_EQ(mark.Height(), expectedExtent);
        EXPECT_FLOAT_EQ(mark.min.x, std::round(mark.min.x));
        EXPECT_FLOAT_EQ(mark.min.y, std::round(mark.min.y));
        EXPECT_FLOAT_EQ(mark.max.x, std::round(mark.max.x));
        EXPECT_FLOAT_EQ(mark.max.y, std::round(mark.max.y));
        const auto* markVertices = drawList->VtxBuffer.Data + drawList->VtxBuffer.Size - 4;
        EXPECT_NE(markVertices[0].uv.x, markVertices[1].uv.x);
        EXPECT_NE(markVertices[0].uv.y, markVertices[3].uv.y);
        for (int index = 0; index < 4; ++index) {
            EXPECT_EQ(markVertices[index].col, accent.Unwrap());
        }
        y += 50.0F;
    }

    EXPECT_TRUE(frame.End().IsOk());
}

TEST(DuctCheckbox, IndeterminateStateDrawsCenteredPixelAlignedAccentBar) {
    duct::dgui::test::ImGuiContextGuard guard(200.0F, 120.0F);
    duct::dgui::test::ImGuiWindowScope window{"checkbox indeterminate", 200.0F, 120.0F};
    CheckboxFixture fixture;
    duct::dgui::DguiRuntime runtime;
    auto frameResult = duct::dgui::test::BeginFrame(runtime, fixture.ui);
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();
    auto canvasResult = duct::dgui::DguiCanvas::Create(frame);
    ASSERT_TRUE(canvasResult.IsOk()) << canvasResult.GetError().Message();
    auto canvas = std::move(canvasResult).Unwrap();
    ImDrawList* drawList = ImGui::GetWindowDrawList();
    ASSERT_NE(drawList, nullptr);
    const auto accent = frame.Context().ResolveColor(duct::ui_theme::UiColorRole::Accent);
    ASSERT_TRUE(accent.IsOk()) << accent.GetError().Message();
    const auto scale = duct::test::MakeUiLayoutScale(duct::ui_runtime::UiUserScale::Percent125);

    const auto result = duct::editor_widgets::DrawDuctCheckbox(
        frame.Context(), canvas,
        {.rect = CheckboxRect(20.25F, 20.25F, scale),
         .state = duct::editor_widgets::DuctCheckboxState::Indeterminate,
         .scale = scale});

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    ASSERT_GE(drawList->VtxBuffer.Size, 4);
    const auto mark = QuadBounds(*drawList, drawList->VtxBuffer.Size - 4);
    EXPECT_FLOAT_EQ(mark.Width(), std::round(8.0F * scale.Value()));
    EXPECT_FLOAT_EQ(mark.Height(), std::round(2.0F * scale.Value()));
    EXPECT_FLOAT_EQ(mark.min.x, std::round(mark.min.x));
    EXPECT_FLOAT_EQ(mark.min.y, std::round(mark.min.y));
    EXPECT_FLOAT_EQ(mark.max.x, std::round(mark.max.x));
    EXPECT_FLOAT_EQ(mark.max.y, std::round(mark.max.y));
    const auto* markVertices = drawList->VtxBuffer.Data + drawList->VtxBuffer.Size - 4;
    for (int index = 0; index < 4; ++index) {
        EXPECT_EQ(markVertices[index].col, accent.Unwrap());
    }
    EXPECT_TRUE(frame.End().IsOk());
}
