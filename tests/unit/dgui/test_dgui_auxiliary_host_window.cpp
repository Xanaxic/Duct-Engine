#include "tests/unit/dgui/dgui_test_frame.h"

#include "engine/ui/dgui/dgui_auxiliary_host_window.h"
#include "engine/ui/ui_runtime/generated/editor_icon_manifest.generated.h"
#include "engine/ui/ui_runtime/ui_icon_registry.h"
#include "engine/ui/ui_runtime/ui_texture_policy.h"
#include "engine/ui/ui_theme/ui_theme.h"

#include <gtest/gtest.h>

#include <imgui.h>
#include <imgui_internal.h>

#include <array>
#include <type_traits>

namespace {

class FontResolver final : public duct::ui_theme::IUiFontResolver {
  public:
    auto ResolveFont(const duct::ui_theme::UiFontSpec& spec)
        -> duct::Result<duct::ui_theme::UiFontBinding> override {
        return duct::Result<duct::ui_theme::UiFontBinding>::Ok({
            .handle = {.slot = 1, .generation = 1},
            .sizePx = spec.sizePx,
        });
    }
};

struct DrawFixture {
    duct::ui_theme::UiThemeRuntimeStore theme;
    duct::ui_runtime::UiIconRegistry icons;
    duct::ui_runtime::UiTexturePolicy texturePolicy;
    duct::ui_runtime::UiDrawContext draw{};

    DrawFixture() {
        FontResolver fonts;
        auto source = duct::ui_theme::MakeThemeSource(duct::ui_theme::UiThemeId::EditorGraphite);
        EXPECT_TRUE(source.IsOk()) << source.GetError().Message();
        auto tokens = duct::ui_theme::ResolveThemeTokens(source.Unwrap(), fonts, 1.0F, 1.0F);
        EXPECT_TRUE(tokens.IsOk()) << tokens.GetError().Message();
        EXPECT_TRUE(theme.Apply(tokens.Unwrap()).IsOk());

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
        EXPECT_TRUE(
            icons.ApplyAtlases(atlases, duct::ui_runtime::GeneratedEditorIconManifest()).IsOk());
        const duct::ui_runtime::UiTextureRoleAvailabilityDesc availability{
            .role = duct::ui_runtime::UiTextureRole::IconAtlas,
            .availableSlots = 1,
        };
        duct::ui_runtime::UiTexturePolicyDesc policy{};
        policy.availability = &availability;
        policy.availabilityCount = 1;
        EXPECT_TRUE(texturePolicy.Initialize(policy).IsOk());
        draw = {.theme = &theme, .icons = &icons, .texturePolicy = &texturePolicy};
    }
};

class DummyViewportBackendGuard {
  public:
    DummyViewportBackendGuard() {
        ImGuiIO& io = ImGui::GetIO();
        io.ConfigFlags |= ImGuiConfigFlags_ViewportsEnable;
        io.BackendFlags |=
            ImGuiBackendFlags_PlatformHasViewports | ImGuiBackendFlags_RendererHasViewports;

        ImGuiPlatformIO& platform = ImGui::GetPlatformIO();
        platform.Platform_CreateWindow = [](ImGuiViewport* viewport) {
            viewport->PlatformHandle = viewport;
        };
        platform.Platform_DestroyWindow = [](ImGuiViewport* viewport) {
            viewport->PlatformHandle = nullptr;
        };
        platform.Platform_GetWindowPos = [](ImGuiViewport* viewport) { return viewport->Pos; };
        platform.Platform_SetWindowPos = [](ImGuiViewport* viewport, ImVec2 position) {
            viewport->Pos = position;
        };
        platform.Platform_GetWindowSize = [](ImGuiViewport* viewport) { return viewport->Size; };
        platform.Platform_SetWindowSize = [](ImGuiViewport* viewport, ImVec2 size) {
            viewport->Size = size;
        };
        ImGuiPlatformMonitor monitor;
        monitor.MainPos = {0.0F, 0.0F};
        monitor.MainSize = {3840.0F, 2160.0F};
        monitor.WorkPos = {0.0F, 0.0F};
        monitor.WorkSize = {3840.0F, 2160.0F};
        monitor.DpiScale = 1.0F;
        platform.Monitors.push_back(monitor);
        ImGui::GetMainViewport()->PlatformHandle = ImGui::GetMainViewport();
    }

    ~DummyViewportBackendGuard() { ImGui::DestroyPlatformWindows(); }
};

static_assert(std::is_move_constructible_v<duct::dgui::DguiAuxiliaryHostWindowScope>);
static_assert(!std::is_copy_constructible_v<duct::dgui::DguiAuxiliaryHostWindowScope>);

TEST(DguiAuxiliaryHostWindow, ForcesASeparateDecorationFreePlatformViewport) {
    duct::dgui::test::ImGuiContextGuard guard(1280.0F, 720.0F);
    DummyViewportBackendGuard platformGuard;
    DrawFixture fixture;
    duct::dgui::DguiRuntime runtime;

    ImGui::NewFrame();
    auto frameResult = duct::dgui::test::BeginFrame(runtime, fixture.draw);
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();
    auto scopeResult = duct::dgui::DguiAuxiliaryHostWindowScope::Begin(
        frame.Context(), duct::dgui::DguiAuxiliaryHostWindowDesc{
                             .stableId = "duct.test.workspace-host",
                             .title = "Scene Workspace",
                             .initialPosition = {.x = 1320.0F, .y = 80.0F},
                             .initialSize = {.x = 640.0F, .y = 480.0F},
                             .chromeInset = 32.0F,
                             .taskbarMode = duct::dgui::DguiAuxiliaryHostTaskbarMode::Normal,
                         });

    ASSERT_TRUE(scopeResult.IsOk()) << scopeResult.GetError().Message();
    auto scope = std::move(scopeResult).Unwrap();
    const auto& result = scope.FrameResult();
    ASSERT_TRUE(result.platformViewport.IsValid());
    EXPECT_NE(result.platformViewport.Value(), ImGui::GetMainViewport()->ID);
    EXPECT_FALSE(result.platformWindowReady);
    EXPECT_FLOAT_EQ(result.chromeRect.Height(), 32.0F);
    EXPECT_FLOAT_EQ(result.contentRect.min.y, result.windowRect.min.y + 32.0F);
    ImGuiViewport* viewport = ImGui::GetWindowViewport();
    ASSERT_NE(viewport, nullptr);
    EXPECT_NE(viewport->Flags & ImGuiViewportFlags_NoAutoMerge, 0);
    EXPECT_NE(viewport->Flags & ImGuiViewportFlags_NoDecoration, 0);
    EXPECT_EQ(viewport->Flags & ImGuiViewportFlags_NoTaskBarIcon, 0);

    auto ended = scope.End();
    ASSERT_TRUE(ended.IsOk()) << ended.GetError().Message();
    EXPECT_TRUE(frame.End().IsOk());
    ImGui::Render();
}

TEST(DguiAuxiliaryHostWindow, ToolHostRequestsUtilityTaskbarPolicy) {
    duct::dgui::test::ImGuiContextGuard guard(1280.0F, 720.0F);
    DummyViewportBackendGuard platformGuard;
    DrawFixture fixture;
    duct::dgui::DguiRuntime runtime;

    ImGui::NewFrame();
    auto frameResult = duct::dgui::test::BeginFrame(runtime, fixture.draw);
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();
    auto scopeResult = duct::dgui::DguiAuxiliaryHostWindowScope::Begin(
        frame.Context(), duct::dgui::DguiAuxiliaryHostWindowDesc{
                             .stableId = "duct.test.tool-host",
                             .title = "Inspector",
                             .initialPosition = {.x = 1320.0F, .y = 80.0F},
                             .initialSize = {.x = 480.0F, .y = 600.0F},
                             .chromeInset = 32.0F,
                             .taskbarMode = duct::dgui::DguiAuxiliaryHostTaskbarMode::Utility,
                         });

    ASSERT_TRUE(scopeResult.IsOk()) << scopeResult.GetError().Message();
    auto scope = std::move(scopeResult).Unwrap();
    ImGuiViewport* viewport = ImGui::GetWindowViewport();
    ASSERT_NE(viewport, nullptr);
    EXPECT_NE(viewport->Flags & ImGuiViewportFlags_NoTaskBarIcon, 0);
    EXPECT_TRUE(scope.End().IsOk());
    EXPECT_TRUE(frame.End().IsOk());
    ImGui::Render();
}

TEST(DguiAuxiliaryHostWindow, RejectsInvalidGeometryBeforeOpeningNativeScope) {
    const auto result =
        duct::dgui::ValidateDguiAuxiliaryHostWindowDesc(duct::dgui::DguiAuxiliaryHostWindowDesc{
            .stableId = "duct.test.invalid",
            .title = "Invalid",
            .initialSize = {.x = 320.0F, .y = 200.0F},
            .chromeInset = 240.0F,
        });

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}

} // namespace
