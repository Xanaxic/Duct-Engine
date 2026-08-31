#include "engine/core/config/project_config.h"
#include "engine/core/identity/project_id.h"
#include "engine/core/io/path_codec.h"
#include "engine/core/reflection/type_registry.h"
#include "engine/ecs/world.h"
#include "engine/scene/scene_serializer.h"
#include "engine/scene/scene_world.h"
#include "engine/tools/editor_project/project_template.h"
#include "engine/tools/editor_project/project_template_transaction_internal.h"

#include "tests/shared/temp_dir.h"

#include <array>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <gtest/gtest.h>
#include <string>
#include <vector>

namespace {

using duct::config::LoadProject;
using duct::config::Project;
using duct::core::ProjectId;
using duct::editor_project::CreateProjectFromTemplate;
using duct::editor_project::CreateProjectTargetPolicy;
using duct::editor_project::CreateProjectTemplateDesc;
using duct::editor_project::detail::CreateProjectTemplatePhase;

[[nodiscard]] auto ReadBinaryFile(const std::filesystem::path& path) -> std::vector<std::byte> {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    EXPECT_TRUE(file.is_open()) << path.string();
    const auto size = file.tellg();
    EXPECT_GE(size, std::streampos{0});
    file.seekg(0, std::ios::beg);

    std::vector<std::byte> bytes(static_cast<std::size_t>(size));
    if (!bytes.empty()) {
        file.read(reinterpret_cast<char*>(bytes.data()), size);
        EXPECT_TRUE(file.good()) << path.string();
    }
    return bytes;
}

} // namespace

TEST(EditorProjectTemplate, CreateGeneratesValidProject) {
    auto temp = duct::tests::TempDir::Create("editor_project_create").Unwrap();
    CreateProjectTemplateDesc desc{
        .projectName = "MyProject",
        .targetParentDir = temp.Path(),
    };

    auto result = CreateProjectFromTemplate(desc);
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    const auto& project = result.Unwrap();

    EXPECT_FALSE(project.id.IsNull());
    EXPECT_EQ(project.name, "MyProject");
}

TEST(EditorProjectTemplate, CreateProducesAllExpectedFiles) {
    auto temp = duct::tests::TempDir::Create("editor_project_files").Unwrap();
    CreateProjectTemplateDesc desc{
        .projectName = "FileProject",
        .targetParentDir = temp.Path(),
    };

    auto result = CreateProjectFromTemplate(desc);
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    const auto projectDir = temp.Path() / "FileProject";

    std::error_code ec;
    EXPECT_TRUE(std::filesystem::exists(projectDir / "FileProject.ductproj", ec));
    EXPECT_TRUE(std::filesystem::exists(projectDir / "Content" / "Scenes" / "Main.ductscene", ec));
    EXPECT_TRUE(std::filesystem::exists(projectDir / "Config" / "engine.toml", ec));
    EXPECT_FALSE(
        std::filesystem::exists(projectDir / ".duct" / "editor" / "default_layout.ini", ec));
}

TEST(EditorProjectTemplate, CreateRoundTripsThroughLoadProject) {
    auto temp = duct::tests::TempDir::Create("editor_project_roundtrip").Unwrap();
    CreateProjectTemplateDesc desc{
        .projectName = "RoundTrip",
        .targetParentDir = temp.Path(),
    };

    auto createResult = CreateProjectFromTemplate(desc);
    ASSERT_TRUE(createResult.IsOk()) << createResult.GetError().Message();
    const auto& created = createResult.Unwrap();

    // Load the created project back.
    auto loaded = LoadProject(created.projectPath);
    ASSERT_TRUE(loaded.IsOk()) << loaded.GetError().Message();
    const auto& loaded2 = loaded.Unwrap();

    EXPECT_EQ(duct::core::FormatGuid(loaded2.id), duct::core::FormatGuid(created.id));
    EXPECT_EQ(loaded2.name, "RoundTrip");
    EXPECT_EQ(loaded2.defaultScene.generic_string(), "Scenes/Main.ductscene");
}

TEST(EditorProjectTemplate, DefaultSceneRoundTripsAsZeroEntities) {
    auto temp = duct::tests::TempDir::Create("editor_project_empty_scene").Unwrap();
    CreateProjectTemplateDesc desc{
        .projectName = "EmptyScene",
        .targetParentDir = temp.Path(),
    };

    auto createResult = CreateProjectFromTemplate(desc);
    ASSERT_TRUE(createResult.IsOk()) << createResult.GetError().Message();
    const auto scenePath = createResult.Unwrap().contentRoot / "Scenes" / "Main.ductscene";

    duct::core::TypeRegistry typeRegistry;
    duct::ecs::World world;
    duct::scene::SceneWorld sceneWorld(world);
    duct::scene::SceneSerializer serializer(typeRegistry);
    auto sceneBytes = ReadBinaryFile(scenePath);
    auto loadResult = serializer.Load(sceneWorld, sceneBytes);

    ASSERT_TRUE(loadResult.IsOk()) << loadResult.GetError().Message();
    EXPECT_EQ(world.GetEntityCount(), 0u);
    EXPECT_EQ(sceneWorld.GetSceneEntityCount(), 0u);

    // The template blob must carry the current format version.
    ASSERT_GE(sceneBytes.size(), 8u);
    const auto version = static_cast<std::uint32_t>(sceneBytes[4]) |
                         (static_cast<std::uint32_t>(sceneBytes[5]) << 8) |
                         (static_cast<std::uint32_t>(sceneBytes[6]) << 16) |
                         (static_cast<std::uint32_t>(sceneBytes[7]) << 24);
    EXPECT_EQ(version, duct::scene::kSceneFormatVersion);
}

TEST(EditorProjectTemplate, ProjectNameValidatorDefinesPortableUtf8Contract) {
    struct TestCase {
        std::string name;
        bool valid;
        duct::ErrorCode errorCode;
    };
    const std::vector<TestCase> cases{
        {.name = "Project", .valid = true, .errorCode = duct::ErrorCode::Unknown},
        {.name = "My Project", .valid = true, .errorCode = duct::ErrorCode::Unknown},
        {.name = "\xE9\xA1\xB9\xE7\x9B\xAE\xF0\x9F\x98\x80",
         .valid = true,
         .errorCode = duct::ErrorCode::Unknown},
        {.name = "", .valid = false, .errorCode = duct::ErrorCode::InvalidData},
        {.name = ".", .valid = false, .errorCode = duct::ErrorCode::InvalidPath},
        {.name = "..", .valid = false, .errorCode = duct::ErrorCode::InvalidPath},
        {.name = " Project", .valid = false, .errorCode = duct::ErrorCode::InvalidPath},
        {.name = "Project ", .valid = false, .errorCode = duct::ErrorCode::InvalidPath},
        {.name = "Project.", .valid = false, .errorCode = duct::ErrorCode::InvalidPath},
        {.name = "Bad/Name", .valid = false, .errorCode = duct::ErrorCode::InvalidPath},
        {.name = "CON", .valid = false, .errorCode = duct::ErrorCode::InvalidPath},
        {.name = "lpt9.txt", .valid = false, .errorCode = duct::ErrorCode::InvalidPath},
        {.name = std::string{"Bad\x1FName", 8},
         .valid = false,
         .errorCode = duct::ErrorCode::InvalidPath},
        {.name = std::string{"\xC3\x28", 2},
         .valid = false,
         .errorCode = duct::ErrorCode::InvalidPath},
    };

    for (const auto& testCase : cases) {
        SCOPED_TRACE(testCase.name);
        auto result = duct::editor_project::ValidateProjectName(testCase.name);
        EXPECT_EQ(result.IsOk(), testCase.valid);
        if (!testCase.valid) {
            EXPECT_EQ(result.GetError().Code(), testCase.errorCode);
        }
    }
}

TEST(EditorProjectTemplate, UnicodeProjectNameUsesNativePathCodecForRootAndManifest) {
    auto temp = duct::tests::TempDir::Create("editor_project_unicode_name").Unwrap();
    const std::string projectName = "\xE9\xA1\xB9\xE7\x9B\xAE\xF0\x9F\x98\x80";
    auto nativeName = duct::io::PathFromUtf8(projectName);
    ASSERT_TRUE(nativeName.IsOk()) << nativeName.GetError().Message();
    auto nativeManifestName = duct::io::PathFromUtf8(projectName + ".ductproj");
    ASSERT_TRUE(nativeManifestName.IsOk()) << nativeManifestName.GetError().Message();

    auto created = CreateProjectFromTemplate(CreateProjectTemplateDesc{
        .projectName = projectName,
        .targetParentDir = temp.Path(),
    });

    ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
    EXPECT_EQ(created.Unwrap().projectRoot.filename(), nativeName.Unwrap());
    EXPECT_EQ(created.Unwrap().projectPath.filename(), nativeManifestName.Unwrap());
}

TEST(EditorProjectTemplate, EmptyProjectNameReturnsErr) {
    auto temp = duct::tests::TempDir::Create("editor_project_empty_name").Unwrap();
    CreateProjectTemplateDesc desc{
        .projectName = "",
        .targetParentDir = temp.Path(),
    };

    auto result = CreateProjectFromTemplate(desc);
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(EditorProjectTemplate, PathUnsafeProjectNameReturnsErr) {
    auto temp = duct::tests::TempDir::Create("editor_project_unsafe_name").Unwrap();
    CreateProjectTemplateDesc desc{
        .projectName = "Bad/Name",
        .targetParentDir = temp.Path(),
    };

    auto result = CreateProjectFromTemplate(desc);
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidPath);
}

TEST(EditorProjectTemplate, ReservedProjectNameReturnsErr) {
    auto temp = duct::tests::TempDir::Create("editor_project_reserved_name").Unwrap();
    CreateProjectTemplateDesc desc{
        .projectName = "CON",
        .targetParentDir = temp.Path(),
    };

    auto result = CreateProjectFromTemplate(desc);
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidPath);
}

TEST(EditorProjectTemplate, EmptyParentDirReturnsErr) {
    CreateProjectTemplateDesc desc{
        .projectName = "Test",
        .targetParentDir = "",
    };

    auto result = CreateProjectFromTemplate(desc);
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidPath);
}

TEST(EditorProjectTemplate, ExistingNonEmptyDirReturnsErr) {
    auto temp = duct::tests::TempDir::Create("editor_project_existing").Unwrap();
    const auto projectDir = temp.Path() / "ExistingProject";
    std::filesystem::create_directories(projectDir);
    // Write a file to make it non-empty.
    std::ofstream f(projectDir / "stale.txt");
    f << "stale";
    f.close();

    CreateProjectTemplateDesc desc{
        .projectName = "ExistingProject",
        .targetParentDir = temp.Path(),
    };

    auto result = CreateProjectFromTemplate(desc);
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::AlreadyExists);
}

[[nodiscard]] auto CountStagingDirectories(const std::filesystem::path& parent) -> std::size_t {
    std::size_t count = 0;
    for (const auto& entry : std::filesystem::directory_iterator(parent)) {
        if (entry.path().filename().string().starts_with(
                duct::editor_project::detail::kProjectTemplateStagingPrefix)) {
            ++count;
        }
    }
    return count;
}

TEST(EditorProjectTemplate, MissingParentReturnsErrWithoutCreatingDirectories) {
    auto temp = duct::tests::TempDir::Create("editor_project_missing_parent").Unwrap();
    const auto missingParent = temp.Path() / "missing";
    CreateProjectTemplateDesc desc{
        .projectName = "Test",
        .targetParentDir = missingParent,
    };

    auto result = CreateProjectFromTemplate(desc);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::FileNotFound);
    EXPECT_FALSE(std::filesystem::exists(missingParent));
}

TEST(EditorProjectTemplate, StrictPolicyRejectsExistingEmptyTargetWithoutWriting) {
    auto temp = duct::tests::TempDir::Create("editor_project_strict_existing_empty").Unwrap();
    const auto projectDir = temp.Path() / "ExistingEmpty";
    std::filesystem::create_directories(projectDir);
    CreateProjectTemplateDesc desc{
        .projectName = "ExistingEmpty",
        .targetParentDir = temp.Path(),
        .targetPolicy = CreateProjectTargetPolicy::RequireMissingTarget,
    };

    auto result = CreateProjectFromTemplate(desc);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::AlreadyExists);
    EXPECT_TRUE(std::filesystem::is_empty(projectDir));
}

TEST(EditorProjectTemplate, StrictFailuresRollbackOwnedStagingAndCanRetry) {
    constexpr std::array phases{
        CreateProjectTemplatePhase::DirectoryTree,
        CreateProjectTemplatePhase::SceneWrite,
        CreateProjectTemplatePhase::EngineConfigWrite,
        CreateProjectTemplatePhase::ManifestWrite,
        CreateProjectTemplatePhase::Verify,
        CreateProjectTemplatePhase::CommitRename,
    };

    auto temp = duct::tests::TempDir::Create("editor_project_transaction_failures").Unwrap();
    for (std::size_t index = 0; index < phases.size(); ++index) {
        const auto projectName = "RetryProject" + std::to_string(index);
        CreateProjectTemplateDesc desc{
            .projectName = projectName,
            .targetParentDir = temp.Path(),
            .targetPolicy = CreateProjectTargetPolicy::RequireMissingTarget,
        };
        const auto failPhase = phases[index];
        auto failed = duct::editor_project::detail::CreateProjectFromTemplateWithFaultInjection(
            desc, [failPhase](CreateProjectTemplatePhase phase) -> duct::Result<void> {
                if (phase == failPhase) {
                    return duct::Result<void>::Err(duct::ErrorCode::BackendFailure,
                                                   "injected project template failure",
                                                   duct::ErrorSubsystem::Editor);
                }
                return duct::Result<void>::Ok();
            });

        ASSERT_TRUE(failed.IsErr()) << projectName;
        EXPECT_FALSE(std::filesystem::exists(temp.Path() / projectName));
        EXPECT_EQ(CountStagingDirectories(temp.Path()), 0U);

        auto retried = CreateProjectFromTemplate(desc);
        ASSERT_TRUE(retried.IsOk()) << retried.GetError().Message();
        EXPECT_TRUE(std::filesystem::is_regular_file(retried.Unwrap().projectPath));
        EXPECT_EQ(CountStagingDirectories(temp.Path()), 0U);
    }
}

TEST(EditorProjectTemplate, CleanupFailureIsRelatedAndLeavesOwnedStagingDiagnostic) {
    auto temp = duct::tests::TempDir::Create("editor_project_cleanup_failure").Unwrap();
    CreateProjectTemplateDesc desc{
        .projectName = "CleanupFailure",
        .targetParentDir = temp.Path(),
        .targetPolicy = CreateProjectTargetPolicy::RequireMissingTarget,
    };
    auto result = duct::editor_project::detail::CreateProjectFromTemplateWithFaultInjection(
        desc, [](CreateProjectTemplatePhase phase) -> duct::Result<void> {
            if (phase == CreateProjectTemplatePhase::SceneWrite) {
                return duct::Result<void>::Err(duct::ErrorCode::BackendFailure,
                                               "injected scene failure",
                                               duct::ErrorSubsystem::Editor);
            }
            if (phase == CreateProjectTemplatePhase::Cleanup) {
                return duct::Result<void>::Err(duct::ErrorCode::PermissionDenied,
                                               "injected cleanup failure",
                                               duct::ErrorSubsystem::Editor);
            }
            return duct::Result<void>::Ok();
        });

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Message(), "injected scene failure");
    ASSERT_EQ(result.GetError().RelatedErrors().size(), 1U);
    EXPECT_EQ(result.GetError().RelatedErrors()[0].Message(), "injected cleanup failure");
    EXPECT_FALSE(std::filesystem::exists(temp.Path() / "CleanupFailure"));
    EXPECT_EQ(CountStagingDirectories(temp.Path()), 1U);
}

TEST(EditorProjectTemplate, StrictCommitRacePreservesCompetingTarget) {
    auto temp = duct::tests::TempDir::Create("editor_project_commit_race").Unwrap();
    const auto projectDir = temp.Path() / "CommitRace";
    CreateProjectTemplateDesc desc{
        .projectName = "CommitRace",
        .targetParentDir = temp.Path(),
        .targetPolicy = CreateProjectTargetPolicy::RequireMissingTarget,
    };
    auto result = duct::editor_project::detail::CreateProjectFromTemplateWithFaultInjection(
        desc, [&projectDir](CreateProjectTemplatePhase phase) -> duct::Result<void> {
            if (phase == CreateProjectTemplatePhase::CommitRename) {
                std::filesystem::create_directories(projectDir);
                std::ofstream(projectDir / "competing-owner.txt") << "keep";
            }
            return duct::Result<void>::Ok();
        });

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::AlreadyExists);
    EXPECT_TRUE(std::filesystem::is_regular_file(projectDir / "competing-owner.txt"));
    EXPECT_EQ(CountStagingDirectories(temp.Path()), 0U);
}

TEST(EditorProjectTemplate, LegacyExistingEmptyTargetRemainsCompatible) {
    auto temp = duct::tests::TempDir::Create("editor_project_legacy_existing_empty").Unwrap();
    const auto projectDir = temp.Path() / "LegacyEmpty";
    std::filesystem::create_directories(projectDir);
    CreateProjectTemplateDesc desc{
        .projectName = "LegacyEmpty",
        .targetParentDir = temp.Path(),
    };

    auto result = CreateProjectFromTemplate(desc);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_EQ(result.Unwrap().projectRoot, std::filesystem::weakly_canonical(projectDir));
}

TEST(EditorProjectTemplate, LegacyFailureKeepsCallerRootAndRemovesOwnedEntries) {
    auto temp = duct::tests::TempDir::Create("editor_project_legacy_rollback").Unwrap();
    const auto projectDir = temp.Path() / "LegacyRollback";
    std::filesystem::create_directories(projectDir);
    CreateProjectTemplateDesc desc{
        .projectName = "LegacyRollback",
        .targetParentDir = temp.Path(),
    };
    auto result = duct::editor_project::detail::CreateProjectFromTemplateWithFaultInjection(
        desc, [](CreateProjectTemplatePhase phase) -> duct::Result<void> {
            if (phase == CreateProjectTemplatePhase::ManifestWrite) {
                return duct::Result<void>::Err(duct::ErrorCode::BackendFailure,
                                               "injected legacy manifest failure",
                                               duct::ErrorSubsystem::Editor);
            }
            return duct::Result<void>::Ok();
        });

    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(std::filesystem::is_directory(projectDir));
    EXPECT_TRUE(std::filesystem::is_empty(projectDir));
}

TEST(EditorProjectTemplate, LegacyCleanupNeverDeletesUnrelatedCallerEntry) {
    auto temp = duct::tests::TempDir::Create("editor_project_legacy_unrelated").Unwrap();
    const auto projectDir = temp.Path() / "LegacyUnrelated";
    std::filesystem::create_directories(projectDir);
    CreateProjectTemplateDesc desc{
        .projectName = "LegacyUnrelated",
        .targetParentDir = temp.Path(),
    };
    auto result = duct::editor_project::detail::CreateProjectFromTemplateWithFaultInjection(
        desc, [&projectDir](CreateProjectTemplatePhase phase) -> duct::Result<void> {
            if (phase == CreateProjectTemplatePhase::ManifestWrite) {
                std::ofstream(projectDir / "caller-owned.txt") << "keep";
                return duct::Result<void>::Err(duct::ErrorCode::BackendFailure,
                                               "injected legacy manifest failure",
                                               duct::ErrorSubsystem::Editor);
            }
            return duct::Result<void>::Ok();
        });

    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(std::filesystem::is_regular_file(projectDir / "caller-owned.txt"));
    EXPECT_FALSE(std::filesystem::exists(projectDir / "Content"));
    EXPECT_FALSE(std::filesystem::exists(projectDir / "Config"));
    EXPECT_FALSE(std::filesystem::exists(projectDir / ".duct"));
}
