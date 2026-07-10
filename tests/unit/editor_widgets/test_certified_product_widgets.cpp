#include "engine/ui/editor_widgets/duct_feedback.h"
#include "engine/ui/editor_widgets/duct_panel_shell.h"
#include "engine/ui/editor_widgets/duct_project_widgets.h"
#include "engine/ui/editor_widgets/duct_shell_chrome.h"
#include "engine/ui/editor_widgets/duct_viewport_chrome.h"
#include "engine/ui/editor_widgets/editor_widgets.h"

#include "engine/ui/imgui_theme/imgui_theme.h"
#include "engine/ui/ui_runtime/generated/editor_icon_manifest.generated.h"
#include "engine/ui/ui_runtime/ui_icon_registry.h"
#include "engine/ui/ui_runtime/ui_texture_policy.h"

#include <gtest/gtest.h>
#include <imgui.h>

#include <array>
#include <string>
#include <string_view>

namespace {

class StubFontResolver final : public duct::imgui_theme::IEditorFontResolver {
  public:
    auto ResolveFont(const duct::imgui_theme::EditorFontSpec& spec)
        -> duct::Result<duct::imgui_theme::EditorFontBinding> override {
        if (spec.family.empty() || spec.style.empty() || spec.sizePx <= 0.0F) {
            return duct::Result<duct::imgui_theme::EditorFontBinding>::Err(
                duct::ErrorCode::InvalidData, "StubFontResolver: invalid font spec");
        }
        if (ImGui::GetCurrentContext() != nullptr && ImGui::GetIO().Fonts != nullptr &&
            !ImGui::GetIO().Fonts->Fonts.empty() && ImGui::GetIO().Fonts->Fonts[0] != nullptr) {
            return duct::Result<duct::imgui_theme::EditorFontBinding>::Ok(
                duct::imgui_theme::EditorFontBinding{
                    .font = ImGui::GetIO().Fonts->Fonts[0],
                    .sizePx = spec.sizePx,
                });
        }
        return duct::Result<duct::imgui_theme::EditorFontBinding>::Ok(
            duct::imgui_theme::EditorFontBinding{
                .font = static_cast<ImFont*>(static_cast<void*>(&sentinel_)),
                .sizePx = spec.sizePx,
            });
    }

  private:
    int sentinel_ = 0;
};

class ImGuiContextGuard {
  public:
    ImGuiContextGuard() {
        IMGUI_CHECKVERSION();
        context_ = ImGui::CreateContext();
        ImGui::SetCurrentContext(context_);
        ImGui::GetIO().Fonts->AddFontDefault();
        unsigned char* pixels = nullptr;
        int width = 0;
        int height = 0;
        ImGui::GetIO().Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);
        ImGui::GetIO().Fonts->SetTexID(static_cast<ImTextureID>(1));
        ImGui::GetIO().DisplaySize = ImVec2{480.0F, 320.0F};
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

[[nodiscard]] auto ApplyThemeStore(duct::imgui_theme::EditorThemeRuntimeStore& store)
    -> duct::Result<void> {
    StubFontResolver fonts;
    auto source = duct::imgui_theme::MakeThemeSource(
        duct::imgui_theme::EditorThemeId::DuctIndustrialGraphite);
    if (source.IsErr()) {
        return duct::Result<void>::Err(source.GetError(), "ApplyThemeStore: source failed");
    }
    auto tokens = duct::imgui_theme::ResolveThemeTokens(source.Unwrap(), fonts, 1.0F);
    if (tokens.IsErr()) {
        return duct::Result<void>::Err(tokens.GetError(), "ApplyThemeStore: token resolve failed");
    }
    return store.Apply(tokens.Unwrap());
}

[[nodiscard]] auto MakeIconRegistry() -> duct::ui_runtime::UiIconRegistry {
    duct::ui_runtime::UiIconRegistry icons;
    std::array<duct::ui_runtime::UiIconAtlasDesc,
               duct::ui_runtime::kGeneratedEditorIconAtlasLayouts.size()>
        atlases{};
    for (std::size_t i = 0; i < atlases.size(); ++i) {
        const auto& layout = duct::ui_runtime::kGeneratedEditorIconAtlasLayouts[i];
        atlases[i] = duct::ui_runtime::UiIconAtlasDesc{
            .textureId = 0x0000000200000001ULL + i,
            .width = layout.width,
            .height = layout.height,
        };
    }
    auto applied = icons.ApplyAtlases(atlases, duct::ui_runtime::GeneratedEditorIconManifest());
    EXPECT_TRUE(applied.IsOk()) << applied.GetMessage();
    return icons;
}

[[nodiscard]] auto MakeTexturePolicy() -> duct::ui_runtime::UiTexturePolicy {
    duct::ui_runtime::UiTexturePolicy policy;
    const duct::ui_runtime::UiTextureRoleAvailabilityDesc availability[]{
        duct::ui_runtime::UiTextureRoleAvailabilityDesc{
            .role = duct::ui_runtime::UiTextureRole::IconAtlas,
            .availableSlots = static_cast<std::uint32_t>(
                duct::ui_runtime::kGeneratedEditorIconAtlasLayouts.size()),
        },
    };
    duct::ui_runtime::UiTexturePolicyDesc desc{};
    desc.availability = availability;
    desc.availabilityCount = 1;
    auto initialized = policy.Initialize(desc);
    EXPECT_TRUE(initialized.IsOk()) << initialized.GetMessage();
    return policy;
}

struct WidgetFixture {
    duct::imgui_theme::EditorThemeRuntimeStore theme{};
    duct::ui_runtime::UiIconRegistry icons{};
    duct::ui_runtime::UiTexturePolicy texturePolicy{};
    duct::ui_runtime::UiDrawContext ui{};

    WidgetFixture() : icons(MakeIconRegistry()), texturePolicy(MakeTexturePolicy()) {
        auto applied = ApplyThemeStore(theme);
        EXPECT_TRUE(applied.IsOk()) << applied.GetMessage();
        ui = duct::ui_runtime::UiDrawContext{
            .theme = &theme,
            .icons = &icons,
            .texturePolicy = &texturePolicy,
        };
    }
};

void BeginWindow() {
    ImGui::NewFrame();
    ImGui::SetNextWindowPos(ImVec2{0.0F, 0.0F});
    ImGui::SetNextWindowSize(ImVec2{420.0F, 260.0F});
    ImGui::Begin("Certified product widgets");
}

void EndWindow() {
    ImGui::End();
    ImGui::Render();
}

constexpr duct::editor_widgets::DuctWidgetActionDesc kPrimaryAction{
    .actionId = duct::editor_widgets::DuctWidgetActionId{.value = 1U},
    .label = "Open",
    .variant = duct::editor_widgets::DuctButtonVariant::Primary,
};

constexpr duct::editor_widgets::DuctWidgetActionDesc kDisabledAction{
    .actionId = duct::editor_widgets::DuctWidgetActionId{.value = 2U},
    .label = "Disabled",
    .disabled = true,
};

constexpr duct::editor_widgets::DuctWidgetActionDesc kSecondaryAction{
    .actionId = duct::editor_widgets::DuctWidgetActionId{.value = 3U},
    .label = "Discard",
    .variant = duct::editor_widgets::DuctButtonVariant::Danger,
};

constexpr duct::editor_widgets::DuctWidgetActionDesc kTertiaryAction{
    .actionId = duct::editor_widgets::DuctWidgetActionId{.value = 4U},
    .label = "Cancel",
    .variant = duct::editor_widgets::DuctButtonVariant::Secondary,
};

} // namespace

TEST(CertifiedProductWidgets, DescValidationRunsBeforeRuntimeValidation) {
    duct::ui_runtime::UiDrawContext ui{};

    auto result = duct::editor_widgets::DuctPanelHeader(
        ui, duct::editor_widgets::DuctPanelHeaderDesc{.title = nullptr});

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::InvalidData);
    EXPECT_NE(result.GetMessage().find("stable label"), std::string_view::npos);
}

TEST(CertifiedProductWidgets, MissingThemeReturnsErrForValidDesc) {
    duct::ui_runtime::UiDrawContext ui{};

    auto result = duct::editor_widgets::DuctFeedbackBanner(
        ui, duct::editor_widgets::DuctFeedbackBannerDesc{.message = "Project index failed"});

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::InvalidData);
    EXPECT_NE(result.GetMessage().find("theme"), std::string_view::npos);
}

TEST(CertifiedProductWidgets, MissingIconRegistryReturnsErrBeforeLiveContext) {
    duct::imgui_theme::EditorThemeRuntimeStore store;
    ASSERT_TRUE(ApplyThemeStore(store).IsOk());
    duct::ui_runtime::UiDrawContext ui{.theme = &store};

    auto result = duct::editor_widgets::DuctEmptyState(
        ui, duct::editor_widgets::DuctEmptyStateDesc{
                .iconRole = duct::imgui_theme::EditorIconRole::DuctLogo,
                .hasIcon = true,
                .title = "No recent projects",
            });

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::InvalidData);
    EXPECT_NE(result.GetMessage().find("icon registry"), std::string_view::npos);
    EXPECT_EQ(result.GetMessage().find("live ImGui context"), std::string::npos);
}

TEST(CertifiedProductWidgets, EmptyStateWithoutIconDoesNotRequireIconRegistryBeforeLiveContext) {
    duct::imgui_theme::EditorThemeRuntimeStore store;
    ASSERT_TRUE(ApplyThemeStore(store).IsOk());
    duct::ui_runtime::UiDrawContext ui{.theme = &store};

    auto result = duct::editor_widgets::DuctEmptyState(
        ui, duct::editor_widgets::DuctEmptyStateDesc{.title = "No selection"});

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::InvalidData);
    EXPECT_EQ(result.GetMessage().find("icon registry"), std::string::npos);
    EXPECT_NE(result.GetMessage().find("live ImGui context"), std::string_view::npos);
}

TEST(CertifiedProductWidgets, DisabledActionsDoNotReportClicks) {
    ImGuiContextGuard guard;
    WidgetFixture fixture;
    BeginWindow();

    auto result = duct::editor_widgets::DuctModalSurface(
        fixture.ui, duct::editor_widgets::DuctModalSurfaceDesc{
                        .title = "Delete project?",
                        .message = "This only draws the shell; product owns execution.",
                        .primaryAction = &kDisabledAction,
                    });

    EndWindow();
    ASSERT_TRUE(result.IsOk()) << result.GetMessage();
    EXPECT_FALSE(duct::editor_widgets::IsValid(result.Unwrap().clickedActionId));
}

TEST(CertifiedProductWidgets, ModalSurfaceAcceptsThreeActions) {
    ImGuiContextGuard guard;
    WidgetFixture fixture;
    BeginWindow();

    auto result = duct::editor_widgets::DuctModalSurface(
        fixture.ui, duct::editor_widgets::DuctModalSurfaceDesc{
                        .title = "Unsaved Changes",
                        .message = "Save changes before continuing?",
                        .primaryAction = &kPrimaryAction,
                        .secondaryAction = &kSecondaryAction,
                        .tertiaryAction = &kTertiaryAction,
                    });

    EndWindow();
    ASSERT_TRUE(result.IsOk()) << result.GetMessage();
}

TEST(CertifiedProductWidgets, ModalSurfaceReportsKeyboardActionContract) {
    ImGuiContextGuard guard;
    WidgetFixture fixture;
    BeginWindow();

    auto result = duct::editor_widgets::DuctModalSurface(
        fixture.ui,
        duct::editor_widgets::DuctModalSurfaceDesc{
            .title = "Unsaved Changes",
            .message = "Save changes before continuing?",
            .primaryAction = &kPrimaryAction,
            .secondaryAction = &kSecondaryAction,
            .tertiaryAction = &kTertiaryAction,
            .defaultFocusedAction = duct::editor_widgets::DuctModalSurfaceActionSlot::Tertiary,
            .confirmAction = duct::editor_widgets::DuctModalSurfaceActionSlot::Primary,
            .cancelAction = duct::editor_widgets::DuctModalSurfaceActionSlot::Tertiary,
        });

    EndWindow();
    ASSERT_TRUE(result.IsOk()) << result.GetMessage();
    EXPECT_EQ(result.Unwrap().defaultFocusedActionId.value, kTertiaryAction.actionId.value);
    EXPECT_EQ(result.Unwrap().confirmActionId.value, kPrimaryAction.actionId.value);
    EXPECT_EQ(result.Unwrap().cancelActionId.value, kTertiaryAction.actionId.value);
}

TEST(CertifiedProductWidgets, ModalSurfaceRejectsStackingWithoutPolicy) {
    ImGuiContextGuard guard;
    WidgetFixture fixture;
    BeginWindow();

    auto result = duct::editor_widgets::DuctModalSurface(
        fixture.ui, duct::editor_widgets::DuctModalSurfaceDesc{
                        .title = "Unsaved Changes",
                        .message = "Save changes before continuing?",
                        .primaryAction = &kPrimaryAction,
                        .activeModalDepth = 2,
                    });

    EndWindow();
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::InvalidData);
    EXPECT_NE(result.GetMessage().find("stacking"), std::string_view::npos);
}

TEST(CertifiedProductWidgets, EmptyStateDrawsIconAndActionsInLiveContext) {
    ImGuiContextGuard guard;
    WidgetFixture fixture;
    BeginWindow();

    auto result = duct::editor_widgets::DuctEmptyState(
        fixture.ui, duct::editor_widgets::DuctEmptyStateDesc{
                        .iconRole = duct::imgui_theme::EditorIconRole::DuctLogo,
                        .hasIcon = true,
                        .title = "No recent projects",
                        .detail = "Create or open a project to continue.",
                        .primaryAction = &kPrimaryAction,
                        .width = 240.0F,
                    });

    EndWindow();
    ASSERT_TRUE(result.IsOk()) << result.GetMessage();
    EXPECT_FALSE(duct::editor_widgets::IsValid(result.Unwrap().clickedActionId));
}

TEST(CertifiedProductWidgets, FeedbackBannerAndToastStackDrawInLiveContext) {
    ImGuiContextGuard guard;
    WidgetFixture fixture;
    BeginWindow();

    auto banner = duct::editor_widgets::DuctFeedbackBanner(
        fixture.ui, duct::editor_widgets::DuctFeedbackBannerDesc{
                        .kind = duct::editor_widgets::DuctFeedbackKind::Warning,
                        .message = "Project index is missing recent entries",
                        .action = &kPrimaryAction,
                        .width = 260.0F,
                    });
    const duct::editor_widgets::DuctToastDesc toasts[]{
        duct::editor_widgets::DuctToastDesc{
            .kind = duct::editor_widgets::DuctFeedbackKind::Success,
            .message = "Project saved",
        },
        duct::editor_widgets::DuctToastDesc{
            .kind = duct::editor_widgets::DuctFeedbackKind::Error,
            .message = "Asset import failed",
        },
    };
    auto toastStack =
        duct::editor_widgets::DuctToastStack(fixture.ui, duct::editor_widgets::DuctToastStackDesc{
                                                             .toasts = toasts,
                                                             .width = 240.0F,
                                                         });

    EndWindow();
    ASSERT_TRUE(banner.IsOk()) << banner.GetMessage();
    EXPECT_FALSE(duct::editor_widgets::IsValid(banner.Unwrap().clickedActionId));
    EXPECT_TRUE(toastStack.IsOk()) << toastStack.GetMessage();
}

TEST(CertifiedProductWidgets, FeedbackBannerAcceptsSeparateSeverityLabel) {
    ImGuiContextGuard guard;
    WidgetFixture fixture;
    BeginWindow();

    auto banner = duct::editor_widgets::DuctFeedbackBanner(
        fixture.ui, duct::editor_widgets::DuctFeedbackBannerDesc{
                        .kind = duct::editor_widgets::DuctFeedbackKind::Error,
                        .message = "Recent projects index could not be saved",
                        .severityLabel = "Index",
                        .width = 260.0F,
                    });

    EndWindow();
    ASSERT_TRUE(banner.IsOk()) << banner.GetMessage();
}

TEST(CertifiedProductWidgets, LongLabelsDrawWithoutProductLocalTruncation) {
    ImGuiContextGuard guard;
    WidgetFixture fixture;
    BeginWindow();

    constexpr const char* kLongName =
        "A very long project display name that must be clipped by the certified widget surface";
    auto project = duct::editor_widgets::DuctProjectRow(
        fixture.ui,
        duct::editor_widgets::DuctProjectRowDesc{
            .displayName = kLongName,
            .path = "D:/Projects/Duct Engine/Samples/VeryLongProjectName/Project.ductproj",
            .state = duct::editor_widgets::DuctProjectRowState::Valid,
            .lastOpenedText = "Opened Friday",
            .selected = true,
            .favoriteActionId = duct::editor_widgets::DuctWidgetActionId{.value = 3U},
            .width = 180.0F,
        });
    auto header = duct::editor_widgets::DuctPanelHeader(
        fixture.ui,
        duct::editor_widgets::DuctPanelHeaderDesc{
            .title = "Viewport With A Very Long Runtime Diagnostics Title",
            .subtitle = "Scene camera active",
            .state = duct::editor_widgets::DuctPanelHeaderState::Dirty,
            .actions =
                std::span<const duct::editor_widgets::DuctWidgetActionDesc>{&kPrimaryAction, 1U},
            .width = 180.0F,
        });

    EndWindow();
    EXPECT_TRUE(project.IsOk()) << project.GetMessage();
    EXPECT_TRUE(header.IsOk()) << header.GetMessage();
}

TEST(CertifiedProductWidgets, PanelHeaderReservesRailAndDoesNotLeakSameLine) {
    ImGuiContextGuard guard;
    WidgetFixture fixture;
    BeginWindow();

    const duct::editor_widgets::DuctWidgetActionDesc actions[]{kPrimaryAction};
    constexpr float kHeaderWidth = 220.0F;
    const ImVec2 headerStart = ImGui::GetCursorScreenPos();
    auto header = duct::editor_widgets::DuctPanelHeader(
        fixture.ui, duct::editor_widgets::DuctPanelHeaderDesc{
                        .title = "Viewport With Diagnostics",
                        .subtitle = "Scene camera active",
                        .state = duct::editor_widgets::DuctPanelHeaderState::Dirty,
                        .actions = actions,
                        .width = kHeaderWidth,
                    });
    const float headerWidth = ImGui::GetItemRectMax().x - headerStart.x;

    ImGui::Button("Sentinel", ImVec2{60.0F, 20.0F});
    const float sentinelLocalX = ImGui::GetItemRectMin().x - ImGui::GetWindowPos().x;

    EndWindow();
    ASSERT_TRUE(header.IsOk()) << header.GetMessage();
    EXPECT_LE(headerWidth, kHeaderWidth + 1.0F);
    EXPECT_LT(sentinelLocalX, 24.0F);
}

TEST(CertifiedProductWidgets, FeedbackBannerWidthIncludesSeverityAndActionRail) {
    ImGuiContextGuard guard;
    WidgetFixture fixture;
    BeginWindow();

    constexpr float kBannerWidth = 260.0F;
    const ImVec2 bannerStart = ImGui::GetCursorScreenPos();
    auto banner = duct::editor_widgets::DuctFeedbackBanner(
        fixture.ui, duct::editor_widgets::DuctFeedbackBannerDesc{
                        .kind = duct::editor_widgets::DuctFeedbackKind::Warning,
                        .message = "Recent project index write failed after launch",
                        .action = &kPrimaryAction,
                        .width = kBannerWidth,
                    });
    const float bannerWidth = ImGui::GetItemRectMax().x - bannerStart.x;

    ImGui::Button("Sentinel", ImVec2{60.0F, 20.0F});
    const float sentinelLocalX = ImGui::GetItemRectMin().x - ImGui::GetWindowPos().x;

    EndWindow();
    ASSERT_TRUE(banner.IsOk()) << banner.GetMessage();
    EXPECT_LE(bannerWidth, kBannerWidth + 1.0F);
    EXPECT_LT(sentinelLocalX, 24.0F);
}

TEST(CertifiedProductWidgets, ViewportOverlayValidatesStatsAndActions) {
    ImGuiContextGuard guard;
    WidgetFixture fixture;
    BeginWindow();

    const duct::editor_widgets::DuctViewportOverlayBadgeDesc badges[]{{.label = "Perspective"}};
    const duct::editor_widgets::DuctViewportOverlayStatDesc stats[]{{
        .label = "FPS",
        .value = "60",
    }};
    const duct::editor_widgets::DuctWidgetActionDesc actions[]{kDisabledAction};

    auto result = duct::editor_widgets::DuctViewportOverlay(
        fixture.ui, duct::editor_widgets::DuctViewportOverlayDesc{
                        .badges = badges,
                        .stats = stats,
                        .actions = actions,
                        .width = 120.0F,
                    });

    EndWindow();
    ASSERT_TRUE(result.IsOk()) << result.GetMessage();
    EXPECT_FALSE(duct::editor_widgets::IsValid(result.Unwrap().clickedActionId));
}

TEST(CertifiedProductWidgets, ViewportOverlayDoesNotLeakTrailingSameLine) {
    ImGuiContextGuard guard;
    WidgetFixture fixture;
    BeginWindow();

    const duct::editor_widgets::DuctViewportOverlayBadgeDesc badges[]{{.label = "Perspective"}};
    const duct::editor_widgets::DuctWidgetActionDesc actions[]{kDisabledAction};

    auto result = duct::editor_widgets::DuctViewportOverlay(
        fixture.ui, duct::editor_widgets::DuctViewportOverlayDesc{
                        .badges = badges,
                        .actions = actions,
                        .width = 120.0F,
                    });
    ImGui::Button("Sentinel", ImVec2{60.0F, 20.0F});
    const float sentinelLocalX = ImGui::GetItemRectMin().x - ImGui::GetWindowPos().x;

    EndWindow();
    ASSERT_TRUE(result.IsOk()) << result.GetMessage();
    EXPECT_LT(sentinelLocalX, 24.0F);
}

TEST(CertifiedProductWidgets, ShellBarDrawsCertifiedContainerAndReturnsContentRect) {
    ImGuiContextGuard guard;
    WidgetFixture fixture;
    BeginWindow();

    auto result = duct::editor_widgets::DuctShellBar(
        fixture.ui, duct::editor_widgets::DuctShellBarDesc{
                        .stableLabel = "duct.test.shell.toolbar",
                        .kind = duct::editor_widgets::DuctShellBarKind::Toolbar,
                        .width = 240.0F,
                    });

    EndWindow();
    ASSERT_TRUE(result.IsOk()) << result.GetMessage();
    EXPECT_GT(result.Unwrap().height, 0.0F);
    EXPECT_GT(result.Unwrap().contentWidth, 0.0F);
    EXPECT_GT(result.Unwrap().contentHeight, 0.0F);
    EXPECT_GT(result.Unwrap().contentPadding, 0.0F);
}

TEST(CertifiedProductWidgets, ShellBarMetricsUseCertifiedThemeWithoutLiveContext) {
    WidgetFixture fixture;

    auto result = duct::editor_widgets::DuctShellBarMetricsFor(
        fixture.ui, duct::editor_widgets::DuctShellBarMetricsDesc{
                        .kind = duct::editor_widgets::DuctShellBarKind::Status,
                    });

    ASSERT_TRUE(result.IsOk()) << result.GetMessage();
    EXPECT_GT(result.Unwrap().height, 0.0F);
    EXPECT_GT(result.Unwrap().contentPadding, 0.0F);
}

TEST(CertifiedProductWidgets, ShellBarRejectsMissingThemeBeforeLiveContext) {
    duct::ui_runtime::UiDrawContext ui{};

    auto result = duct::editor_widgets::DuctShellBar(
        ui, duct::editor_widgets::DuctShellBarDesc{
                .stableLabel = "duct.test.shell.status",
                .kind = duct::editor_widgets::DuctShellBarKind::Status,
            });

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::InvalidData);
    EXPECT_NE(result.GetMessage().find("theme"), std::string_view::npos);
}

TEST(CertifiedProductWidgets, BadgeRejectsMissingLabelBeforeThemeCheck) {
    duct::ui_runtime::UiDrawContext ui{};

    auto result =
        duct::editor_widgets::DuctBadge(ui, duct::editor_widgets::DuctBadgeDesc{
                                                .label = nullptr,
                                                .kind = duct::editor_widgets::DuctBadgeKind::Tech,
                                            });

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::InvalidData);
    EXPECT_NE(result.GetMessage().find("stable label"), std::string_view::npos);
}

TEST(CertifiedProductWidgets, BadgeRejectsMissingThemeForValidDesc) {
    duct::ui_runtime::UiDrawContext ui{};

    auto result =
        duct::editor_widgets::DuctBadge(ui, duct::editor_widgets::DuctBadgeDesc{
                                                .label = "C++",
                                                .kind = duct::editor_widgets::DuctBadgeKind::Tech,
                                            });

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::InvalidData);
    EXPECT_NE(result.GetMessage().find("theme"), std::string_view::npos);
}

TEST(CertifiedProductWidgets, BadgeDrawsEveryKindInLiveContext) {
    ImGuiContextGuard guard;
    WidgetFixture fixture;
    BeginWindow();

    const duct::editor_widgets::DuctBadgeKind kinds[]{
        duct::editor_widgets::DuctBadgeKind::Tech,    duct::editor_widgets::DuctBadgeKind::Info,
        duct::editor_widgets::DuctBadgeKind::Warning, duct::editor_widgets::DuctBadgeKind::Error,
        duct::editor_widgets::DuctBadgeKind::Neutral,
    };
    for (const auto kind : kinds) {
        auto result = duct::editor_widgets::DuctBadge(
            fixture.ui, duct::editor_widgets::DuctBadgeDesc{.label = "Vulkan", .kind = kind});
        EXPECT_TRUE(result.IsOk()) << result.GetMessage();
    }

    EndWindow();
}

TEST(CertifiedProductWidgets, BadgeDoesNotLeakTrailingSameLine) {
    ImGuiContextGuard guard;
    WidgetFixture fixture;
    BeginWindow();

    auto result = duct::editor_widgets::DuctBadge(
        fixture.ui, duct::editor_widgets::DuctBadgeDesc{
                        .label = "WPF",
                        .kind = duct::editor_widgets::DuctBadgeKind::Tech,
                    });
    ImGui::Button("Sentinel", ImVec2{60.0F, 20.0F});
    const float sentinelLocalX = ImGui::GetItemRectMin().x - ImGui::GetWindowPos().x;

    EndWindow();
    ASSERT_TRUE(result.IsOk()) << result.GetMessage();
    EXPECT_LT(sentinelLocalX, 24.0F);
}

TEST(CertifiedProductWidgets, TabBarRejectsEmptyItems) {
    ImGuiContextGuard guard;
    WidgetFixture fixture;
    BeginWindow();

    duct::editor_widgets::DuctTabBarState state{};
    auto result =
        duct::editor_widgets::DuctTabBar(fixture.ui, state, duct::editor_widgets::DuctTabBarDesc{});

    EndWindow();
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::InvalidData);
    EXPECT_NE(result.GetMessage().find("at least one item"), std::string_view::npos);
}

TEST(CertifiedProductWidgets, TabBarRejectsZeroItemId) {
    ImGuiContextGuard guard;
    WidgetFixture fixture;
    BeginWindow();

    duct::editor_widgets::DuctTabBarState state{};
    const duct::editor_widgets::DuctTabBarItemDesc items[]{
        duct::editor_widgets::DuctTabBarItemDesc{.itemId{}, .label = "Projects"},
    };
    auto result = duct::editor_widgets::DuctTabBar(
        fixture.ui, state, duct::editor_widgets::DuctTabBarDesc{.items = items});

    EndWindow();
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::InvalidData);
    EXPECT_NE(result.GetMessage().find("non-zero item id"), std::string_view::npos);
}

TEST(CertifiedProductWidgets, TabBarActivatesClickedItemAndDrawsUnderline) {
    ImGuiContextGuard guard;
    WidgetFixture fixture;
    BeginWindow();

    duct::editor_widgets::DuctTabBarState state{
        .activeItemId = duct::editor_widgets::DuctTabBarItemId{.value = 1U}};
    const duct::editor_widgets::DuctTabBarItemDesc items[]{
        duct::editor_widgets::DuctTabBarItemDesc{
            .itemId = duct::editor_widgets::DuctTabBarItemId{.value = 1U}, .label = "Projects"},
        duct::editor_widgets::DuctTabBarItemDesc{
            .itemId = duct::editor_widgets::DuctTabBarItemId{.value = 2U}, .label = "Templates"},
    };
    auto result = duct::editor_widgets::DuctTabBar(
        fixture.ui, state, duct::editor_widgets::DuctTabBarDesc{.items = items});

    EndWindow();
    ASSERT_TRUE(result.IsOk()) << result.GetMessage();
    EXPECT_EQ(result.Unwrap().activeItemId.value, 1U);
}

TEST(CertifiedProductWidgets, TabBarRejectsActivatingDisabledItem) {
    duct::editor_widgets::DuctTabBarState state{};
    const duct::editor_widgets::DuctTabBarItemDesc item{
        .itemId = duct::editor_widgets::DuctTabBarItemId{.value = 5U},
        .label = "Settings",
        .disabled = true,
    };

    auto result = duct::editor_widgets::ActivateTabBarItem(state, item);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::InvalidData);
    EXPECT_FALSE(duct::editor_widgets::IsValid(state.activeItemId));
}

TEST(CertifiedProductWidgets, ProjectCardRejectsMissingNameBeforeThemeCheck) {
    duct::ui_runtime::UiDrawContext ui{};

    auto result = duct::editor_widgets::DuctProjectCard(
        ui, duct::editor_widgets::DuctProjectCardDesc{.displayName = nullptr,
                                                      .path = "D:/projects/fft"});

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::InvalidData);
    EXPECT_NE(result.GetMessage().find("stable label"), std::string_view::npos);
    EXPECT_EQ(result.GetMessage().find("theme"), std::string::npos);
}

TEST(CertifiedProductWidgets, ProjectCardRejectsMissingPathBeforeThemeCheck) {
    duct::ui_runtime::UiDrawContext ui{};

    auto result = duct::editor_widgets::DuctProjectCard(
        ui, duct::editor_widgets::DuctProjectCardDesc{.displayName = "FFT Ocean", .path = nullptr});

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::InvalidData);
    EXPECT_NE(result.GetMessage().find("stable label"), std::string_view::npos);
}

TEST(CertifiedProductWidgets, ProjectCardRejectsMissingThemeForValidDesc) {
    duct::ui_runtime::UiDrawContext ui{};

    auto result = duct::editor_widgets::DuctProjectCard(
        ui, duct::editor_widgets::DuctProjectCardDesc{.displayName = "FFT Ocean",
                                                      .path = "D:/projects/fft"});

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::InvalidData);
    EXPECT_NE(result.GetMessage().find("theme"), std::string_view::npos);
}

TEST(CertifiedProductWidgets, ProjectCardRejectsTagWithMissingLabel) {
    ImGuiContextGuard guard;
    WidgetFixture fixture;
    BeginWindow();

    const duct::editor_widgets::DuctProjectCardTag tags[]{
        duct::editor_widgets::DuctProjectCardTag{.label = nullptr,
                                                 .kind = duct::editor_widgets::DuctBadgeKind::Tech},
    };
    auto result = duct::editor_widgets::DuctProjectCard(
        fixture.ui, duct::editor_widgets::DuctProjectCardDesc{
                        .displayName = "FFT Ocean", .path = "D:/projects/fft", .tags = tags});

    EndWindow();
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::InvalidData);
    EXPECT_NE(result.GetMessage().find("tag"), std::string_view::npos);
}

TEST(CertifiedProductWidgets, ProjectCardDrawsFullDescInLiveContext) {
    ImGuiContextGuard guard;
    WidgetFixture fixture;
    BeginWindow();

    const duct::editor_widgets::DuctProjectCardTag tags[]{
        duct::editor_widgets::DuctProjectCardTag{.label = "C++",
                                                 .kind = duct::editor_widgets::DuctBadgeKind::Tech},
        duct::editor_widgets::DuctProjectCardTag{.label = "Vulkan",
                                                 .kind = duct::editor_widgets::DuctBadgeKind::Info},
    };
    auto result = duct::editor_widgets::DuctProjectCard(
        fixture.ui, duct::editor_widgets::DuctProjectCardDesc{
                        .displayName = "FFT Ocean",
                        .path = "D:/projects/fft_ocean",
                        .metaText = "Last opened 2 days ago",
                        .tags = tags,
                        .statusLabel = "Needs Upgrade",
                        .statusKind = duct::editor_widgets::DuctBadgeKind::Warning,
                        .favorite = true,
                        .selected = true,
                        .width = 360.0F,
                    });

    EndWindow();
    ASSERT_TRUE(result.IsOk()) << result.GetMessage();
}

TEST(CertifiedProductWidgets, ProjectCardDoesNotLeakTrailingSameLine) {
    ImGuiContextGuard guard;
    WidgetFixture fixture;
    BeginWindow();

    const duct::editor_widgets::DuctProjectCardTag tags[]{
        duct::editor_widgets::DuctProjectCardTag{.label = "C++",
                                                 .kind = duct::editor_widgets::DuctBadgeKind::Tech},
    };
    auto result = duct::editor_widgets::DuctProjectCard(
        fixture.ui, duct::editor_widgets::DuctProjectCardDesc{
                        .displayName = "Material Lab",
                        .path = "D:/projects/material",
                        .tags = tags,
                        .statusLabel = "Missing files",
                        .statusKind = duct::editor_widgets::DuctBadgeKind::Error,
                        .width = 360.0F});
    ImGui::Button("Sentinel", ImVec2{60.0F, 20.0F});
    const float sentinelLocalX = ImGui::GetItemRectMin().x - ImGui::GetWindowPos().x;

    EndWindow();
    ASSERT_TRUE(result.IsOk()) << result.GetMessage();
    EXPECT_LT(sentinelLocalX, 24.0F);
}

TEST(CertifiedProductWidgets, ProjectCardDisabledDoesNotReportClick) {
    ImGuiContextGuard guard;
    WidgetFixture fixture;
    BeginWindow();

    auto result = duct::editor_widgets::DuctProjectCard(
        fixture.ui, duct::editor_widgets::DuctProjectCardDesc{.displayName = "Old Prototype",
                                                              .path = "D:/projects/proto",
                                                              .disabled = true,
                                                              .width = 360.0F});

    EndWindow();
    ASSERT_TRUE(result.IsOk()) << result.GetMessage();
    EXPECT_FALSE(result.Unwrap().clicked);
}
