#include "editor-app/app/product/editor_product_surface.h"
#include "editor-app/app/product/panes/editor_pane_context.h"
#include "editor-app/app/product/panes/editor_scene_pane_providers.h"
#include "editor-app/app/workspace/editor_pane_identity.h"
#include "editor-app/app/workspace/editor_pane_registry.h"
#include "editor-app/app/workspace/editor_workspace_kind.h"
#include "editor_formal_pane_registry_test_support.h"

#include "engine/core/error/error_code.h"

#include <gtest/gtest.h>

#include <array>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

namespace dgui = duct::dgui;
namespace ui_theme = duct::ui_theme;

using namespace duct::editor;
using duct::ErrorCode;
using duct::ErrorSubsystem;
using duct::Result;
using duct::editor::test_support::CreateFormalFrozenEditorPaneRegistry;
using duct::editor::test_support::SharedFormalFrozenEditorPaneRegistry;

class StubPaneProvider final : public IEditorPaneProvider {
  public:
    explicit StubPaneProvider(bool failAvailability = false, bool failDraw = false)
        : failAvailability_(failAvailability), failDraw_(failDraw) {}

    auto Availability(const EditorPaneAvailabilityContext&) const
        -> Result<EditorSurfaceAvailability> override {
        if (failAvailability_) {
            return Result<EditorSurfaceAvailability>::Err(
                ErrorCode::InvalidState, "stub availability failed", ErrorSubsystem::Editor);
        }
        return Result<EditorSurfaceAvailability>::Ok(
            {.state = EditorSurfaceAvailabilityState::Ready});
    }

    auto Draw(const EditorPaneDrawContext&) const -> Result<void> override {
        if (failDraw_) {
            return Result<void>::Err(ErrorCode::InvalidState, "stub draw failed",
                                     ErrorSubsystem::Editor);
        }
        return Result<void>::Ok();
    }

  private:
    bool failAvailability_ = false;
    bool failDraw_ = false;
};

auto ValidDescriptor(std::string_view key, EditorPaneCategory category, EditorDockRegion region,
                     dgui::DguiDockSemanticNodeId node, std::size_t tabIndex = 0)
    -> EditorPaneDescriptor {
    return {
        .stableKey = MakeEditorPaneStableKey(key),
        .title = "Pane",
        .icon = ui_theme::EditorIconRole::EditorPanel,
        .category = category,
        .multiplicity = EditorPaneMultiplicity::SinglePerWorkspace,
        .capabilities = {.canClose = true, .canTab = true, .canSplit = true, .canFloat = false},
        .sizeContract = {.ideal = 200.0F, .usableMinimum = 80.0F, .emergencyMinimum = 80.0F},
        .defaultPlacement = {.workspace = EditorWorkspaceKind::Scene,
                             .region = region,
                             .semanticNode = node,
                             .tabIndex = tabIndex},
        .returnAnchorPolicy = EditorPaneReturnAnchorPolicy::PreviousDockOrPreset,
        .ownsContentScrolling = true,
    };
}

auto MakeRegistration(std::string_view key, EditorPaneCategory category, EditorDockRegion region,
                      dgui::DguiDockSemanticNodeId node, std::size_t tabIndex = 0,
                      std::unique_ptr<IEditorPaneProvider> provider = nullptr)
    -> EditorPaneRegistration {
    if (provider == nullptr) {
        provider = std::make_unique<StubPaneProvider>();
    }
    return {.descriptor = ValidDescriptor(key, category, region, node, tabIndex),
            .provider = std::move(provider)};
}

TEST(EditorPaneRegistry, RejectsEmptyAndDuplicateKeys) {
    EditorPaneRegistry registry;
    auto empty = MakeRegistration("", EditorPaneCategory::Panel, EditorDockRegion::Panels,
                                  scene_preset_nodes::Hierarchy);
    empty.descriptor.stableKey = EditorPaneStableKey{};
    auto emptyResult = registry.RegisterPane(std::move(empty));
    ASSERT_TRUE(emptyResult.IsErr());
    EXPECT_EQ(emptyResult.GetError().Code(), ErrorCode::InvalidData);

    ASSERT_TRUE(
        registry
            .RegisterPane(MakeRegistration(kEditorHierarchyStableKey, EditorPaneCategory::Panel,
                                           EditorDockRegion::Panels, scene_preset_nodes::Hierarchy))
            .IsOk());
    auto duplicate = registry.RegisterPane(
        MakeRegistration(kEditorHierarchyStableKey, EditorPaneCategory::Panel,
                         EditorDockRegion::Panels, scene_preset_nodes::Hierarchy));
    ASSERT_TRUE(duplicate.IsErr());
    EXPECT_EQ(duplicate.GetError().Code(), ErrorCode::InvalidData);
}

TEST(EditorPaneRegistry, RejectsNullProviderAndReservedKeys) {
    EditorPaneRegistry registry;
    auto nullProvider = MakeRegistration(kEditorHierarchyStableKey, EditorPaneCategory::Panel,
                                         EditorDockRegion::Panels, scene_preset_nodes::Hierarchy);
    nullProvider.provider.reset();
    auto nullResult = registry.RegisterPane(std::move(nullProvider));
    ASSERT_TRUE(nullResult.IsErr());
    EXPECT_EQ(nullResult.GetError().Code(), ErrorCode::InvalidData);

    auto viewport = registry.RegisterPane(
        MakeRegistration(kEditorSceneViewportStableKey, EditorPaneCategory::Panel,
                         EditorDockRegion::Panels, scene_preset_nodes::Hierarchy));
    ASSERT_TRUE(viewport.IsErr());
    EXPECT_EQ(viewport.GetError().Code(), ErrorCode::InvalidData);

    auto toolStation = registry.RegisterPane(
        MakeRegistration(kEditorToolStationStableKey, EditorPaneCategory::Panel,
                         EditorDockRegion::Panels, scene_preset_nodes::Hierarchy));
    ASSERT_TRUE(toolStation.IsErr());
    EXPECT_EQ(toolStation.GetError().Code(), ErrorCode::InvalidData);
}

TEST(EditorPaneRegistry, RejectsIllegalDescriptorFields) {
    EditorPaneRegistry registry;
    auto illegalCategory =
        MakeRegistration("scene.hierarchy", EditorPaneCategory::Panel, EditorDockRegion::Panels,
                         scene_preset_nodes::Hierarchy);
    illegalCategory.descriptor.category = static_cast<EditorPaneCategory>(9);
    EXPECT_TRUE(registry.RegisterPane(std::move(illegalCategory)).IsErr());

    auto floating = MakeRegistration("scene.inspector", EditorPaneCategory::Panel,
                                     EditorDockRegion::Panels, scene_preset_nodes::Inspector);
    floating.descriptor.capabilities.canFloat = true;
    EXPECT_TRUE(registry.RegisterPane(std::move(floating)).IsErr());

    auto invertedSize =
        MakeRegistration("scene.console", EditorPaneCategory::Utility, EditorDockRegion::Utilities,
                         scene_preset_nodes::Utilities);
    invertedSize.descriptor.sizeContract = {
        .ideal = 10.0F, .usableMinimum = 80.0F, .emergencyMinimum = 120.0F};
    EXPECT_TRUE(registry.RegisterPane(std::move(invertedSize)).IsErr());

    auto documentsDefault =
        MakeRegistration("scene.asset_browser", EditorPaneCategory::Utility,
                         EditorDockRegion::Utilities, scene_preset_nodes::Utilities);
    documentsDefault.descriptor.defaultPlacement.region = EditorDockRegion::Documents;
    EXPECT_TRUE(registry.RegisterPane(std::move(documentsDefault)).IsErr());
}

TEST(EditorPaneRegistry, FreezeIsOnceAndThenImmutable) {
    EditorPaneRegistry registry;
    ASSERT_TRUE(
        registry
            .RegisterPane(MakeRegistration(kEditorHierarchyStableKey, EditorPaneCategory::Panel,
                                           EditorDockRegion::Panels, scene_preset_nodes::Hierarchy))
            .IsOk());
    auto frozen = registry.Freeze();
    ASSERT_TRUE(frozen.IsOk()) << frozen.GetError().Message();
    auto again = registry.Freeze();
    ASSERT_TRUE(again.IsErr());
    EXPECT_EQ(again.GetError().Code(), ErrorCode::InvalidState);
    auto after = registry.RegisterPane(
        MakeRegistration(kEditorInspectorStableKey, EditorPaneCategory::Panel,
                         EditorDockRegion::Panels, scene_preset_nodes::Inspector));
    ASSERT_TRUE(after.IsErr());
    EXPECT_EQ(after.GetError().Code(), ErrorCode::InvalidState);
}

TEST(EditorPaneRegistry, LookupAndIterationAreDeterministicAcrossRegistrationOrder) {
    auto freeze = [](std::array<std::string_view, 2> order) {
        EditorPaneRegistry registry;
        for (const auto key : order) {
            const bool hierarchy = key == kEditorHierarchyStableKey;
            EXPECT_TRUE(
                registry
                    .RegisterPane(MakeRegistration(
                        key, EditorPaneCategory::Panel, EditorDockRegion::Panels,
                        hierarchy ? scene_preset_nodes::Hierarchy : scene_preset_nodes::Inspector))
                    .IsOk());
        }
        return registry.Freeze();
    };
    auto first = freeze({kEditorInspectorStableKey, kEditorHierarchyStableKey});
    auto second = freeze({kEditorHierarchyStableKey, kEditorInspectorStableKey});
    ASSERT_TRUE(first.IsOk() && second.IsOk());
    const auto& left = first.Unwrap();
    const auto& right = second.Unwrap();
    ASSERT_EQ(left.Size(), 2U);
    ASSERT_EQ(right.Size(), 2U);
    EXPECT_EQ(left.Entries()[0].descriptor.stableKey.View(), kEditorHierarchyStableKey);
    EXPECT_EQ(right.Entries()[0].descriptor.stableKey.View(), kEditorHierarchyStableKey);
    EXPECT_EQ(left.Entries()[0].typeId, right.Entries()[0].typeId);
    auto unknown = left.Resolve(MakeEditorPaneStableKey("materials.graph"));
    ASSERT_TRUE(unknown.IsErr());
    EXPECT_EQ(unknown.GetError().Code(), ErrorCode::InvalidData);
}

TEST(EditorPaneRegistry, FormalSnapshotContainsExactlyFiveOrdinaryPanes) {
    const auto& registry = SharedFormalFrozenEditorPaneRegistry();
    ASSERT_EQ(registry.Size(), 5U);
    for (const auto key :
         {kEditorAssetBrowserStableKey, kEditorConsoleStableKey, kEditorOutputLogStableKey,
          kEditorHierarchyStableKey, kEditorInspectorStableKey}) {
        auto resolved = registry.Resolve(MakeEditorPaneStableKey(key));
        ASSERT_TRUE(resolved.IsOk()) << resolved.GetError().Message();
        ASSERT_NE(resolved.Unwrap().provider, nullptr);
    }
    EXPECT_TRUE(registry.Resolve(MakeEditorPaneStableKey(kEditorSceneViewportStableKey)).IsErr());
    EXPECT_TRUE(registry.Resolve(MakeEditorPaneStableKey("materials.graph")).IsErr());
    EXPECT_TRUE(registry.Resolve(MakeEditorPaneStableKey("animation.timeline")).IsErr());
    EXPECT_TRUE(registry.Resolve(MakeEditorPaneStableKey("profiler.frame_graph")).IsErr());
}

TEST(EditorPaneRegistry, ProviderAvailabilityAndDrawCanReturnTypedErr) {
    EditorPaneRegistry registry;
    ASSERT_TRUE(
        registry
            .RegisterPane(MakeRegistration(kEditorHierarchyStableKey, EditorPaneCategory::Panel,
                                           EditorDockRegion::Panels, scene_preset_nodes::Hierarchy,
                                           0, std::make_unique<StubPaneProvider>(true, false)))
            .IsOk());
    auto frozen = registry.Freeze();
    ASSERT_TRUE(frozen.IsOk());
    auto resolved = frozen.Unwrap().Resolve(MakeEditorPaneStableKey(kEditorHierarchyStableKey));
    ASSERT_TRUE(resolved.IsOk());
    auto availability = resolved.Unwrap().provider->Availability({});
    ASSERT_TRUE(availability.IsErr());
    EXPECT_EQ(availability.GetError().Code(), ErrorCode::InvalidState);

    EditorPaneRegistry drawRegistry;
    ASSERT_TRUE(
        drawRegistry
            .RegisterPane(MakeRegistration(kEditorInspectorStableKey, EditorPaneCategory::Panel,
                                           EditorDockRegion::Panels, scene_preset_nodes::Inspector,
                                           0, std::make_unique<StubPaneProvider>(false, true)))
            .IsOk());
    auto drawFrozen = drawRegistry.Freeze();
    ASSERT_TRUE(drawFrozen.IsOk());
    auto drawResolved =
        drawFrozen.Unwrap().Resolve(MakeEditorPaneStableKey(kEditorInspectorStableKey));
    ASSERT_TRUE(drawResolved.IsOk());
    auto draw = drawResolved.Unwrap().provider->Draw({});
    ASSERT_TRUE(draw.IsErr());
    EXPECT_EQ(draw.GetError().Code(), ErrorCode::InvalidState);
}

TEST(EditorPaneRegistry, ProductSurfaceOwnsTheFormalFrozenRegistry) {
    auto created = CreateFormalFrozenEditorPaneRegistry();
    ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
    auto surface = EditorProductSurface::Create({.paneRegistry = std::move(created).Unwrap()});
    ASSERT_TRUE(surface.IsOk()) << surface.GetError().Message();
    auto product = std::move(surface).Unwrap();
    EXPECT_EQ(product.PaneRegistry().Size(), 5U);
    EXPECT_TRUE(
        product.PaneRegistry().Resolve(MakeEditorPaneStableKey(kEditorHierarchyStableKey)).IsOk());
}

TEST(EditorPaneRegistry, ProductSurfaceAcceptsAdditionalRegisteredPanes) {
    EditorPaneRegistry registry;
    ASSERT_TRUE(RegisterFormalScenePanes(registry).IsOk());
    ASSERT_TRUE(
        registry
            .RegisterPane(MakeRegistration("plugin.example.panel", EditorPaneCategory::Panel,
                                           EditorDockRegion::Panels, scene_preset_nodes::Inspector))
            .IsOk());
    auto frozen = registry.Freeze();
    ASSERT_TRUE(frozen.IsOk()) << frozen.GetError().Message();

    auto surface = EditorProductSurface::Create({.paneRegistry = std::move(frozen).Unwrap()});

    ASSERT_TRUE(surface.IsOk()) << surface.GetError().Message();
    EXPECT_EQ(surface.Unwrap().PaneRegistry().Size(), 6U);
}

} // namespace
