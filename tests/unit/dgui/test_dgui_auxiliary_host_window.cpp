#include "tests/unit/dgui/dgui_test_frame.h"

#include "engine/ui/dgui/dgui_auxiliary_host_window.h"
#include "engine/ui/dgui/dgui_canvas.h"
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

class FontResolver final : public duct::ui_theme::IFontResolver {
  public:
    auto ResolveFont(const duct::ui_theme::FontSpec& spec)
        -> duct::Result<duct::ui_theme::FontBinding> override {
        return duct::Result<duct::ui_theme::FontBinding>::Ok({
            .handle = {.slot = 1, .generation = 1},
            .sizePx = spec.sizePx,
        });
    }
};

struct DrawFixture {
    duct::ui_theme::RuntimeStore theme;
    duct::ui_runtime::IconRegistry icons;
    duct::ui_runtime::TexturePolicy texturePolicy;
    duct::ui_runtime::UiDrawContext draw{};

    DrawFixture() {
        FontResolver fonts;
        auto source = duct::ui_theme::MakeThemeSource(duct::ui_theme::ThemeId::EditorGraphite);
        EXPECT_TRUE(source.IsOk()) << source.GetError().Message();
        auto tokens = duct::ui_theme::ResolveThemeTokens(source.Unwrap(), fonts, 1.0F, 1.0F);
        EXPECT_TRUE(tokens.IsOk()) << tokens.GetError().Message();
        EXPECT_TRUE(theme.Apply(tokens.Unwrap()).IsOk());

        std::array<duct::ui_runtime::IconAtlasDesc,
                   duct::ui_runtime::kGeneratedEditorIconAtlasLayouts.size()>
            atlases{};
        for (std::size_t index = 0; index < atlases.size(); ++index) {
            const auto& layout = duct::ui_runtime::kGeneratedEditorIconAtlasLayouts[index];
            atlases[index] = duct::ui_runtime::IconAtlasDesc{
                .texture = duct::ui_runtime::UiTextureHandle::Unpack(0x0000000200000001ULL + index),
                .width = layout.width,
                .height = layout.height,
            };
        }
        EXPECT_TRUE(
            icons.ApplyAtlases(atlases, duct::ui_runtime::GeneratedEditorIconManifest()).IsOk());
        const duct::ui_runtime::TextureRoleAvailabilityDesc availability{
            .role = duct::ui_runtime::TextureRole::IconAtlas,
            .availableSlots = 1,
        };
        duct::ui_runtime::TexturePolicyDesc policy{};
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
        platform.Platform_ShowWindow = [](ImGuiViewport*) {};
        platform.Platform_SetWindowTitle = [](ImGuiViewport*, const char*) {};
        platform.Platform_SetWindowFocus = [](ImGuiViewport*) {};
        platform.Platform_GetWindowFocus = [](ImGuiViewport*) { return false; };
        platform.Platform_GetWindowMinimized = [](ImGuiViewport*) { return false; };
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

static_assert(std::is_move_constructible_v<duct::dgui::AuxiliaryHostWindowScope>);
static_assert(!std::is_copy_constructible_v<duct::dgui::AuxiliaryHostWindowScope>);

TEST(DguiPointerPreview, KeepsItsViewportAndDrawDataAcrossSourceHosts) {
    duct::dgui::test::ImGuiContextGuard guard(1280.0F, 720.0F);
    DummyViewportBackendGuard platformGuard;
    DrawFixture fixture;
    duct::dgui::Runtime runtime;
    ImGuiID previewViewportId = 0;
    const std::array pointerPositions{100.0F, 1300.0F, 200.0F};

    for (const bool floatingSource : {false, true}) {
        for (const float pointerX : pointerPositions) {
            SCOPED_TRACE(::testing::Message()
                         << "floatingSource=" << floatingSource << " pointerX=" << pointerX);
            ImGui::NewFrame();
            ImGuiWindowClass sourceClass{};
            sourceClass.ViewportFlagsOverrideSet =
                floatingSource ? ImGuiViewportFlags_NoAutoMerge : ImGuiViewportFlags_None;
            ImGui::SetNextWindowClass(&sourceClass);
            ImGui::SetNextWindowPos({floatingSource ? 1500.0F : 0.0F, 0.0F});
            ImGui::SetNextWindowSize({400.0F, 240.0F});
            ImGui::Begin(floatingSource ? "floating source" : "primary source");
            const auto* source = ImGui::GetCurrentWindow();
            const auto* focusedWindow = GImGui->NavWindow;
            const ImGuiID activeId = GImGui->ActiveId;
            auto frameResult = duct::dgui::test::BeginFrame(runtime, fixture.draw);
            ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
            auto frame = std::move(frameResult).Unwrap();
            const duct::dgui::Rect rect{{pointerX, 80.0F}, {pointerX + 60.0F, 100.0F}};
            auto previewResult =
                duct::dgui::WindowScope::BeginPointerPreview(frame, "test.pointer-preview", rect);
            ASSERT_TRUE(previewResult.IsOk()) << previewResult.GetError().Message();
            auto preview = std::move(previewResult).Unwrap();
            ASSERT_TRUE(preview.IsVisible());
            ImGuiViewport* viewport = ImGui::GetWindowViewport();
            ASSERT_NE(viewport, nullptr);
            EXPECT_NE(viewport->ID, source->ViewportId);
            if (previewViewportId != 0) {
                EXPECT_EQ(viewport->ID, previewViewportId);
            }
            previewViewportId = viewport->ID;
            EXPECT_NE(viewport->Flags & ImGuiViewportFlags_NoInputs, 0);
            EXPECT_NE(viewport->Flags & ImGuiViewportFlags_TopMost, 0);
            EXPECT_NE(viewport->Flags & ImGuiViewportFlags_NoFocusOnAppearing, 0);
            EXPECT_FLOAT_EQ(viewport->Pos.x, pointerX);
            EXPECT_FLOAT_EQ(viewport->Size.y, rect.Height());
            EXPECT_EQ(GImGui->NavWindow, focusedWindow);
            EXPECT_EQ(GImGui->ActiveId, activeId);
            auto canvasResult = duct::dgui::Canvas::Create(frame);
            ASSERT_TRUE(canvasResult.IsOk()) << canvasResult.GetError().Message();
            auto canvas = std::move(canvasResult).Unwrap();
            ASSERT_TRUE(canvas.AddRectFilled(rect.min, rect.max, 0xFFFFFFFFU).IsOk());
            ASSERT_TRUE(preview.End().IsOk());
            EXPECT_EQ(ImGui::GetCurrentWindow(), source);
            ASSERT_TRUE(frame.End().IsOk());
            ImGui::End();
            ImGui::Render();
            ASSERT_NE(viewport->DrawData, nullptr);
            EXPECT_GT(viewport->DrawData->TotalVtxCount, 0);
            ImGui::UpdatePlatformWindows();
        }
    }
}

TEST(DguiPointerPreview, RejectsInvalidBoundsBeforeOpeningWindow) {
    duct::dgui::test::ImGuiContextGuard guard;
    DrawFixture fixture;
    duct::dgui::Runtime runtime;
    ImGui::NewFrame();
    auto frameResult = duct::dgui::test::BeginFrame(runtime, fixture.draw);
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();
    const auto* source = ImGui::GetCurrentWindow();
    auto preview = duct::dgui::WindowScope::BeginPointerPreview(frame, "test.pointer-preview",
                                                                {{10.0F, 20.0F}, {10.0F, 40.0F}});
    ASSERT_TRUE(preview.IsErr());
    EXPECT_EQ(preview.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_EQ(ImGui::GetCurrentWindow(), source);
    EXPECT_TRUE(frame.End().IsOk());
    ImGui::Render();
}

TEST(DguiAuxiliaryHostWindow, ToolHostOwnsASeparateViewportAndEnforcesMinimumSize) {
    duct::dgui::test::ImGuiContextGuard guard(1280.0F, 720.0F);
    DummyViewportBackendGuard platformGuard;
    DrawFixture fixture;
    duct::dgui::Runtime runtime;

    ImGui::NewFrame();
    auto frameResult = duct::dgui::test::BeginFrame(runtime, fixture.draw);
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();
    auto scopeResult = duct::dgui::AuxiliaryHostWindowScope::Begin(
        frame.Context(), duct::dgui::AuxiliaryHostWindowDesc{
                             .stableId = "duct.test.tool-host",
                             .title = "Inspector",
                             .initialPosition = {.x = 1320.0F, .y = 80.0F},
                             .initialSize = {.x = 120.0F, .y = 80.0F},
                             .minimumSize = {.x = 220.0F, .y = 172.0F},
                             .chromeInset = 32.0F,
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
    EXPECT_NE(viewport->Flags & ImGuiViewportFlags_NoTaskBarIcon, 0);
    EXPECT_EQ(viewport->Flags & ImGuiViewportFlags_TopMost, 0);
    EXPECT_EQ(viewport->ParentViewportId, ImGui::GetMainViewport()->ID);
    const ImGuiWindow* window = ImGui::GetCurrentWindow();
    ASSERT_NE(window, nullptr);
    EXPECT_GE(window->Size.x, 220.0F);
    EXPECT_GE(window->Size.y, 172.0F);
    EXPECT_TRUE(scope.End().IsOk());
    EXPECT_TRUE(frame.End().IsOk());
    ImGui::Render();
}

TEST(DguiAuxiliaryHostWindow, ExplicitPlacementIsAppliedOnceAndAcknowledgedByThePlatform) {
    duct::dgui::test::ImGuiContextGuard guard(1280, 720);
    DummyViewportBackendGuard platformGuard;
    DrawFixture fixture;
    duct::dgui::Runtime runtime;
    const duct::dgui::Rect requested{{1500, 100}, {1904, 574}};
    for (int frameIndex = 0; frameIndex < 4; ++frameIndex) {
        ImGui::NewFrame();
        auto begun = duct::dgui::test::BeginFrame(runtime, fixture.draw);
        ASSERT_TRUE(begun.IsOk()) << begun.GetError().Message();
        auto frame = std::move(begun).Unwrap();
        auto host = duct::dgui::AuxiliaryHostWindowScope::Begin(
            frame.Context(),
            {.stableId = "duct.test.placement",
             .title = "Inspector",
             .initialPosition = {1500, 100},
             .initialSize = {340, 474},
             .minimumSize = {220, 168},
             .chromeInset = 28,
             .requestedPlacement = frameIndex == 2 ? std::optional{requested} : std::nullopt});
        ASSERT_TRUE(host.IsOk()) << host.GetError().Message();
        const auto& result = host.Unwrap().FrameResult();
        ASSERT_TRUE(result.monitorWorkArea.has_value());
        EXPECT_FLOAT_EQ(result.monitorWorkArea->Width(), 3840);
        if (frameIndex >= 2) {
            EXPECT_FLOAT_EQ(result.windowRect.Width(), 404);
            EXPECT_FLOAT_EQ(result.contentRect.Height(), 446);
            EXPECT_EQ(result.platformPlacementSynchronized, frameIndex == 3);
        }
        ASSERT_TRUE(host.Unwrap().End().IsOk());
        ASSERT_TRUE(frame.End().IsOk());
        ImGui::Render();
        ImGui::UpdatePlatformWindows();
    }
}

TEST(DguiAuxiliaryHostWindow, RejectsInvalidGeometryBeforeOpeningNativeScope) {
    const auto result =
        duct::dgui::ValidateAuxiliaryHostWindowDesc(duct::dgui::AuxiliaryHostWindowDesc{
            .stableId = "duct.test.invalid",
            .title = "Invalid",
            .initialSize = {.x = 320.0F, .y = 200.0F},
            .minimumSize = {.x = 320.0F, .y = 200.0F},
            .chromeInset = 240.0F,
        });

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}

} // namespace
