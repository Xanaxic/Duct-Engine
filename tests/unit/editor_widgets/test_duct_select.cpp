#include "tests/unit/dgui/dgui_test_frame.h"

#include "engine/ui/editor_widgets/duct_select.h"
#include "engine/ui/ui_runtime/generated/editor_icon_manifest.generated.h"
#include "engine/ui/ui_runtime/ui_icon_registry.h"
#include "engine/ui/ui_runtime/ui_texture_policy.h"
#include "engine/ui/ui_theme/ui_theme.h"

#include <gtest/gtest.h>

#include <array>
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
inline constexpr std::array<duct::editor_widgets::DuctSelectOptionDesc, 2> kOptions{{
    {.id = {.value = "debug"}, .label = "Debug"},
    {.id = {.value = "release"}, .label = "Release"},
}};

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

struct SelectFixture {
    duct::ui_theme::UiThemeRuntimeStore theme;
    duct::ui_runtime::UiIconRegistry icons;
    duct::ui_runtime::UiTexturePolicy texturePolicy;
    duct::ui_runtime::UiDrawContext ui;

    SelectFixture() {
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

[[nodiscard]] auto MakeDesc() -> duct::editor_widgets::DuctSelectDesc {
    return {
        .id = {.value = "test.ordinary_select"},
        .rect = {.min = {.x = 20.0F, .y = 30.0F}, .max = {.x = 180.0F, .y = 62.0F}},
        .options = kOptions,
        .selectedOption = {.value = "debug"},
    };
}

[[nodiscard]] auto DrawSelect(duct::dgui::DguiRuntime& runtime, SelectFixture& fixture,
                              const duct::editor_widgets::DuctSelectDesc& desc)
    -> duct::Result<duct::editor_widgets::DuctSelectResult> {
    duct::dgui::test::ImGuiWindowScope window{"ordinary select", 320.0F, 220.0F};
    auto frameResult = duct::dgui::test::BeginFrame(runtime, fixture.ui);
    if (frameResult.IsErr()) {
        return duct::Result<duct::editor_widgets::DuctSelectResult>::Err(
            std::move(frameResult).TakeError());
    }
    auto frame = std::move(frameResult).Unwrap();
    auto canvasResult = duct::dgui::DguiCanvas::Create(frame);
    if (canvasResult.IsErr()) {
        return duct::Result<duct::editor_widgets::DuctSelectResult>::Err(
            std::move(canvasResult).TakeError());
    }
    auto canvas = std::move(canvasResult).Unwrap();
    auto result = duct::editor_widgets::DuctSelect(frame.Context(), canvas, desc);
    auto ended = frame.End();
    if (result.IsErr()) {
        return result;
    }
    if (ended.IsErr()) {
        return duct::Result<duct::editor_widgets::DuctSelectResult>::Err(
            std::move(ended).TakeError());
    }
    return result;
}

[[nodiscard]] auto FindOpenPopup() noexcept -> const ImGuiWindow* {
    if (GImGui == nullptr) {
        return nullptr;
    }
    for (const ImGuiWindow* window : GImGui->Windows) {
        if ((window->Flags & ImGuiWindowFlags_Popup) != 0) {
            return window;
        }
    }
    return nullptr;
}

} // namespace

TEST(DuctSelect, RejectsInvalidStaticContractsBeforeDrawing) {
    duct::dgui::DguiCanvas inactiveCanvas;
    const duct::dgui::DguiFrame inactiveFrame;
    const auto& inactiveContext = inactiveFrame.Context();

    auto empty = MakeDesc();
    empty.options = {};
    auto emptyResult = duct::editor_widgets::DuctSelect(inactiveContext, inactiveCanvas, empty);
    ASSERT_TRUE(emptyResult.IsErr());
    EXPECT_EQ(emptyResult.GetError().Code(), duct::ErrorCode::InvalidData);

    auto missing = MakeDesc();
    missing.selectedOption = {.value = "missing"};
    auto missingResult = duct::editor_widgets::DuctSelect(inactiveContext, inactiveCanvas, missing);
    ASSERT_TRUE(missingResult.IsErr());
    EXPECT_EQ(missingResult.GetError().Code(), duct::ErrorCode::InvalidData);

    constexpr std::array<duct::editor_widgets::DuctSelectOptionDesc, 2> duplicates{{
        {.id = {.value = "same"}, .label = "First"},
        {.id = {.value = "same"}, .label = "Second"},
    }};
    auto duplicate = MakeDesc();
    duplicate.options = duplicates;
    duplicate.selectedOption = {.value = "same"};
    auto duplicateResult =
        duct::editor_widgets::DuctSelect(inactiveContext, inactiveCanvas, duplicate);
    ASSERT_TRUE(duplicateResult.IsErr());
    EXPECT_EQ(duplicateResult.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(DuctSelect, TriggerOpensPopupWithoutCyclingSelection) {
    duct::dgui::test::ImGuiContextGuard guard(320.0F, 220.0F);
    SelectFixture fixture;
    duct::dgui::DguiRuntime runtime;
    const auto desc = MakeDesc();

    ASSERT_TRUE(DrawSelect(runtime, fixture, desc).IsOk());
    duct::dgui::test::QueueMousePosition(80.0F, 46.0F);
    duct::dgui::test::QueuePrimaryMouseButton(true);
    ASSERT_TRUE(DrawSelect(runtime, fixture, desc).IsOk());
    duct::dgui::test::QueueMousePosition(80.0F, 46.0F);
    duct::dgui::test::QueuePrimaryMouseButton(false);
    auto opened = DrawSelect(runtime, fixture, desc);

    ASSERT_TRUE(opened.IsOk()) << opened.GetError().Message();
    EXPECT_TRUE(opened.Unwrap().popupVisible);
    EXPECT_FALSE(opened.Unwrap().committedOption.has_value());
}

TEST(DuctSelect, OptionCommitsBorrowedIdentityExactlyOnce) {
    duct::dgui::test::ImGuiContextGuard guard(320.0F, 220.0F);
    SelectFixture fixture;
    duct::dgui::DguiRuntime runtime;
    const auto desc = MakeDesc();

    ASSERT_TRUE(DrawSelect(runtime, fixture, desc).IsOk());
    duct::dgui::test::QueueMousePosition(80.0F, 46.0F);
    duct::dgui::test::QueuePrimaryMouseButton(true);
    ASSERT_TRUE(DrawSelect(runtime, fixture, desc).IsOk());
    duct::dgui::test::QueueMousePosition(80.0F, 46.0F);
    duct::dgui::test::QueuePrimaryMouseButton(false);
    auto opened = DrawSelect(runtime, fixture, desc);
    ASSERT_TRUE(opened.IsOk()) << opened.GetError().Message();
    ASSERT_TRUE(opened.Unwrap().popupVisible);
    auto stabilized = DrawSelect(runtime, fixture, desc);
    ASSERT_TRUE(stabilized.IsOk()) << stabilized.GetError().Message();
    ASSERT_TRUE(stabilized.Unwrap().popupVisible);

    const ImGuiWindow* popup = FindOpenPopup();
    ASSERT_NE(popup, nullptr);
    ASSERT_TRUE(popup->DC.CursorMaxPos.y > popup->DC.CursorStartPos.y);
    const float secondOptionX = (popup->WorkRect.Min.x + popup->WorkRect.Max.x) * 0.5F;
    const float secondOptionY = popup->DC.CursorStartPos.y +
                                (popup->DC.CursorMaxPos.y - popup->DC.CursorStartPos.y) * 0.75F;
    const float popupStartY = popup->DC.CursorStartPos.y;
    const float popupMaxY = popup->DC.CursorMaxPos.y;
    const float popupWorkMinX = popup->WorkRect.Min.x;
    const float popupWorkMaxX = popup->WorkRect.Max.x;

    duct::dgui::test::QueueMousePosition(secondOptionX, secondOptionY);
    duct::dgui::test::QueuePrimaryMouseButton(true);
    auto pressed = DrawSelect(runtime, fixture, desc);
    ASSERT_TRUE(pressed.IsOk()) << pressed.GetError().Message();
    EXPECT_TRUE(pressed.Unwrap().popupVisible);
    duct::dgui::test::QueueMousePosition(secondOptionX, secondOptionY);
    duct::dgui::test::QueuePrimaryMouseButton(false);
    auto committed = DrawSelect(runtime, fixture, desc);

    ASSERT_TRUE(committed.IsOk()) << committed.GetError().Message();
    ASSERT_TRUE(committed.Unwrap().committedOption.has_value())
        << "click=(" << secondOptionX << ", " << secondOptionY << "), popup x=[" << popupWorkMinX
        << ", " << popupWorkMaxX << "], popup y=[" << popupStartY << ", " << popupMaxY
        << "], visible=" << committed.Unwrap().popupVisible;
    EXPECT_EQ(committed.Unwrap().committedOption->value, "release");
    EXPECT_FALSE(committed.Unwrap().popupVisible);

    auto followingFrame = DrawSelect(runtime, fixture, desc);
    ASSERT_TRUE(followingFrame.IsOk()) << followingFrame.GetError().Message();
    EXPECT_FALSE(followingFrame.Unwrap().committedOption.has_value());
}

TEST(DuctSelect, OpenTriggerClosesPopupWithoutCommitting) {
    duct::dgui::test::ImGuiContextGuard guard(320.0F, 220.0F);
    SelectFixture fixture;
    duct::dgui::DguiRuntime runtime;
    const auto desc = MakeDesc();

    ASSERT_TRUE(DrawSelect(runtime, fixture, desc).IsOk());
    duct::dgui::test::QueueMousePosition(80.0F, 46.0F);
    duct::dgui::test::QueuePrimaryMouseButton(true);
    ASSERT_TRUE(DrawSelect(runtime, fixture, desc).IsOk());
    duct::dgui::test::QueueMousePosition(80.0F, 46.0F);
    duct::dgui::test::QueuePrimaryMouseButton(false);
    auto opened = DrawSelect(runtime, fixture, desc);
    ASSERT_TRUE(opened.IsOk()) << opened.GetError().Message();
    ASSERT_TRUE(opened.Unwrap().popupVisible);
    ASSERT_TRUE(DrawSelect(runtime, fixture, desc).IsOk());

    duct::dgui::test::QueueMousePosition(80.0F, 46.0F);
    duct::dgui::test::QueuePrimaryMouseButton(true);
    ASSERT_TRUE(DrawSelect(runtime, fixture, desc).IsOk());
    duct::dgui::test::QueueMousePosition(80.0F, 46.0F);
    duct::dgui::test::QueuePrimaryMouseButton(false);
    auto closed = DrawSelect(runtime, fixture, desc);

    ASSERT_TRUE(closed.IsOk()) << closed.GetError().Message();
    EXPECT_FALSE(closed.Unwrap().popupVisible);
    EXPECT_FALSE(closed.Unwrap().committedOption.has_value());
}

TEST(DuctSelect, DisabledTriggerNeverOpensOrCommits) {
    duct::dgui::test::ImGuiContextGuard guard(320.0F, 220.0F);
    SelectFixture fixture;
    duct::dgui::DguiRuntime runtime;
    auto desc = MakeDesc();
    desc.disabled = true;

    ASSERT_TRUE(DrawSelect(runtime, fixture, desc).IsOk());
    duct::dgui::test::QueueMousePosition(80.0F, 46.0F);
    duct::dgui::test::QueuePrimaryMouseButton(true);
    ASSERT_TRUE(DrawSelect(runtime, fixture, desc).IsOk());
    duct::dgui::test::QueueMousePosition(80.0F, 46.0F);
    duct::dgui::test::QueuePrimaryMouseButton(false);
    auto released = DrawSelect(runtime, fixture, desc);

    ASSERT_TRUE(released.IsOk()) << released.GetError().Message();
    EXPECT_FALSE(released.Unwrap().popupVisible);
    EXPECT_FALSE(released.Unwrap().committedOption.has_value());
}
