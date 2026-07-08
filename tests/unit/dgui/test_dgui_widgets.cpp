#include "engine/ui/dgui/dgui_context.h"
#include "engine/ui/dgui/dgui_virtual_list.h"
#include "engine/ui/dgui/dgui_widgets.h"
#include "engine/ui/ui_runtime/generated/editor_icon_manifest.generated.h"
#include "engine/ui/ui_runtime/ui_icon_registry.h"
#include "engine/ui/ui_runtime/ui_texture_policy.h"

#include <gtest/gtest.h>
#include <imgui.h>

#include <array>
#include <string>
#include <string_view>
#include <utility>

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
        ImGui::GetIO().DisplaySize = ImVec2{360.0F, 240.0F};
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
    constexpr duct::ui_runtime::UiIconAtlasDesc kAtlas{
        .textureId = 0x0000000200000001ULL,
        .width = 512,
        .height = 128,
    };
    auto applied = icons.ApplyAtlas(kAtlas, duct::ui_runtime::GeneratedEditorIconManifest());
    EXPECT_TRUE(applied.IsOk()) << applied.GetMessage();
    return icons;
}

[[nodiscard]] auto MakeTexturePolicy() -> duct::ui_runtime::UiTexturePolicy {
    duct::ui_runtime::UiTexturePolicy policy;
    const duct::ui_runtime::UiTextureRoleAvailabilityDesc availability[]{
        duct::ui_runtime::UiTextureRoleAvailabilityDesc{
            .role = duct::ui_runtime::UiTextureRole::IconAtlas,
            .availableSlots = 1,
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
    ImGui::SetNextWindowSize(ImVec2{320.0F, 180.0F});
    ImGui::Begin("DGUI widgets");
}

void EndWindow() {
    ImGui::End();
    ImGui::Render();
}

[[nodiscard]] auto BeginContext(WidgetFixture& fixture) -> duct::dgui::DguiContext {
    auto context = duct::dgui::BeginDguiFrame(fixture.ui);
    EXPECT_TRUE(context.IsOk()) << context.GetMessage();
    return context.Unwrap();
}

} // namespace

TEST(DguiWidgets, InvalidButtonVariantReturnsErrBeforeDrawing) {
    WidgetFixture fixture;
    duct::dgui::DguiContext context = BeginContext(fixture);

    auto result =
        duct::dgui::Button(context, duct::dgui::DguiButtonDesc{
                                        .label = "Invalid",
                                        .variant = static_cast<duct::dgui::DguiButtonVariant>(255),
                                    });

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::InvalidData);
    EXPECT_NE(result.GetMessage().find("variant"), std::string_view::npos);
}

TEST(DguiWidgets, InvalidStatusBadgeKindReturnsErr) {
    WidgetFixture fixture;
    duct::dgui::DguiContext context = BeginContext(fixture);

    auto result =
        duct::dgui::StatusBadge(context, duct::dgui::DguiStatusBadgeDesc{
                                             .label = "Unknown",
                                             .kind = static_cast<duct::dgui::DguiStatusKind>(255),
                                         });

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::InvalidData);
    EXPECT_NE(result.GetMessage().find("status"), std::string_view::npos);
}

TEST(DguiWidgets, MissingIconRegistryReturnsErrForIconButton) {
    ImGuiContextGuard guard;
    WidgetFixture fixture;
    BeginWindow();
    duct::dgui::DguiContext context = BeginContext(fixture);
    fixture.ui.icons = nullptr;
    context.ui = &fixture.ui;

    auto result =
        duct::dgui::IconButton(context, duct::dgui::DguiButtonDesc{
                                            .label = "New",
                                            .iconRole = duct::imgui_theme::EditorIconRole::DuctLogo,
                                        });

    EndWindow();
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::InvalidData);
    EXPECT_NE(result.GetMessage().find("icon registry"), std::string_view::npos);
}

TEST(DguiWidgets, InvalidIconRoleIsValidatedBeforeImGuiContext) {
    WidgetFixture fixture;
    duct::dgui::DguiContext context = BeginContext(fixture);

    auto result = duct::dgui::IconButton(
        context, duct::dgui::DguiButtonDesc{
                     .label = "Invalid Icon",
                     .iconRole = static_cast<duct::imgui_theme::EditorIconRole>(255),
                 });

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::InvalidData);
    EXPECT_NE(result.GetMessage().find("icon role"), std::string_view::npos);
    EXPECT_EQ(result.GetMessage().find("live ImGui context"), std::string::npos);
}

TEST(DguiWidgets, MissingImGuiContextReturnsErrAfterValidation) {
    WidgetFixture fixture;
    duct::dgui::DguiContext context = BeginContext(fixture);

    auto result = duct::dgui::Button(context, duct::dgui::DguiButtonDesc{.label = "Run"});

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::InvalidData);
    EXPECT_NE(result.GetMessage().find("live ImGui context"), std::string_view::npos);
}

TEST(DguiWidgets, DisabledButtonCannotClick) {
    ImGuiContextGuard guard;
    WidgetFixture fixture;
    BeginWindow();
    duct::dgui::DguiContext context = BeginContext(fixture);

    auto result = duct::dgui::Button(context, duct::dgui::DguiButtonDesc{
                                                  .label = "Disabled",
                                                  .disabled = true,
                                              });

    EndWindow();
    ASSERT_TRUE(result.IsOk()) << result.GetMessage();
    EXPECT_FALSE(result.Unwrap().clicked);
    EXPECT_EQ(result.Unwrap().interactionState, duct::dgui::DguiButtonInteractionState::Disabled);
}

TEST(DguiWidgets, FoundationShellsValidateInputs) {
    WidgetFixture fixture;
    duct::dgui::DguiContext context = BeginContext(fixture);

    EXPECT_TRUE(duct::dgui::DenseRow(context, duct::dgui::DguiDenseRowDesc{}).IsErr());
    EXPECT_TRUE(duct::dgui::Card(context, duct::dgui::DguiCardDesc{.label = "Card", .width = -1.0F})
                    .IsErr());
    EXPECT_TRUE(duct::dgui::SidebarItem(context, duct::dgui::DguiSidebarItemDesc{}).IsErr());
    std::array<char, 4> query{};
    EXPECT_TRUE(duct::dgui::SearchBox(context,
                                      duct::dgui::DguiSearchBoxDesc{
                                          .label = "Search",
                                          .buffer = query.data(),
                                          .bufferSize = 0,
                                      })
                    .IsErr());
}

TEST(DguiWidgets, ValidFoundationShellsDrawInImGuiFrame) {
    ImGuiContextGuard guard;
    WidgetFixture fixture;
    BeginWindow();
    duct::dgui::DguiContext context = BeginContext(fixture);
    std::array<char, 16> query{};

    auto row = duct::dgui::DenseRow(context, duct::dgui::DguiDenseRowDesc{
                                                 .label = "Scene",
                                                 .detail = "default.ductscene",
                                                 .status = "Ready",
                                             });
    auto card = duct::dgui::Card(context, duct::dgui::DguiCardDesc{
                                              .label = "Project",
                                              .detail = "Duct Engine",
                                          });
    auto sidebar = duct::dgui::SidebarItem(context, duct::dgui::DguiSidebarItemDesc{
                                                        .label = "Assets",
                                                        .selected = true,
                                                    });
    auto search = duct::dgui::SearchBox(context, duct::dgui::DguiSearchBoxDesc{
                                                     .label = "Search",
                                                     .buffer = query.data(),
                                                     .bufferSize = query.size(),
                                                 });

    EndWindow();
    EXPECT_TRUE(row.IsOk()) << row.GetMessage();
    EXPECT_TRUE(card.IsOk()) << card.GetMessage();
    EXPECT_TRUE(sidebar.IsOk()) << sidebar.GetMessage();
    EXPECT_TRUE(search.IsOk()) << search.GetMessage();
}

TEST(DguiWidgets, DenseRowClipsLongLabelAndDetailInNarrowWidth) {
    ImGuiContextGuard guard;
    WidgetFixture fixture;
    BeginWindow();
    duct::dgui::DguiContext context = BeginContext(fixture);

    auto row = duct::dgui::DenseRow(
        context,
        duct::dgui::DguiDenseRowDesc{
            .label = "A very long label that must not turn clipped text into invalid geometry",
            .detail = "Additional detail that may have no remaining space",
            .status = "Ready",
            .width = 120.0F,
        });

    EndWindow();
    EXPECT_TRUE(row.IsOk()) << row.GetMessage();
}

TEST(DguiVirtualList, RejectsInvalidBeginDesc) {
    duct::dgui::DguiVirtualList list;

    auto result = list.Begin(duct::dgui::DguiVirtualListDesc{
        .itemCount = -1,
        .itemHeight = 18.0F,
    });

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::InvalidData);
}

TEST(DguiVirtualList, BasicStepContract) {
    ImGuiContextGuard guard;
    BeginWindow();
    duct::dgui::DguiVirtualList list;

    auto begin = list.Begin(duct::dgui::DguiVirtualListDesc{
        .itemCount = 12,
        .itemHeight = 18.0F,
    });
    ASSERT_TRUE(begin.IsOk()) << begin.GetMessage();

    auto first = list.Step();
    ASSERT_TRUE(first.IsOk()) << first.GetMessage();
    EXPECT_GE(first.Unwrap().range.start, 0);
    EXPECT_LE(first.Unwrap().range.end, 12);
    EXPECT_GE(first.Unwrap().range.end, first.Unwrap().range.start);

    auto ended = list.End();
    EndWindow();
    EXPECT_TRUE(ended.IsOk()) << ended.GetMessage();
}

TEST(DguiVirtualList, MovedFromListReturnsErr) {
    duct::dgui::DguiVirtualList source;
    duct::dgui::DguiVirtualList moved{std::move(source)};

    auto result = source.Begin(duct::dgui::DguiVirtualListDesc{
        .itemCount = 1,
        .itemHeight = 18.0F,
    });

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::InvalidData);
    EXPECT_NE(result.GetMessage().find("moved-from"), std::string_view::npos);
}
