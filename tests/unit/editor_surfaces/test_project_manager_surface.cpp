#include "engine/ui/editor_surfaces/project_manager_surface.h"
#include "engine/ui/editor_surfaces/project_manager_surface_actions_internal.h"

#include "engine/ui/imgui_theme/imgui_theme.h"
#include "engine/ui/ui_runtime/generated/editor_icon_manifest.generated.h"
#include "engine/ui/ui_runtime/ui_icon_registry.h"
#include "engine/ui/ui_runtime/ui_texture_policy.h"

#include <gtest/gtest.h>
#include <imgui.h>

#include <array>
#include <cstddef>
#include <string>
#include <string_view>
#include <type_traits>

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
        ImGui::GetIO().DisplaySize = ImVec2{900.0F, 640.0F};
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

struct SurfaceFixture {
    duct::imgui_theme::EditorThemeRuntimeStore theme{};
    duct::ui_runtime::UiIconRegistry icons{};
    duct::ui_runtime::UiTexturePolicy texturePolicy{};
    duct::ui_runtime::UiDrawContext ui{};

    SurfaceFixture() : icons(MakeIconRegistry()), texturePolicy(MakeTexturePolicy()) {
        auto applied = ApplyThemeStore(theme);
        EXPECT_TRUE(applied.IsOk()) << applied.GetMessage();
        ui = duct::ui_runtime::UiDrawContext{
            .theme = &theme,
            .icons = &icons,
            .texturePolicy = &texturePolicy,
        };
    }
};

template <std::size_t Size, std::size_t TextSize>
[[nodiscard]] constexpr auto MakeTextBuffer(const char (&text)[TextSize]) noexcept
    -> std::array<char, Size> {
    static_assert(Size > 0);
    std::array<char, Size> buffer{};
    const std::size_t copyCount = TextSize < Size ? TextSize : Size;
    for (std::size_t i = 0; i < copyCount; ++i) {
        buffer[i] = text[i];
    }
    buffer[Size - 1] = '\0';
    return buffer;
}

void BeginSurfaceWindow() {
    ImGui::NewFrame();
    ImGui::SetNextWindowPos(ImVec2{0.0F, 0.0F});
    ImGui::SetNextWindowSize(ImVec2{820.0F, 560.0F});
    ImGui::Begin("Project Manager Surface Test");
}

void EndSurfaceWindow() {
    ImGui::End();
    ImGui::Render();
}

[[nodiscard]] auto HasAction(const duct::editor::ui::ProjectManagerSurfaceResult& result,
                             duct::editor::ui::ProjectManagerActionKind kind,
                             std::string_view stableId = {}, std::string_view text = {}) -> bool {
    for (const auto& action : result.actions) {
        if (action.kind == kind && action.stableId == stableId && action.text == text) {
            return true;
        }
    }
    return false;
}

} // namespace

TEST(ProjectManagerSurface, PublicTextContractUsesNulTerminatedPointers) {
    static_assert(
        std::is_same_v<decltype(duct::editor::ui::ProjectManagerRowView{}.stableId), const char*>);
    static_assert(std::is_same_v<decltype(duct::editor::ui::ProjectManagerRowView{}.displayName),
                                 const char*>);
    static_assert(std::is_same_v<decltype(duct::editor::ui::ProjectManagerBannerView{}.message),
                                 const char*>);
    static_assert(
        std::is_same_v<decltype(duct::editor::ui::ProjectManagerSurfaceViewModel{}.searchText),
                       const char*>);
}

TEST(ProjectManagerSurface, DrawsModelWithoutEmittingActionsWhenIdle) {
    ImGuiContextGuard guard;
    SurfaceFixture fixture;

    std::array<char, 64> search{};
    std::array<char, 96> projectName = MakeTextBuffer<96>("NewDuctProject");
    std::array<char, 192> parentFolder = MakeTextBuffer<192>("D:/Duct/Projects");
    std::array<char, 192> importPath = MakeTextBuffer<192>("D:/External/Imported.ductproj");
    std::array<char, 192> scanFolder = MakeTextBuffer<192>("D:/Duct/Scan");
    std::array<char, 192> openPath = MakeTextBuffer<192>("D:/Duct/Projects/Demo/Demo.ductproj");
    const std::array<duct::editor::ui::ProjectManagerRowView, 2> rows{{
        duct::editor::ui::ProjectManagerRowView{
            .stableId = "project-a",
            .displayName = "Duct Project A",
            .path = "D:/Duct/Projects/A/A.ductproj",
            .lastOpenedText = "Today",
            .state = duct::editor::ui::ProjectManagerRowState::Valid,
            .favorite = true,
            .selected = true,
        },
        duct::editor::ui::ProjectManagerRowView{
            .stableId = "project-b",
            .displayName = "Missing Project",
            .path = "D:/Duct/Missing/Missing.ductproj",
            .lastOpenedText = "Missing on disk",
            .state = duct::editor::ui::ProjectManagerRowState::Missing,
        },
    }};
    const std::array<duct::editor::ui::ProjectManagerBannerView, 1> banners{{
        duct::editor::ui::ProjectManagerBannerView{
            .kind = duct::editor::ui::ProjectManagerBannerKind::Info,
            .message = "Project manager ready.",
        },
    }};
    duct::editor::ui::ProjectManagerSurfaceViewModel model{
        .searchText = search.data(),
        .searchBuffer = search.data(),
        .searchBufferSize = search.size(),
        .rows = std::span<const duct::editor::ui::ProjectManagerRowView>{rows},
        .banners = std::span<const duct::editor::ui::ProjectManagerBannerView>{banners},
        .dialog =
            duct::editor::ui::ProjectManagerDialogView{
                .projectNameBuffer = projectName.data(),
                .projectNameBufferSize = projectName.size(),
                .parentFolderBuffer = parentFolder.data(),
                .parentFolderBufferSize = parentFolder.size(),
                .importProjectPathBuffer = importPath.data(),
                .importProjectPathBufferSize = importPath.size(),
                .scanFolderPathBuffer = scanFolder.data(),
                .scanFolderPathBufferSize = scanFolder.size(),
                .openProjectPathBuffer = openPath.data(),
                .openProjectPathBufferSize = openPath.size(),
            },
    };

    BeginSurfaceWindow();
    auto result = duct::editor::ui::DrawProjectManagerSurface(fixture.ui, model);
    EndSurfaceWindow();

    ASSERT_TRUE(result.IsOk()) << result.GetMessage();
    EXPECT_TRUE(result.Unwrap().actions.empty());
}

TEST(ProjectManagerSurface, ActiveModalRequiresWritablePathBuffer) {
    ImGuiContextGuard guard;
    SurfaceFixture fixture;

    std::array<char, 64> search{};
    duct::editor::ui::ProjectManagerSurfaceViewModel model{
        .searchText = search.data(),
        .searchBuffer = search.data(),
        .searchBufferSize = search.size(),
        .dialog =
            duct::editor::ui::ProjectManagerDialogView{
                .kind = duct::editor::ui::ProjectManagerDialogKind::ImportProject,
            },
    };

    BeginSurfaceWindow();
    auto result = duct::editor::ui::DrawProjectManagerSurface(fixture.ui, model);
    EndSurfaceWindow();

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::InvalidData);
    EXPECT_NE(std::string(result.GetMessage()).find("ImportProject"), std::string::npos);
    EXPECT_NE(std::string(result.GetMessage()).find("importProjectPathBuffer"), std::string::npos);
}

TEST(ProjectManagerSurface, ActionContractRecordsSearchTextFromWritableBuffer) {
    std::array<char, 32> search = MakeTextBuffer<32>("Duct Demo");
    duct::editor::ui::ProjectManagerSurfaceResult result;

    duct::editor::ui::detail::AppendSearchChangedAction(true, search.data(), search.size(), result);

    ASSERT_EQ(result.actions.size(), 1U);
    EXPECT_TRUE(HasAction(result, duct::editor::ui::ProjectManagerActionKind::SearchChanged, {},
                          "Duct Demo"));
}

TEST(ProjectManagerSurface, ActionContractEmitsSelectedValidRowActions) {
    const std::array<duct::editor::ui::ProjectManagerRowView, 1> rows{{
        duct::editor::ui::ProjectManagerRowView{
            .stableId = "project-a",
            .state = duct::editor::ui::ProjectManagerRowState::Valid,
            .selected = true,
        },
    }};
    duct::editor::ui::ProjectManagerSurfaceViewModel model{
        .rows = std::span<const duct::editor::ui::ProjectManagerRowView>{rows},
    };
    duct::editor::ui::ProjectManagerSurfaceResult result;

    const auto append = duct::editor::ui::detail::AppendActionColumnActions(
        model,
        duct::editor::ui::detail::ProjectManagerActionColumnInput{
            .editSelectedClicked = true,
            .revealSelectedClicked = true,
            .refreshSelectedClicked = true,
            .toggleFavoriteClicked = true,
            .removeSelectedClicked = true,
        },
        result);
    ASSERT_TRUE(append.IsOk());

    EXPECT_TRUE(
        HasAction(result, duct::editor::ui::ProjectManagerActionKind::EditSelected, "project-a"));
    EXPECT_TRUE(
        HasAction(result, duct::editor::ui::ProjectManagerActionKind::RevealSelected, "project-a"));
    EXPECT_TRUE(HasAction(result, duct::editor::ui::ProjectManagerActionKind::RefreshSelected,
                          "project-a"));
    EXPECT_TRUE(
        HasAction(result, duct::editor::ui::ProjectManagerActionKind::ToggleFavorite, "project-a"));
    EXPECT_TRUE(
        HasAction(result, duct::editor::ui::ProjectManagerActionKind::RemoveSelected, "project-a"));
}

TEST(ProjectManagerSurface, ActionContractEmitsRecentRowClickActions) {
    duct::editor::ui::ProjectManagerSurfaceResult result;
    const duct::editor::ui::ProjectManagerRowView row{
        .stableId = "project-a",
        .state = duct::editor::ui::ProjectManagerRowState::Valid,
    };

    const auto append = duct::editor::ui::detail::AppendProjectRowActions(
        row,
        duct::editor::ui::detail::ProjectManagerRowInput{
            .rowClicked = true,
        },
        result);
    ASSERT_TRUE(append.IsOk());

    ASSERT_EQ(result.actions.size(), 1U);
    EXPECT_TRUE(
        HasAction(result, duct::editor::ui::ProjectManagerActionKind::SelectRecent, "project-a"));
}

TEST(ProjectManagerSurface, ActionContractEmitsRecentRowDoubleClickOpenForValidRow) {
    duct::editor::ui::ProjectManagerSurfaceResult result;
    const duct::editor::ui::ProjectManagerRowView row{
        .stableId = "project-a",
        .state = duct::editor::ui::ProjectManagerRowState::Valid,
    };

    const auto append = duct::editor::ui::detail::AppendProjectRowActions(
        row,
        duct::editor::ui::detail::ProjectManagerRowInput{
            .rowDoubleClicked = true,
        },
        result);
    ASSERT_TRUE(append.IsOk());

    ASSERT_EQ(result.actions.size(), 2U);
    EXPECT_TRUE(
        HasAction(result, duct::editor::ui::ProjectManagerActionKind::SelectRecent, "project-a"));
    EXPECT_TRUE(
        HasAction(result, duct::editor::ui::ProjectManagerActionKind::OpenRecent, "project-a"));
}

TEST(ProjectManagerSurface, ActionContractSuppressesOpenRecentForInvalidRows) {
    for (const auto state : {duct::editor::ui::ProjectManagerRowState::Missing,
                             duct::editor::ui::ProjectManagerRowState::Corrupt}) {
        duct::editor::ui::ProjectManagerSurfaceResult result;
        const duct::editor::ui::ProjectManagerRowView row{
            .stableId = "project-a",
            .state = state,
        };

        const auto append = duct::editor::ui::detail::AppendProjectRowActions(
            row,
            duct::editor::ui::detail::ProjectManagerRowInput{
                .rowDoubleClicked = true,
            },
            result);

        ASSERT_TRUE(append.IsOk());
        EXPECT_TRUE(result.actions.empty());
    }
}

TEST(ProjectManagerSurface, ActionContractEmitsRecentRowFavoriteAction) {
    duct::editor::ui::ProjectManagerSurfaceResult result;
    const duct::editor::ui::ProjectManagerRowView row{
        .stableId = "project-a",
        .state = duct::editor::ui::ProjectManagerRowState::Valid,
    };

    const auto append = duct::editor::ui::detail::AppendProjectRowActions(
        row,
        duct::editor::ui::detail::ProjectManagerRowInput{
            .favoriteClicked = true,
        },
        result);
    ASSERT_TRUE(append.IsOk());

    ASSERT_EQ(result.actions.size(), 1U);
    EXPECT_TRUE(
        HasAction(result, duct::editor::ui::ProjectManagerActionKind::ToggleFavorite, "project-a"));
}

TEST(ProjectManagerSurface, ActionContractRejectsInteractedRowWithoutStableId) {
    for (const char* stableId : std::array<const char*, 2>{nullptr, ""}) {
        duct::editor::ui::ProjectManagerSurfaceResult result;
        const duct::editor::ui::ProjectManagerRowView row{
            .stableId = stableId,
            .state = duct::editor::ui::ProjectManagerRowState::Valid,
        };

        const auto append = duct::editor::ui::detail::AppendProjectRowActions(
            row,
            duct::editor::ui::detail::ProjectManagerRowInput{
                .rowClicked = true,
            },
            result);

        ASSERT_TRUE(append.IsErr());
        EXPECT_EQ(append.GetError(), duct::ErrorCode::InvalidData);
        EXPECT_TRUE(result.actions.empty());
    }
}

TEST(ProjectManagerSurface, ActionContractRejectsSelectedRowWithoutStableId) {
    for (const char* stableId : std::array<const char*, 2>{nullptr, ""}) {
        const std::array<duct::editor::ui::ProjectManagerRowView, 1> rows{{
            duct::editor::ui::ProjectManagerRowView{
                .stableId = stableId,
                .state = duct::editor::ui::ProjectManagerRowState::Valid,
                .selected = true,
            },
        }};
        duct::editor::ui::ProjectManagerSurfaceViewModel model{
            .rows = std::span<const duct::editor::ui::ProjectManagerRowView>{rows},
        };
        duct::editor::ui::ProjectManagerSurfaceResult result;

        const auto append = duct::editor::ui::detail::AppendActionColumnActions(
            model,
            duct::editor::ui::detail::ProjectManagerActionColumnInput{
                .revealSelectedClicked = true,
            },
            result);

        ASSERT_TRUE(append.IsErr());
        EXPECT_EQ(append.GetError(), duct::ErrorCode::InvalidData);
        EXPECT_TRUE(result.actions.empty());
    }
}

TEST(ProjectManagerSurface, ActionContractRejectsMultipleSelectedRows) {
    const std::array<duct::editor::ui::ProjectManagerRowView, 2> rows{{
        duct::editor::ui::ProjectManagerRowView{
            .stableId = "project-a",
            .state = duct::editor::ui::ProjectManagerRowState::Valid,
            .selected = true,
        },
        duct::editor::ui::ProjectManagerRowView{
            .stableId = "project-b",
            .state = duct::editor::ui::ProjectManagerRowState::Valid,
            .selected = true,
        },
    }};
    duct::editor::ui::ProjectManagerSurfaceViewModel model{
        .rows = std::span<const duct::editor::ui::ProjectManagerRowView>{rows},
    };
    duct::editor::ui::ProjectManagerSurfaceResult result;

    const auto append = duct::editor::ui::detail::AppendActionColumnActions(
        model,
        duct::editor::ui::detail::ProjectManagerActionColumnInput{
            .editSelectedClicked = true,
        },
        result);

    ASSERT_TRUE(append.IsErr());
    EXPECT_EQ(append.GetError(), duct::ErrorCode::InvalidData);
    EXPECT_TRUE(result.actions.empty());
}

TEST(ProjectManagerSurface, ModelContractRejectsRowWithoutStableId) {
    for (const char* stableId : std::array<const char*, 2>{nullptr, ""}) {
        const std::array<duct::editor::ui::ProjectManagerRowView, 1> rows{{
            duct::editor::ui::ProjectManagerRowView{
                .stableId = stableId,
                .state = duct::editor::ui::ProjectManagerRowState::Valid,
            },
        }};
        const duct::editor::ui::ProjectManagerSurfaceViewModel model{
            .rows = std::span<const duct::editor::ui::ProjectManagerRowView>{rows},
        };

        const auto validation = duct::editor::ui::detail::ValidateProjectManagerSurfaceModel(model);

        ASSERT_TRUE(validation.IsErr());
        EXPECT_EQ(validation.GetError(), duct::ErrorCode::InvalidData);
    }
}

TEST(ProjectManagerSurface, ModelContractRejectsDuplicateRowStableIds) {
    const std::array<duct::editor::ui::ProjectManagerRowView, 2> rows{{
        duct::editor::ui::ProjectManagerRowView{
            .stableId = "project-a",
            .state = duct::editor::ui::ProjectManagerRowState::Valid,
        },
        duct::editor::ui::ProjectManagerRowView{
            .stableId = "project-a",
            .state = duct::editor::ui::ProjectManagerRowState::Missing,
        },
    }};
    const duct::editor::ui::ProjectManagerSurfaceViewModel model{
        .rows = std::span<const duct::editor::ui::ProjectManagerRowView>{rows},
    };

    const auto validation = duct::editor::ui::detail::ValidateProjectManagerSurfaceModel(model);

    ASSERT_TRUE(validation.IsErr());
    EXPECT_EQ(validation.GetError(), duct::ErrorCode::InvalidData);
}

TEST(ProjectManagerSurface, ModelContractRejectsActiveDialogWithoutRequiredBuffer) {
    const duct::editor::ui::ProjectManagerSurfaceViewModel model{
        .dialog =
            duct::editor::ui::ProjectManagerDialogView{
                .kind = duct::editor::ui::ProjectManagerDialogKind::ScanFolder,
            },
    };

    const auto validation = duct::editor::ui::detail::ValidateProjectManagerSurfaceModel(model);

    ASSERT_TRUE(validation.IsErr());
    EXPECT_EQ(validation.GetError(), duct::ErrorCode::InvalidData);
    EXPECT_NE(std::string(validation.GetMessage()).find("ScanFolder"), std::string::npos);
    EXPECT_NE(std::string(validation.GetMessage()).find("scanFolderPathBuffer"), std::string::npos);
}

TEST(ProjectManagerSurface, ActionContractSuppressesEditForMissingSelection) {
    const std::array<duct::editor::ui::ProjectManagerRowView, 1> rows{{
        duct::editor::ui::ProjectManagerRowView{
            .stableId = "missing-project",
            .state = duct::editor::ui::ProjectManagerRowState::Missing,
            .selected = true,
        },
    }};
    duct::editor::ui::ProjectManagerSurfaceViewModel model{
        .rows = std::span<const duct::editor::ui::ProjectManagerRowView>{rows},
    };
    duct::editor::ui::ProjectManagerSurfaceResult result;

    const auto append = duct::editor::ui::detail::AppendActionColumnActions(
        model,
        duct::editor::ui::detail::ProjectManagerActionColumnInput{
            .editSelectedClicked = true,
            .revealSelectedClicked = true,
        },
        result);
    ASSERT_TRUE(append.IsOk());

    EXPECT_FALSE(HasAction(result, duct::editor::ui::ProjectManagerActionKind::EditSelected,
                           "missing-project"));
    EXPECT_TRUE(HasAction(result, duct::editor::ui::ProjectManagerActionKind::RevealSelected,
                          "missing-project"));
}

TEST(ProjectManagerSurface, ActionContractEmitsLaunchAndResetActions) {
    duct::editor::ui::ProjectManagerSurfaceViewModel model{.indexRepairAvailable = true};
    duct::editor::ui::ProjectManagerSurfaceResult result;

    const auto append = duct::editor::ui::detail::AppendActionColumnActions(
        model,
        duct::editor::ui::detail::ProjectManagerActionColumnInput{
            .newProjectClicked = true,
            .importProjectClicked = true,
            .scanFolderClicked = true,
            .openPathClicked = true,
            .resetIndexClicked = true,
        },
        result);
    ASSERT_TRUE(append.IsOk());

    EXPECT_TRUE(HasAction(result, duct::editor::ui::ProjectManagerActionKind::NewProjectRequested));
    EXPECT_TRUE(
        HasAction(result, duct::editor::ui::ProjectManagerActionKind::ImportProjectRequested));
    EXPECT_TRUE(HasAction(result, duct::editor::ui::ProjectManagerActionKind::ScanFolderRequested));
    EXPECT_TRUE(HasAction(result, duct::editor::ui::ProjectManagerActionKind::OpenPathRequested));
    EXPECT_TRUE(HasAction(result, duct::editor::ui::ProjectManagerActionKind::ResetIndex));
}

TEST(ProjectManagerSurface, ActionContractMapsModalBrowseConfirmAndCancel) {
    duct::editor::ui::ProjectManagerSurfaceResult result;

    duct::editor::ui::detail::AppendModalActions(
        duct::editor::ui::ProjectManagerDialogKind::OpenProjectPath,
        duct::editor::ui::detail::ProjectManagerModalInput{
            .browseClicked = true,
            .confirmClicked = true,
            .cancelClicked = true,
        },
        result);

    EXPECT_TRUE(HasAction(result, duct::editor::ui::ProjectManagerActionKind::BrowseOpenProject));
    EXPECT_TRUE(HasAction(result, duct::editor::ui::ProjectManagerActionKind::OpenPathConfirmed));
    EXPECT_TRUE(HasAction(result, duct::editor::ui::ProjectManagerActionKind::CloseDialog));
}
