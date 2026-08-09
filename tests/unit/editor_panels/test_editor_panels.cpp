#include "tests/unit/dgui/dgui_test_frame.h"

#include "engine/camera/camera_component.h"
#include "engine/ecs/world.h"
#include "engine/scene/components/transform.h"
#include "engine/scene/scene_world.h"
#include "engine/ui/editor_framework/edit_context.h"
#include "engine/ui/editor_framework/editor_reflection_context.h"
#include "engine/ui/editor_framework/editor_services.h"
#include "engine/ui/editor_framework/viewport_panel.h"
#include "engine/ui/editor_panels/hierarchy_panel.h"
#include "engine/ui/editor_panels/inspector_panel.h"
#include "engine/ui/ui_runtime/generated/editor_icon_manifest.generated.h"
#include "engine/ui/ui_runtime/ui_icon_registry.h"
#include "engine/ui/ui_runtime/ui_texture_policy.h"
#include "engine/ui/ui_theme/ui_theme.h"

#include <array>
#include <gtest/gtest.h>
#include <string_view>
#include <utility>

namespace {

class TestFontResolver final : public duct::ui_theme::IUiFontResolver {
  public:
    auto ResolveFont(const duct::ui_theme::UiFontSpec& spec)
        -> duct::Result<duct::ui_theme::UiFontBinding> override {
        if (spec.family.empty() || spec.style.empty() || spec.sizePx <= 0.0F) {
            return duct::Result<duct::ui_theme::UiFontBinding>::Err(
                duct::ErrorCode::InvalidData, "TestFontResolver: invalid font specification",
                duct::ErrorSubsystem::Editor);
        }
        return duct::Result<duct::ui_theme::UiFontBinding>::Ok(duct::ui_theme::UiFontBinding{
            .handle = duct::ui_theme::UiFontHandle{.slot = 1, .generation = 1},
            .sizePx = spec.sizePx,
        });
    }
};

constexpr auto MakeTestAtlases() {
    std::array<duct::ui_runtime::UiIconAtlasDesc,
               duct::ui_runtime::kGeneratedEditorIconAtlasLayouts.size()>
        atlases{};
    for (std::size_t index = 0; index < atlases.size(); ++index) {
        const auto& layout = duct::ui_runtime::kGeneratedEditorIconAtlasLayouts[index];
        atlases[index] = duct::ui_runtime::UiIconAtlasDesc{
            .texture = duct::ui_runtime::UiTextureHandle::Unpack(0x200000001ULL + index),
            .width = layout.width,
            .height = layout.height,
        };
    }
    return atlases;
}

class PanelUiFixture final {
  public:
    PanelUiFixture() {
        TestFontResolver fonts;
        auto source = duct::ui_theme::MakeThemeSource(duct::ui_theme::UiThemeId::EditorGraphite);
        EXPECT_TRUE(source.IsOk()) << source.GetError().Message();
        auto tokens = duct::ui_theme::ResolveThemeTokens(source.Unwrap(), fonts, 1.0F, 1.0F);
        EXPECT_TRUE(tokens.IsOk()) << tokens.GetError().Message();
        auto appliedTheme = theme.Apply(tokens.Unwrap());
        EXPECT_TRUE(appliedTheme.IsOk()) << appliedTheme.GetError().Message();

        auto appliedIcons =
            icons.ApplyAtlases(MakeTestAtlases(), duct::ui_runtime::GeneratedEditorIconManifest());
        EXPECT_TRUE(appliedIcons.IsOk()) << appliedIcons.GetError().Message();

        const duct::ui_runtime::UiTextureRoleAvailabilityDesc availability{
            .role = duct::ui_runtime::UiTextureRole::IconAtlas,
            .availableSlots = 1,
        };
        duct::ui_runtime::UiTexturePolicyDesc policyDesc{};
        policyDesc.availability = &availability;
        policyDesc.availabilityCount = 1;
        auto initialized = texturePolicy.Initialize(policyDesc);
        EXPECT_TRUE(initialized.IsOk()) << initialized.GetError().Message();

        draw = duct::ui_runtime::UiDrawContext{
            .theme = &theme,
            .icons = &icons,
            .texturePolicy = &texturePolicy,
        };
    }

    duct::ui_theme::UiThemeRuntimeStore theme{};
    duct::ui_runtime::UiIconRegistry icons{};
    duct::ui_runtime::UiTexturePolicy texturePolicy{};
    duct::ui_runtime::UiDrawContext draw{};
};

class PanelFrameRunner final {
  public:
    explicit PanelFrameRunner(PanelUiFixture& fixture) : fixture_(fixture) {}

    template <typename DrawFn> auto Draw(DrawFn&& draw) -> duct::Result<void> {
        duct::dgui::test::BeginNativeFrame();
        auto frameResult = duct::dgui::test::BeginFrame(runtime_, fixture_.draw);
        if (frameResult.IsErr()) {
            duct::dgui::test::EndNativeFrame();
            return duct::Result<void>::Err(std::move(frameResult).TakeError());
        }
        auto frame = std::move(frameResult).Unwrap();
        auto result = draw(frame);
        if (result.IsErr()) {
            auto aborted = frame.Abort();
            duct::dgui::test::EndNativeFrame();
            if (aborted.IsErr()) {
                return aborted;
            }
            return result;
        }
        auto ended = frame.End();
        duct::dgui::test::EndNativeFrame();
        if (ended.IsErr()) {
            return duct::Result<void>::Err(std::move(ended).TakeError());
        }
        return duct::Result<void>::Ok();
    }

  private:
    PanelUiFixture& fixture_;
    duct::dgui::DguiRuntime runtime_{};
};

auto MakeServices(duct::dgui::DguiFrame& frame, PanelUiFixture& fixture,
                  duct::editor_framework::EditContext* editContext,
                  duct::editor_framework::EditorReflectionContext* reflection)
    -> duct::editor_framework::EditorServices {
    return duct::editor_framework::EditorServices{
        .dguiFrame = &frame,
        .theme = &fixture.theme,
        .reflection = reflection,
        .editContext = editContext,
    };
}

} // namespace

TEST(EditorPanels, InspectorDrawsNoComponentsStateThroughARealDguiFrame) {
    duct::dgui::test::ImGuiContextGuard guard;
    PanelUiFixture fixture;
    PanelFrameRunner frames{fixture};
    duct::ecs::World world;
    duct::scene::SceneWorld sceneWorld{world};
    const auto entity = sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(world.RemoveComponent<duct::scene::Transform>(entity).IsOk());
    auto reflection = duct::editor_framework::EditorReflectionContext::Create().Unwrap();
    duct::editor_framework::EditContext edit{.sceneWorld = &sceneWorld};
    edit.selection.SelectSingle(entity);
    duct::editor::InspectorPanel panel;
    bool open = true;

    auto drawn = frames.Draw([&](duct::dgui::DguiFrame& frame) {
        auto services = MakeServices(frame, fixture, &edit, &reflection);
        duct::editor_framework::EditorPanelContext context{
            .services = &services,
            .panelOpen = &open,
        };
        return panel.Draw(context);
    });

    EXPECT_TRUE(drawn.IsOk()) << drawn.GetError().Message();
    EXPECT_TRUE(open);
}

TEST(EditorPanels, HierarchySelectionUsesTheRealDguiTreeNodePath) {
    duct::dgui::test::ImGuiContextGuard guard;
    PanelUiFixture fixture;
    PanelFrameRunner frames{fixture};
    duct::ecs::World world;
    duct::scene::SceneWorld sceneWorld{world};
    const auto entity = sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(sceneWorld.SetName(entity, "Selected by hierarchy").IsOk());
    duct::editor_framework::EditContext edit{.sceneWorld = &sceneWorld};
    duct::editor::HierarchyPanel panel;
    bool open = true;
    duct::dgui::DguiRect treeNodeRect{};
    bool hasTreeNodeRect = false;

    auto drawPanel = [&](duct::dgui::DguiFrame& frame) -> duct::Result<void> {
        auto services = MakeServices(frame, fixture, &edit, nullptr);
        duct::editor_framework::EditorPanelContext context{
            .services = &services,
            .panelOpen = &open,
        };
        auto drawn = panel.Draw(context);
        if (drawn.IsOk()) {
            const auto rect =
                duct::dgui::test::FirstContentLineRect("Scene Hierarchy###duct.hierarchy");
            if (rect.has_value()) {
                treeNodeRect = rect.value();
                hasTreeNodeRect = true;
            }
        }
        return drawn;
    };

    ASSERT_TRUE(frames.Draw(drawPanel).IsOk());
    ASSERT_TRUE(hasTreeNodeRect);
    ASSERT_GT(treeNodeRect.Width(), 0.0F);
    ASSERT_GT(treeNodeRect.Height(), 0.0F);

    const float x = (treeNodeRect.min.x + treeNodeRect.max.x) * 0.5F;
    const float y = (treeNodeRect.min.y + treeNodeRect.max.y) * 0.5F;
    // ImGui resolves the hovered window from prior-frame geometry before processing a click.
    duct::dgui::test::QueueMousePosition(x, y);
    duct::dgui::test::QueuePrimaryMouseButton(false);
    ASSERT_TRUE(frames.Draw(drawPanel).IsOk());
    duct::dgui::test::QueueMousePosition(x, y);
    duct::dgui::test::QueuePrimaryMouseButton(true);
    ASSERT_TRUE(frames.Draw(drawPanel).IsOk());
    duct::dgui::test::QueueMousePosition(x, y);
    duct::dgui::test::QueuePrimaryMouseButton(false);
    ASSERT_TRUE(frames.Draw(drawPanel).IsOk());

    ASSERT_TRUE(edit.selection.primary.has_value());
    EXPECT_EQ(*edit.selection.primary, entity);
}

TEST(EditorPanels, ViewportUsesOneImageRectAndShowsUnavailableOutputExplicitly) {
    duct::dgui::test::ImGuiContextGuard guard;
    PanelUiFixture fixture;
    PanelFrameRunner frames{fixture};
    duct::editor_framework::ViewportPanel panel;
    bool open = true;

    auto unavailable = frames.Draw([&](duct::dgui::DguiFrame& frame) {
        auto services = MakeServices(frame, fixture, nullptr, nullptr);
        duct::editor_framework::EditorPanelContext context{
            .services = &services,
            .viewportTextureAvailable = false,
            .panelOpen = &open,
        };
        return panel.Draw(context);
    });
    EXPECT_TRUE(unavailable.IsOk()) << unavailable.GetError().Message();
    EXPECT_EQ(panel.ContentWidth(), 0U);
    EXPECT_EQ(panel.ContentHeight(), 0U);

    auto available = frames.Draw([&](duct::dgui::DguiFrame& frame) {
        auto services = MakeServices(frame, fixture, nullptr, nullptr);
        duct::editor_framework::EditorPanelContext context{
            .services = &services,
            .viewportTexture = duct::ui_runtime::UiTextureHandle{.index = 1, .generation = 1},
            .viewportTextureAvailable = true,
            .panelOpen = &open,
        };
        return panel.Draw(context);
    });
    ASSERT_TRUE(available.IsOk()) << available.GetError().Message();
    const auto rect = panel.ViewportRect();
    const auto& image = panel.ViewportImageInteraction();
    EXPECT_FLOAT_EQ(image.rect.min.x, rect.x);
    EXPECT_FLOAT_EQ(image.rect.min.y, rect.y);
    EXPECT_FLOAT_EQ(image.rect.max.x, rect.x + rect.width);
    EXPECT_FLOAT_EQ(image.rect.max.y, rect.y + rect.height);
}

TEST(EditorPanels, ViewportRejectsAnInvalidAvailableTextureHandle) {
    duct::dgui::test::ImGuiContextGuard guard;
    PanelUiFixture fixture;
    PanelFrameRunner frames{fixture};
    duct::editor_framework::ViewportPanel panel;
    bool open = true;

    auto result = frames.Draw([&](duct::dgui::DguiFrame& frame) {
        auto services = MakeServices(frame, fixture, nullptr, nullptr);
        duct::editor_framework::EditorPanelContext context{
            .services = &services,
            .viewportTextureAvailable = true,
            .panelOpen = &open,
        };
        return panel.Draw(context);
    });

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}
