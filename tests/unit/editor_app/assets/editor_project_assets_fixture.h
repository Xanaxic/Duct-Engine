#pragma once

#include "editor-app/app/product/editor_project_assets.h"
#include "engine/core/config/project_config.h"
#include "engine/core/io/atomic_file.h"
#include "engine/core/io/vfs.h"
#include "engine/jobs/job_system.h"
#include "engine/resource/asset_registry.h"
#include "tests/shared/temp_dir.h"
#include <array>
#include <cstddef>
#include <cstring>
#include <filesystem>
#include <gtest/gtest.h>
#include <optional>

namespace duct::editor::project_assets_test {

class EditorProjectAssetsTest : public testing::Test {
  protected:
    void SetUp() override {
        auto created = tests::TempDir::Create("editor_project_assets");
        ASSERT_TRUE(created.IsOk());
        directory.emplace(std::move(created).Unwrap());
        project.id = core::GenerateProjectIdV4();
        project.projectRoot = directory->Path();
        project.contentRoot = directory->Subpath("Content");
        ASSERT_TRUE(std::filesystem::create_directory(project.contentRoot));
        ASSERT_TRUE(jobs.Initialize({.singleThread = true}).IsOk());
    }
    void TearDown() override {
        assets.Close();
        auto shutdown = jobs.Shutdown();
        ASSERT_TRUE(shutdown.IsOk()) << shutdown.GetError().Message();
    }
    void Complete(bool expectFailure = false) {
        auto pumped = jobs.PumpMainThreadJobs();
        ASSERT_TRUE(pumped.IsOk()) << pumped.GetError().Message();
        auto completed = assets.Poll();
        if (expectFailure) {
            ASSERT_TRUE(completed.IsErr());
        } else {
            ASSERT_TRUE(completed.IsOk()) << completed.GetError().Message();
        }
        ASSERT_FALSE(assets.IsScanning());
    }
    void WriteMeshSource(const std::filesystem::path& contentFolder = {}) {
        const auto sourceDirectory = project.contentRoot / contentFolder;
        if (!contentFolder.empty()) {
            ASSERT_TRUE(std::filesystem::create_directories(sourceDirectory));
        }
        const auto source = sourceDirectory / "mesh.gltf";
        ASSERT_TRUE(
            io::WriteTextFileAtomic(
                source,
                R"({"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0]}],"nodes":[{"mesh":0}],
                "meshes":[{"primitives":[{"attributes":{"POSITION":0},"indices":1,"material":0}]}],
                "buffers":[{"uri":"mesh.bin","byteLength":48}],
                "bufferViews":[{"buffer":0,"byteOffset":0,"byteLength":36},{"buffer":0,"byteOffset":36,"byteLength":12}],
                "accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3"},
                             {"bufferView":1,"componentType":5125,"count":3,"type":"SCALAR"}],
                "materials":[{"name":"Surface"}]})")
                .IsOk());
        std::array<std::byte, 48> bytes{};
        const float one = 1.0F;
        std::memcpy(bytes.data() + 12, &one, 4);
        std::memcpy(bytes.data() + 32, &one, 4);
        bytes[40] = std::byte{1};
        bytes[44] = std::byte{2};
        ASSERT_TRUE(io::WriteBinaryFileAtomic(sourceDirectory / "mesh.bin", bytes).IsOk());
    }
    void WriteTwoMaterialMeshSource() {
        const auto source = project.contentRoot / "two_material.gltf";
        ASSERT_TRUE(
            io::WriteTextFileAtomic(
                source,
                R"({"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0]}],"nodes":[{"mesh":0}],
                "meshes":[{"primitives":[{"attributes":{"POSITION":0},"indices":1,"material":0},{"attributes":{"POSITION":0},"indices":1,"material":1}]}],
                "buffers":[{"uri":"two_material.bin","byteLength":48}],
                "bufferViews":[{"buffer":0,"byteOffset":0,"byteLength":36},{"buffer":0,"byteOffset":36,"byteLength":12}],
                "accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3"},
                             {"bufferView":1,"componentType":5125,"count":3,"type":"SCALAR"}],
                "materials":[{"name":"First"},{"name":"Second"}]})")
                .IsOk());
        std::array<std::byte, 48> bytes{};
        const float one = 1.0F;
        std::memcpy(bytes.data() + 12, &one, 4);
        std::memcpy(bytes.data() + 32, &one, 4);
        bytes[40] = std::byte{1};
        bytes[44] = std::byte{2};
        ASSERT_TRUE(
            io::WriteBinaryFileAtomic(project.contentRoot / "two_material.bin", bytes).IsOk());
    }
    std::optional<tests::TempDir> directory;
    config::Project project;
    jobs::JobSystem jobs;
    io::VFS vfs;
    resource::AssetRegistry registry;
    ProjectAssets assets;
};

} // namespace duct::editor::project_assets_test
