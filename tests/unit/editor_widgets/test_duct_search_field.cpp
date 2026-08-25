#include "tests/unit/dgui/dgui_test_frame.h"

#include "engine/ui/editor_widgets/duct_search_field.h"
#include "engine/ui/ui_runtime/generated/editor_icon_manifest.generated.h"
#include "engine/ui/ui_runtime/ui_icon_registry.h"
#include "engine/ui/ui_runtime/ui_texture_policy.h"
#include "engine/ui/ui_theme/ui_theme.h"
#include "tests/support/ui_layout_scale_test_support.h"

#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <string>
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

struct SearchFixture {
    duct::ui_theme::UiThemeRuntimeStore theme;
    duct::ui_runtime::UiIconRegistry icons;
    duct::ui_runtime::UiTexturePolicy texturePolicy;
    duct::ui_runtime::UiDrawContext ui;

    SearchFixture() {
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

[[nodiscard]] auto MakeHierarchyDesc(std::string* value)
    -> duct::editor_widgets::DuctSearchFieldDesc {
    return {
        .id = {.value = "editor.scene.hierarchy.filter"},
        .rect = {.min = {.x = 20.0F, .y = 40.0F}, .max = {.x = 220.0F, .y = 62.0F}},
        .kind = duct::editor_widgets::DuctSearchFieldKind::Hierarchy,
        .placeholder = "Filter scene...",
        .value = value,
        .font = duct::ui_theme::UiFontRole::Body,
        .scale = duct::test::MakeUiLayoutScale(),
    };
}

[[nodiscard]] auto DrawSearch(duct::dgui::DguiRuntime& runtime, SearchFixture& fixture,
                              const duct::editor_widgets::DuctSearchFieldDesc& desc)
    -> duct::Result<duct::editor_widgets::DuctSearchFieldResult> {
    duct::dgui::test::ImGuiWindowScope window{"ordinary search", 320.0F, 180.0F};
    auto frameResult = duct::dgui::test::BeginFrame(runtime, fixture.ui);
    if (frameResult.IsErr()) {
        return duct::Result<duct::editor_widgets::DuctSearchFieldResult>::Err(
            std::move(frameResult).TakeError());
    }
    auto frame = std::move(frameResult).Unwrap();
    auto canvasResult = duct::dgui::DguiCanvas::Create(frame);
    if (canvasResult.IsErr()) {
        return duct::Result<duct::editor_widgets::DuctSearchFieldResult>::Err(
            std::move(canvasResult).TakeError());
    }
    auto canvas = std::move(canvasResult).Unwrap();
    auto result = duct::editor_widgets::DuctSearchField(frame.Context(), canvas, desc);
    auto ended = frame.End();
    if (result.IsErr()) {
        return result;
    }
    if (ended.IsErr()) {
        return duct::Result<duct::editor_widgets::DuctSearchFieldResult>::Err(
            std::move(ended).TakeError());
    }
    return result;
}

} // namespace

TEST(DuctSearchField, RejectsInvalidStaticContractsBeforeDrawing) {
    duct::dgui::DguiCanvas inactiveCanvas;
    const duct::dgui::DguiFrame inactiveFrame;
    const auto& inactiveContext = inactiveFrame.Context();
    std::string value;

    auto missingId = MakeHierarchyDesc(&value);
    missingId.id = {};
    auto missingIdResult =
        duct::editor_widgets::DuctSearchField(inactiveContext, inactiveCanvas, missingId);
    ASSERT_TRUE(missingIdResult.IsErr());
    EXPECT_EQ(missingIdResult.GetError().Code(), duct::ErrorCode::InvalidData);

    auto missingValue = MakeHierarchyDesc(nullptr);
    auto missingValueResult =
        duct::editor_widgets::DuctSearchField(inactiveContext, inactiveCanvas, missingValue);
    ASSERT_TRUE(missingValueResult.IsErr());
    EXPECT_EQ(missingValueResult.GetError().Code(), duct::ErrorCode::InvalidData);

    auto missingPlaceholder = MakeHierarchyDesc(&value);
    missingPlaceholder.placeholder = {};
    auto missingPlaceholderResult =
        duct::editor_widgets::DuctSearchField(inactiveContext, inactiveCanvas, missingPlaceholder);
    ASSERT_TRUE(missingPlaceholderResult.IsErr());
    EXPECT_EQ(missingPlaceholderResult.GetError().Code(), duct::ErrorCode::InvalidData);

    char buffer[8]{};
    auto managerWithoutBuffer = MakeHierarchyDesc(&value);
    managerWithoutBuffer.kind = duct::editor_widgets::DuctSearchFieldKind::ProjectManager;
    auto managerWithoutBufferResult = duct::editor_widgets::DuctSearchField(
        inactiveContext, inactiveCanvas, managerWithoutBuffer);
    ASSERT_TRUE(managerWithoutBufferResult.IsErr());
    EXPECT_EQ(managerWithoutBufferResult.GetError().Code(), duct::ErrorCode::InvalidData);

    auto manager = MakeHierarchyDesc(nullptr);
    manager.kind = duct::editor_widgets::DuctSearchFieldKind::ProjectManager;
    manager.placeholder = "Search projects...";
    manager.buffer = buffer;
    manager.bufferSize = sizeof(buffer);
    manager.value = &value;
    auto mixedStorageResult =
        duct::editor_widgets::DuctSearchField(inactiveContext, inactiveCanvas, manager);
    ASSERT_TRUE(mixedStorageResult.IsErr());
    EXPECT_EQ(mixedStorageResult.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(DuctSearchField, HierarchyKindDrawsWithoutOwningProductState) {
    duct::dgui::test::ImGuiContextGuard guard(320.0F, 180.0F);
    SearchFixture fixture;
    duct::dgui::DguiRuntime runtime;
    std::string value{"Cube"};
    auto result = DrawSearch(runtime, fixture, MakeHierarchyDesc(&value));
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_EQ(value, "Cube");
}

TEST(DuctSearchField, WorkTrayAndProjectManagerKindsDraw) {
    duct::dgui::test::ImGuiContextGuard guard(320.0F, 180.0F);
    SearchFixture fixture;
    duct::dgui::DguiRuntime runtime;
    std::string logs;
    const duct::editor_widgets::DuctSearchFieldDesc tray{
        .id = {.value = "editor.output_log.search"},
        .rect = {.min = {.x = 20.0F, .y = 40.0F}, .max = {.x = 228.0F, .y = 64.0F}},
        .kind = duct::editor_widgets::DuctSearchFieldKind::WorkTray,
        .placeholder = "Search logs...",
        .value = &logs,
        .font = duct::ui_theme::UiFontRole::Body,
        .scale = duct::test::MakeUiLayoutScale(),
    };
    auto trayResult = DrawSearch(runtime, fixture, tray);
    ASSERT_TRUE(trayResult.IsOk()) << trayResult.GetError().Message();

    char buffer[32]{};
    const duct::editor_widgets::DuctSearchFieldDesc manager{
        .id = {.value = "pm.projects.search"},
        .rect = {.min = {.x = 20.0F, .y = 80.0F}, .max = {.x = 354.0F, .y = 112.0F}},
        .kind = duct::editor_widgets::DuctSearchFieldKind::ProjectManager,
        .placeholder = "Search projects...",
        .buffer = buffer,
        .bufferSize = sizeof(buffer),
        .scale = duct::test::MakeUiLayoutScale(),
    };
    auto managerResult = DrawSearch(runtime, fixture, manager);
    ASSERT_TRUE(managerResult.IsOk()) << managerResult.GetError().Message();
}
