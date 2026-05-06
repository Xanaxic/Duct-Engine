#include "engine/core/io/vfs.h"
#include "engine/resource/resource_registry.h"
#include "engine/resource/resource_traits.h"
#include "engine/resource/resource_types/material_resource.h"

#include <cassert>
#include <cmath>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <vector>

namespace {

auto MakeMaterial() -> duct::resource::MaterialResource {
    duct::resource::MaterialTextureSlots slots;
    slots.albedoMap.assetId = {12U, 34U};
    return duct::resource::MaterialResource({0.25F, 0.5F, 0.75F, 1.0F}, 0.0F, 0.5F, 1.0F,
                                            {0.0F, 0.0F, 0.0F}, slots);
}

void WriteFile(const std::filesystem::path& path, std::span<const std::byte> bytes) {
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    file.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
}

void TestRoundtrip() {
    auto bytes = duct::resource::WriteMaterialToBytes(MakeMaterial()).Unwrap();
    assert(bytes.size() == 64);
    auto loadResult = duct::resource::ResourceTraits<duct::resource::MaterialResource>::LoadFromBytes(bytes);
    assert(loadResult.IsOk());
    const auto& material = loadResult.Unwrap();
    assert(material.GetAlbedoFactor().x == 0.25F);
    assert(material.GetAlbedoFactor().y == 0.5F);
    assert(material.GetAlbedoFactor().z == 0.75F);
    assert(material.GetAlbedoFactor().w == 1.0F);
    assert(material.GetAlbedoMap().assetId.hi == 12U);
    assert(material.GetAlbedoMap().assetId.lo == 34U);
    assert(material.GetMetallicFactor() == 0.0F);
    assert(material.GetRoughnessFactor() == 0.5F);
    assert(material.GetNormalScale() == 1.0F);
}

void TestValidation() {
    auto bytes = duct::resource::WriteMaterialToBytes(MakeMaterial()).Unwrap();
    auto bad = bytes;
    bad[0] = std::byte{0};
    assert(duct::resource::ResourceTraits<duct::resource::MaterialResource>::LoadFromBytes(bad).IsErr());

    bad = bytes;
    bad[4] = std::byte{99};
    assert(duct::resource::ResourceTraits<duct::resource::MaterialResource>::LoadFromBytes(bad).IsErr());

    bad = bytes;
    bad[8] = std::byte{1};
    assert(duct::resource::ResourceTraits<duct::resource::MaterialResource>::LoadFromBytes(bad).IsErr());

    bad = bytes;
    bad[12] = std::byte{1};
    assert(duct::resource::ResourceTraits<duct::resource::MaterialResource>::LoadFromBytes(bad).IsErr());

    bad = bytes;
    bad.resize(63);
    assert(duct::resource::ResourceTraits<duct::resource::MaterialResource>::LoadFromBytes(bad).IsErr());

    auto nanMaterial = duct::resource::MaterialResource({NAN, 1.0F, 1.0F, 1.0F}, 0.0F, 0.5F);
    assert(duct::resource::WriteMaterialToBytes(nanMaterial).IsErr());
}

void TestResourceRegistryLoad() {
    auto dir = std::filesystem::temp_directory_path() / "duct_material_resource_format";
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    std::filesystem::create_directories(dir);
    auto bytes = duct::resource::WriteMaterialToBytes(MakeMaterial()).Unwrap();
    WriteFile(dir / "mat.ductmaterial", bytes);

    duct::io::VFS vfs;
    duct::io::MountDesc mount;
    mount.virtualRoot = "/assets/";
    mount.physicalRoot = dir;
    assert(vfs.Mount(mount).IsOk());

    duct::resource::ResourceRegistry registry(vfs);
    auto loadResult = registry.Load<duct::resource::MaterialResource>("/assets/mat.ductmaterial");
    assert(loadResult.IsOk());

    std::filesystem::remove_all(dir, ec);
}

} // namespace

int main() {
    TestRoundtrip();
    TestValidation();
    TestResourceRegistryLoad();
    return 0;
}
