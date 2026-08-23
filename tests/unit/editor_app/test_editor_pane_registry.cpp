#include "editor-app/app/workspace/editor_pane_registry.h"

#include "engine/core/error/error_code.h"

#include <gtest/gtest.h>

#include <array>
#include <limits>
#include <memory>
#include <string>
#include <string_view>
#include <utility>

namespace {

using duct::ErrorCode;
using duct::Result;
using duct::editor::EditorPaneAvailabilityContext;
using duct::editor::EditorPaneCapabilities;
using duct::editor::EditorPaneCategory;
using duct::editor::EditorPaneDescriptor;
using duct::editor::EditorPaneDrawContext;
using duct::editor::EditorPaneRegistry;
using duct::editor::EditorPaneStableKey;
using duct::editor::EditorSurfaceAvailability;
using duct::editor::EditorSurfaceAvailabilityState;
using duct::editor::EditorWorkspaceLogicalExtent;
using duct::editor::EditorWorkspaceSizeContract;
using duct::editor::IEditorPaneProvider;

class StubPaneProvider final : public IEditorPaneProvider {
  public:
    [[nodiscard]] auto EvaluateAvailability(const EditorPaneAvailabilityContext&) const
        -> Result<EditorSurfaceAvailability> override {
        return Result<EditorSurfaceAvailability>::Ok(
            {.state = EditorSurfaceAvailabilityState::Ready});
    }

    [[nodiscard]] auto Draw(const EditorPaneDrawContext&) const -> Result<void> override {
        return Result<void>::Ok();
    }
};

[[nodiscard]] auto MakeDescriptor(std::string_view stableKey) -> EditorPaneDescriptor {
    return {
        .stableKey = EditorPaneStableKey{.value = std::string(stableKey)},
        .title = "Pane",
        .icon = duct::ui_theme::EditorIconRole::EditorPanel,
        .category = EditorPaneCategory::Panel,
        .capabilities = EditorPaneCapabilities::Close | EditorPaneCapabilities::Tab |
                        EditorPaneCapabilities::Split,
        .sizeContract =
            EditorWorkspaceSizeContract{
                .ideal = EditorWorkspaceLogicalExtent{.width = 320.0F, .height = 320.0F},
                .usableMinimum = EditorWorkspaceLogicalExtent{.width = 240.0F, .height = 180.0F},
                .emergencyMinimum = EditorWorkspaceLogicalExtent{.width = 180.0F, .height = 100.0F},
            },
        .provider = std::make_unique<StubPaneProvider>(),
    };
}

TEST(EditorPaneRegistry, RejectsEmptyStableKey) {
    EditorPaneRegistry registry;

    auto registered = registry.RegisterPane(MakeDescriptor(""));

    ASSERT_TRUE(registered.IsErr());
    EXPECT_EQ(registered.GetError().Code(), ErrorCode::InvalidData);
}

TEST(EditorPaneRegistry, RejectsEmptyTitle) {
    EditorPaneRegistry registry;
    auto descriptor = MakeDescriptor("scene.hierarchy");
    descriptor.title.clear();

    auto registered = registry.RegisterPane(std::move(descriptor));

    ASSERT_TRUE(registered.IsErr());
    EXPECT_EQ(registered.GetError().Code(), ErrorCode::InvalidData);
}

TEST(EditorPaneRegistry, RejectsUnknownCategory) {
    EditorPaneRegistry registry;
    auto descriptor = MakeDescriptor("scene.hierarchy");
    descriptor.category = static_cast<EditorPaneCategory>(9);

    auto registered = registry.RegisterPane(std::move(descriptor));

    ASSERT_TRUE(registered.IsErr());
    EXPECT_EQ(registered.GetError().Code(), ErrorCode::InvalidData);
}

TEST(EditorPaneRegistry, RejectsUnknownIconRole) {
    EditorPaneRegistry registry;
    auto descriptor = MakeDescriptor("scene.hierarchy");
    descriptor.icon =
        static_cast<duct::ui_theme::EditorIconRole>(duct::ui_theme::kEditorIconRoleCount);

    auto registered = registry.RegisterPane(std::move(descriptor));

    ASSERT_TRUE(registered.IsErr());
    EXPECT_EQ(registered.GetError().Code(), ErrorCode::InvalidData);
}

TEST(EditorPaneRegistry, RejectsDuplicateStableKey) {
    EditorPaneRegistry registry;
    ASSERT_TRUE(registry.RegisterPane(MakeDescriptor("scene.hierarchy")).IsOk());

    auto duplicate = registry.RegisterPane(MakeDescriptor("scene.hierarchy"));

    ASSERT_TRUE(duplicate.IsErr());
    EXPECT_EQ(duplicate.GetError().Code(), ErrorCode::AlreadyExists);
}

TEST(EditorPaneRegistry, RejectsMissingProvider) {
    EditorPaneRegistry registry;
    auto descriptor = MakeDescriptor("scene.hierarchy");
    descriptor.provider.reset();

    auto registered = registry.RegisterPane(std::move(descriptor));

    ASSERT_TRUE(registered.IsErr());
    EXPECT_EQ(registered.GetError().Code(), ErrorCode::InvalidData);
}

TEST(EditorPaneRegistry, RejectsUnknownCapabilityBits) {
    EditorPaneRegistry registry;
    auto descriptor = MakeDescriptor("scene.hierarchy");
    descriptor.capabilities = static_cast<EditorPaneCapabilities>(1U << 7U);

    auto registered = registry.RegisterPane(std::move(descriptor));

    ASSERT_TRUE(registered.IsErr());
    EXPECT_EQ(registered.GetError().Code(), ErrorCode::InvalidData);
}

TEST(EditorPaneRegistry, RejectsInvalidSizeContract) {
    const float infinity = (std::numeric_limits<float>::infinity)();
    const std::array<EditorWorkspaceSizeContract, 4> invalidContracts{{
        {.ideal = {.width = infinity, .height = 320.0F},
         .usableMinimum = {.width = 240.0F, .height = 180.0F},
         .emergencyMinimum = {.width = 180.0F, .height = 100.0F}},
        {.ideal = {.width = 320.0F, .height = 320.0F},
         .usableMinimum = {.width = 240.0F, .height = 180.0F},
         .emergencyMinimum = {.width = 0.0F, .height = 100.0F}},
        {.ideal = {.width = 200.0F, .height = 320.0F},
         .usableMinimum = {.width = 240.0F, .height = 180.0F},
         .emergencyMinimum = {.width = 180.0F, .height = 100.0F}},
        {.ideal = {.width = 320.0F, .height = 320.0F},
         .usableMinimum = {.width = 240.0F, .height = 80.0F},
         .emergencyMinimum = {.width = 180.0F, .height = 100.0F}},
    }};

    for (std::size_t index = 0; index < invalidContracts.size(); ++index) {
        EditorPaneRegistry registry;
        auto descriptor = MakeDescriptor("scene.hierarchy");
        descriptor.sizeContract = invalidContracts[index];

        auto registered = registry.RegisterPane(std::move(descriptor));

        ASSERT_TRUE(registered.IsErr()) << "invalid contract index " << index;
        EXPECT_EQ(registered.GetError().Code(), ErrorCode::InvalidData)
            << "invalid contract index " << index;
    }
}

TEST(EditorPaneRegistry, FreezeRejectsFurtherRegistration) {
    EditorPaneRegistry registry;
    ASSERT_TRUE(registry.RegisterPane(MakeDescriptor("scene.hierarchy")).IsOk());
    auto frozen = registry.Freeze();
    ASSERT_TRUE(frozen.IsOk()) << frozen.GetError().Message();

    auto registered = registry.RegisterPane(MakeDescriptor("scene.inspector"));

    ASSERT_TRUE(registered.IsErr());
    EXPECT_EQ(registered.GetError().Code(), ErrorCode::InvalidState);
}

TEST(EditorPaneRegistry, FreezeCanRunOnce) {
    EditorPaneRegistry registry;
    ASSERT_TRUE(registry.Freeze().IsOk());

    auto frozen = registry.Freeze();

    ASSERT_TRUE(frozen.IsErr());
    EXPECT_EQ(frozen.GetError().Code(), ErrorCode::InvalidState);
}

TEST(FrozenEditorPaneRegistry, FindsRegisteredPane) {
    EditorPaneRegistry registry;
    ASSERT_TRUE(registry.RegisterPane(MakeDescriptor("scene.hierarchy")).IsOk());
    auto frozenResult = registry.Freeze();
    ASSERT_TRUE(frozenResult.IsOk()) << frozenResult.GetError().Message();
    auto frozen = std::move(frozenResult).Unwrap();

    auto found = frozen.Find(EditorPaneStableKey{.value = "scene.hierarchy"});

    ASSERT_TRUE(found.IsOk()) << found.GetError().Message();
    EXPECT_EQ(found.Unwrap().get().stableKey.value, "scene.hierarchy");
    EXPECT_NE(found.Unwrap().get().provider, nullptr);
}

TEST(FrozenEditorPaneRegistry, PreservesRegistrationOrder) {
    EditorPaneRegistry registry;
    ASSERT_TRUE(registry.RegisterPane(MakeDescriptor("scene.inspector")).IsOk());
    ASSERT_TRUE(registry.RegisterPane(MakeDescriptor("scene.hierarchy")).IsOk());
    auto frozenResult = registry.Freeze();
    ASSERT_TRUE(frozenResult.IsOk()) << frozenResult.GetError().Message();
    auto frozen = std::move(frozenResult).Unwrap();

    ASSERT_EQ(frozen.Descriptors().size(), 2U);
    EXPECT_EQ(frozen.Descriptors()[0].stableKey.value, "scene.inspector");
    EXPECT_EQ(frozen.Descriptors()[1].stableKey.value, "scene.hierarchy");
}

} // namespace
