// Unit test: CPU-only loading path for .ductmesh files through VFS + ResourceRegistry,
// followed by ValidateMeshForUpload. No GPU device required.

#include "engine/core/io/vfs.h"
#include "engine/core/math/geometry.h"
#include "engine/rendering/gpu_upload/mesh_upload.h"
#include "engine/resource/resource_registry.h"
#include "engine/resource/resource_types/mesh_resource.h"

#include <cassert>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <utility>
#include <vector>

#ifdef _WIN32
#include <process.h>
#else
#include <unistd.h>
#endif

namespace {

auto GetProcessIdForTempDir() -> int {
#ifdef _WIN32
    return _getpid();
#else
    return getpid();
#endif
}

auto CreateTempDir() -> std::filesystem::path {
    static std::uint32_t counter = 0;
    auto dir = std::filesystem::temp_directory_path() /
               ("duct_test_ductmesh_load_" + std::to_string(GetProcessIdForTempDir()) + "_" +
                std::to_string(counter++));
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    std::filesystem::create_directories(dir);
    return dir;
}

void RemoveTempDir(const std::filesystem::path& dir) {
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
}

void WriteBinaryFile(const std::filesystem::path& path,
                     const std::vector<std::byte>& bytes) {
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    assert(file);
    file.write(reinterpret_cast<const char*>(bytes.data()),
               static_cast<std::streamsize>(bytes.size()));
    assert(file.good());
}

void SetupVFS(duct::io::VFS& vfs, const std::filesystem::path& tempDir) {
    duct::io::MountDesc mount;
    mount.virtualRoot = "/test/";
    mount.physicalRoot = tempDir;
    auto result = vfs.Mount(mount);
    assert(result.IsOk());
}

// Helper: construct a mesh with a single submesh covering all indices.
auto MakeMeshWithSubmesh() -> duct::resource::MeshResource {
    std::vector<duct::resource::StaticMeshVertex> vertices = {
        {{-0.5f, -0.5f, 0.0f}, {0.0f, 0.0f, 1.0f}, {0.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 1.0f}},
        {{0.5f, -0.5f, 0.0f}, {0.0f, 0.0f, 1.0f}, {1.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 1.0f}},
        {{0.0f, 0.5f, 0.0f}, {0.0f, 0.0f, 1.0f}, {0.5f, 1.0f}, {1.0f, 0.0f, 0.0f, 1.0f}},
    };
    std::vector<std::uint32_t> indices = {0, 1, 2};
    std::vector<duct::resource::MeshResource::SubMesh> subMeshes = {
        {0, 3, 0} // indexOffset=0, indexCount=3, materialSlot=0
    };
    return duct::resource::MeshResource(std::move(vertices), std::move(indices),
                                        std::move(subMeshes));
}

// Test A1: Construct mesh with submesh → WriteMeshToBytes → write to temp file →
// VFS mount → ResourceRegistry::Load<MeshResource> →
// ValidateMeshForUpload → assert all checks pass.
void TestLoadFromVfsThenValidateForUpload() {
    auto tempDir = CreateTempDir();

    // 1. Construct mesh with explicit single submesh.
    auto mesh = MakeMeshWithSubmesh();

    // 2. WriteMeshToBytes → write to temp file.
    auto writeResult = duct::resource::WriteMeshToBytes(mesh);
    assert(writeResult.IsOk());
    auto bytes = std::move(writeResult).Unwrap();
    WriteBinaryFile(tempDir / "mesh.ductmesh", bytes);

    // 3. Create VFS, mount temp dir.
    duct::io::VFS vfs;
    SetupVFS(vfs, tempDir);

    // 4. ResourceRegistry::Load<MeshResource>
    duct::resource::ResourceRegistry registry(vfs);
    auto loadResult = registry.Load<duct::resource::MeshResource>("/test/mesh.ductmesh");
    assert(loadResult.IsOk());
    auto handle = std::move(loadResult).Unwrap();

    auto getResult = registry.Get<duct::resource::MeshResource>(handle);
    assert(getResult.IsOk());
    auto& loadedMesh = std::move(getResult).Unwrap().get();

    // 5. ValidateMeshForUpload(loadedMesh)
    auto validateResult = duct::gpu_upload::ValidateMeshForUpload(loadedMesh);
    assert(validateResult.IsOk());

    // 6. Assert: vertexCount>0, indexCount>0, submeshCount>0
    assert(loadedMesh.GetVertexCount() > 0);
    assert(loadedMesh.GetIndexCount() > 0);
    assert(loadedMesh.GetSubMeshes().size() > 0);

    // AABB should be valid (min <= max)
    const auto& bb = loadedMesh.GetBoundingBox();
    assert(bb.min.x <= bb.max.x);
    assert(bb.min.y <= bb.max.y);
    assert(bb.min.z <= bb.max.z);

    RemoveTempDir(tempDir);
}

} // namespace

int main() {
    TestLoadFromVfsThenValidateForUpload();
    return 0;
}
