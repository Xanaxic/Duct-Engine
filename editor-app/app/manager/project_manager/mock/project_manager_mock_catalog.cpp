#include "editor-app/app/manager/project_manager/mock/project_manager_mock_catalog.h"

#include <array>
#include <string_view>

namespace duct::editor::project_manager {
namespace {

using TagTone = TagTone;
using TemplateSource = TemplateSource;

constexpr std::array kFftOceanTags{
    TagView{"C++"},
    TagView{"Vulkan"},
    TagView{"WIP", TagTone::Warning},
};
constexpr std::array kMaterialLabProjectTags{
    TagView{"C++"},
    TagView{"Vulkan"},
    TagView{"Sample", TagTone::Info},
};
constexpr std::array kDuctSandboxTags{
    TagView{"C++"},
    TagView{"Vulkan"},
    TagView{"Jolt"},
    TagView{"WIP", TagTone::Warning},
};

const std::array kProjects{
    ProjectView{
        .stableId = "preview.project.fft_ocean",
        .name = "FFT Ocean",
        .path = R"(D:\project\FFT OCEAN)",
        .meta = "Duct 0.1.0-dev   |   Edited 2026-07-02 11:45",
        .favorite = true,
        .tags = kFftOceanTags,
        .engineVersion = "0.1.0-dev",
        .created = "2026-06-18",
        .lastEdited = "2026-07-02",
        .projectType = "C++ Project",
    },
    ProjectView{
        .stableId = "preview.project.material_lab",
        .name = "Material Lab",
        .path = R"(D:\duct\samples\material_lab)",
        .meta = "Duct 0.1.0-dev   |   Edited 2026-07-01 15:28",
        .tags = kMaterialLabProjectTags,
        .engineVersion = "0.1.0-dev",
        .created = "2026-06-20",
        .lastEdited = "2026-07-01",
        .projectType = "C++ Project",
    },
    ProjectView{
        .stableId = "preview.project.duct_sandbox",
        .name = "Duct Sandbox",
        .path = R"(D:\duct\sandbox)",
        .meta = "Duct 0.1.0-dev   |   Edited 2026-06-29 18:02",
        .tags = kDuctSandboxTags,
        .engineVersion = "0.1.0-dev",
        .created = "2026-06-10",
        .lastEdited = "2026-06-29",
        .projectType = "C++ Project",
    },
    ProjectView{
        .stableId = "preview.project.desert_test",
        .name = "Desert Test",
        .path = R"(D:\project\Desert Test)",
        .meta = "Duct 0.0.9   |   Edited 2026-06-20 09:11",
        .status = "Needs Upgrade",
        .statusTone = TagTone::Warning,
        .engineVersion = "0.0.9",
        .created = "2026-05-30",
        .lastEdited = "2026-06-20",
        .projectType = "C++ Project",
    },
    ProjectView{
        .stableId = "preview.project.old_prototype",
        .name = "Old Prototype",
        .path = R"(D:\backup\old_prototype)",
        .meta = "Duct 0.0.7   |   Edited 2026-05-11 22:17",
        .status = "Missing Path",
        .statusTone = TagTone::Error,
        .missingPath = true,
        .engineVersion = "0.0.7",
        .created = "2026-04-01",
        .lastEdited = "2026-05-11",
        .projectType = "C++ Project",
    },
};

constexpr std::array kEmptyProjectTags{
    TagView{"Built-in", TagTone::Warning},
    TagView{"Duct 0.1+"},
};
constexpr std::array kBasic3dTags{
    TagView{"Built-in", TagTone::Warning},
    TagView{"Duct 0.1+"},
};
constexpr std::array kMaterialLabTemplateTags{
    TagView{"Built-in", TagTone::Warning},
    TagView{"Rendering", TagTone::Info},
};
constexpr std::array kFirstPersonTags{
    TagView{"Custom"},
    TagView{"Gameplay", TagTone::Success},
};
constexpr std::array kPhysicsSandboxTags{
    TagView{"Custom"},
    TagView{"Jolt", TagTone::Success},
};

constexpr std::array<std::string_view, 4> kEmptyProjectIncludes{
    "Empty default scene",
    "Content and Config directories",
    "Default engine configuration",
    "Project manifest",
};
constexpr std::array<std::string_view, 4> kBasic3dIncludes{
    "Camera and directional light",
    "Primitive test scene",
    "Default input profile",
    "Project manifest",
};
constexpr std::array<std::string_view, 4> kMaterialLabIncludes{
    "Material preview scene",
    "Lighting presets",
    "Shader sample assets",
    "Project manifest",
};
constexpr std::array<std::string_view, 4> kFirstPersonIncludes{
    "First-person controller",
    "Input action map",
    "Interaction sample",
    "Project manifest",
};
constexpr std::array<std::string_view, 4> kPhysicsSandboxIncludes{
    "Rigid-body test scene",
    "Collision layers",
    "Physics debug setup",
    "Project manifest",
};

const std::array kTemplates{
    TemplateView{
        .stableId = "preview.template.empty_project",
        .name = "Empty Project",
        .category = "Built-in Template",
        .descriptionLine1 = "Clean project with an empty",
        .descriptionLine2 = "default scene.",
        .engineVersion = "Duct 0.1+",
        .source = TemplateSource::BuiltIn,
        .tags = kEmptyProjectTags,
        .includes = kEmptyProjectIncludes,
    },
    TemplateView{
        .stableId = "preview.template.basic_3d",
        .name = "Basic 3D",
        .category = "Built-in Template",
        .descriptionLine1 = "Starter scene with camera, light,",
        .descriptionLine2 = "and test geometry.",
        .engineVersion = "Duct 0.1+",
        .source = TemplateSource::BuiltIn,
        .tags = kBasic3dTags,
        .includes = kBasic3dIncludes,
    },
    TemplateView{
        .stableId = "preview.template.material_lab",
        .name = "Material Lab",
        .category = "Built-in Template",
        .descriptionLine1 = "Focused workspace for shader and",
        .descriptionLine2 = "material iteration.",
        .engineVersion = "Duct 0.1+",
        .source = TemplateSource::BuiltIn,
        .tags = kMaterialLabTemplateTags,
        .includes = kMaterialLabIncludes,
    },
    TemplateView{
        .stableId = "preview.template.first_person",
        .name = "First Person",
        .category = "Custom Template",
        .descriptionLine1 = "Movement, camera, and basic",
        .descriptionLine2 = "interaction setup.",
        .engineVersion = "Duct 0.1+",
        .source = TemplateSource::Custom,
        .tags = kFirstPersonTags,
        .includes = kFirstPersonIncludes,
    },
    TemplateView{
        .stableId = "preview.template.physics_sandbox",
        .name = "Physics Sandbox",
        .category = "Custom Template",
        .descriptionLine1 = "Simple testbed for rigid bodies",
        .descriptionLine2 = "and scene experiments.",
        .engineVersion = "Duct 0.1+",
        .source = TemplateSource::Custom,
        .tags = kPhysicsSandboxTags,
        .includes = kPhysicsSandboxIncludes,
    },
};

constexpr SummaryView kSummary{
    .statusEngineText = "Duct Engine 0.1.0-dev",
    .projectCountText = "4 projects indexed",
    .lastScanText = "Last scan: 14:32",
    .updateActionLabel = "Check for Updates",
    .templateCountText = "5 templates available",
    .newProjectEngineText = "Duct 0.1.0-dev",
    .customTemplateEngineText = "Duct 0.1+",
};

constexpr SummaryView kEmptySummary{
    .statusEngineText = "Duct Engine 0.1.0-dev",
    .projectCountText = "0 projects indexed",
    .lastScanText = "Recent projects index",
    .updateActionLabel = "Check for Updates",
    .templateCountText = "5 templates available",
    .newProjectEngineText = "Duct 0.1.0-dev",
    .customTemplateEngineText = "Duct 0.1+",
};

constexpr CapabilityView kPreviewCapabilities{
    .newProject = true,
    .importProject = true,
    .scanFolder = true,
    .openProject = true,
    .openProjectFolder = true,
    .duplicateProject = true,
    .renameProject = true,
    .saveProjectAsTemplate = true,
    .removeProject = true,
    .createProject = true,
    .openTemplateFolder = true,
    .deleteTemplate = true,
    .checkForUpdates = true,
};

} // namespace

auto MockContentView() noexcept -> ContentView {
    return ContentView{
        .projects = kProjects,
        .templates = kTemplates,
        .summary = kSummary,
        .capabilities = kPreviewCapabilities,
    };
}

auto PreviewContentView(PreviewScenario scenario) -> Result<ContentView> {
    switch (scenario) {
    case PreviewScenario::ProjectsEmpty:
    case PreviewScenario::RecentIndexError:
        return Result<ContentView>::Ok(ContentView{
            .projects = {},
            .templates = kTemplates,
            .summary = kEmptySummary,
            .capabilities = kPreviewCapabilities,
        });
    case PreviewScenario::Projects:
    case PreviewScenario::TemplatesAll:
    case PreviewScenario::TemplatesBuiltIn:
    case PreviewScenario::TemplatesCustom:
    case PreviewScenario::Settings:
    case PreviewScenario::NewProject:
    case PreviewScenario::SaveTemplate:
    case PreviewScenario::RemoveProjectConfirmation:
    case PreviewScenario::DeleteTemplateConfirmation:
        return Result<ContentView>::Ok(MockContentView());
    }
    return Result<ContentView>::Err(ErrorCode::InvalidData,
                                    "Unknown Project Manager preview content scenario",
                                    duct::ErrorSubsystem::Editor);
}

} // namespace duct::editor::project_manager
