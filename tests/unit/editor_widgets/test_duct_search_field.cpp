#include "tests/shared/ui_draw_test_support.h"
#include "tests/unit/dgui/dgui_test_frame.h"

#include "engine/ui/editor_widgets/duct_search_field.h"
#include "engine/ui/ui_theme/ui_theme.h"
#include "tests/support/ui_layout_scale_test_support.h"

#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <string>
#include <utility>

namespace {

[[nodiscard]] auto MakeHierarchyDesc(std::string* value) -> duct::editor_widgets::SearchFieldDesc {
    return {
        .id = {.value = "editor.scene.hierarchy.filter"},
        .rect = {.min = {.x = 20.0F, .y = 40.0F}, .max = {.x = 220.0F, .y = 62.0F}},
        .kind = duct::editor_widgets::SearchFieldKind::Hierarchy,
        .placeholder = "Filter scene...",
        .value = value,
        .font = duct::ui_theme::FontRole::Body,
        .scale = duct::test::MakeLayoutScale(),
    };
}

[[nodiscard]] auto DrawSearch(duct::dgui::Runtime& runtime, duct::tests::ui_draw::Context& fixture,
                              const duct::editor_widgets::SearchFieldDesc& desc)
    -> duct::Result<duct::editor_widgets::SearchFieldResult> {
    duct::dgui::test::ImGuiWindowScope window{"ordinary search", 320.0F, 180.0F};
    auto frameResult = duct::dgui::test::BeginFrame(runtime, fixture.ui);
    if (frameResult.IsErr()) {
        return duct::Result<duct::editor_widgets::SearchFieldResult>::Err(
            std::move(frameResult).TakeError());
    }
    auto frame = std::move(frameResult).Unwrap();
    auto canvasResult = duct::dgui::Canvas::Create(frame);
    if (canvasResult.IsErr()) {
        return duct::Result<duct::editor_widgets::SearchFieldResult>::Err(
            std::move(canvasResult).TakeError());
    }
    auto canvas = std::move(canvasResult).Unwrap();
    auto result = duct::editor_widgets::SearchField(frame.Context(), canvas, desc);
    auto ended = frame.End();
    if (result.IsErr()) {
        return result;
    }
    if (ended.IsErr()) {
        return duct::Result<duct::editor_widgets::SearchFieldResult>::Err(
            std::move(ended).TakeError());
    }
    return result;
}

} // namespace

TEST(DuctSearchField, RejectsInvalidStaticContractsBeforeDrawing) {
    duct::dgui::Canvas inactiveCanvas;
    const duct::dgui::Frame inactiveFrame;
    const auto& inactiveContext = inactiveFrame.Context();
    std::string value;

    auto missingId = MakeHierarchyDesc(&value);
    missingId.id = {};
    auto missingIdResult =
        duct::editor_widgets::SearchField(inactiveContext, inactiveCanvas, missingId);
    ASSERT_TRUE(missingIdResult.IsErr());
    EXPECT_EQ(missingIdResult.GetError().Code(), duct::ErrorCode::InvalidData);

    auto missingValue = MakeHierarchyDesc(nullptr);
    auto missingValueResult =
        duct::editor_widgets::SearchField(inactiveContext, inactiveCanvas, missingValue);
    ASSERT_TRUE(missingValueResult.IsErr());
    EXPECT_EQ(missingValueResult.GetError().Code(), duct::ErrorCode::InvalidData);

    auto missingPlaceholder = MakeHierarchyDesc(&value);
    missingPlaceholder.placeholder = {};
    auto missingPlaceholderResult =
        duct::editor_widgets::SearchField(inactiveContext, inactiveCanvas, missingPlaceholder);
    ASSERT_TRUE(missingPlaceholderResult.IsErr());
    EXPECT_EQ(missingPlaceholderResult.GetError().Code(), duct::ErrorCode::InvalidData);

    char buffer[8]{};
    auto managerWithoutBuffer = MakeHierarchyDesc(&value);
    managerWithoutBuffer.kind = duct::editor_widgets::SearchFieldKind::ProjectManager;
    auto managerWithoutBufferResult =
        duct::editor_widgets::SearchField(inactiveContext, inactiveCanvas, managerWithoutBuffer);
    ASSERT_TRUE(managerWithoutBufferResult.IsErr());
    EXPECT_EQ(managerWithoutBufferResult.GetError().Code(), duct::ErrorCode::InvalidData);

    auto manager = MakeHierarchyDesc(nullptr);
    manager.kind = duct::editor_widgets::SearchFieldKind::ProjectManager;
    manager.placeholder = "Search projects...";
    manager.buffer = buffer;
    manager.bufferSize = sizeof(buffer);
    manager.value = &value;
    auto mixedStorageResult =
        duct::editor_widgets::SearchField(inactiveContext, inactiveCanvas, manager);
    ASSERT_TRUE(mixedStorageResult.IsErr());
    EXPECT_EQ(mixedStorageResult.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(DuctSearchField, HierarchyKindDrawsWithoutOwningProductState) {
    duct::dgui::test::ImGuiContextGuard guard(320.0F, 180.0F);
    duct::tests::ui_draw::Context fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    duct::dgui::Runtime runtime;
    std::string value{"Cube"};
    auto result = DrawSearch(runtime, fixture, MakeHierarchyDesc(&value));
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_EQ(value, "Cube");
}

TEST(DuctSearchField, WorkTrayAndProjectManagerKindsDraw) {
    duct::dgui::test::ImGuiContextGuard guard(320.0F, 180.0F);
    duct::tests::ui_draw::Context fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    duct::dgui::Runtime runtime;
    std::string logs;
    const duct::editor_widgets::SearchFieldDesc tray{
        .id = {.value = "editor.output_log.search"},
        .rect = {.min = {.x = 20.0F, .y = 40.0F}, .max = {.x = 228.0F, .y = 64.0F}},
        .kind = duct::editor_widgets::SearchFieldKind::WorkTray,
        .placeholder = "Search logs...",
        .value = &logs,
        .font = duct::ui_theme::FontRole::Body,
        .scale = duct::test::MakeLayoutScale(),
    };
    auto trayResult = DrawSearch(runtime, fixture, tray);
    ASSERT_TRUE(trayResult.IsOk()) << trayResult.GetError().Message();

    char buffer[32]{};
    const duct::editor_widgets::SearchFieldDesc manager{
        .id = {.value = "pm.projects.search"},
        .rect = {.min = {.x = 20.0F, .y = 80.0F}, .max = {.x = 354.0F, .y = 112.0F}},
        .kind = duct::editor_widgets::SearchFieldKind::ProjectManager,
        .placeholder = "Search projects...",
        .buffer = buffer,
        .bufferSize = sizeof(buffer),
        .scale = duct::test::MakeLayoutScale(),
    };
    auto managerResult = DrawSearch(runtime, fixture, manager);
    ASSERT_TRUE(managerResult.IsOk()) << managerResult.GetError().Message();
}

TEST(DuctSearchField, ModalHeaderFocusOutlinesTheEntireField) {
    using namespace duct;
    dgui::test::ImGuiContextGuard guard(320, 180);
    tests::ui_draw::Context fixture;
    ASSERT_TRUE(fixture.Initialize().IsOk());
    dgui::Runtime runtime;
    std::string value = "speed";
    auto desc = MakeHierarchyDesc(&value);
    desc.kind = editor_widgets::SearchFieldKind::ModalHeader;
    desc.focus = true;
    ASSERT_TRUE(DrawSearch(runtime, fixture, desc).IsOk());
    // Native keyboard focus is assigned at the next NewFrame.
    auto focused = DrawSearch(runtime, fixture, desc);
    ASSERT_TRUE(focused.IsOk());
    ASSERT_TRUE(focused.Unwrap().input.focused);
    EXPECT_EQ(value, "speed");
    const auto accent = dgui::PackColor(
        fixture.theme.Current()->colors[static_cast<std::size_t>(ui_theme::ColorRole::Accent)]);
    const auto* window = ImGui::FindWindowByName("ordinary search");
    ASSERT_NE(window, nullptr);
    bool top = false, bottom = false;
    for (const auto& v : window->DrawList->VtxBuffer) {
        if ((v.col & 0x00ffffffU) != (accent & 0x00ffffffU) || (v.col >> 24) == 0)
            continue;
        top |= v.pos.y <= desc.rect.min.y + 2;
        bottom |= v.pos.y >= desc.rect.max.y - 2;
    }
    EXPECT_TRUE(top);
    EXPECT_TRUE(bottom);
}
