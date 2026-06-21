#include "engine/core/io/vfs.h"
#include "engine/rendering/scene_renderer/builtin_assets.h"
#include "engine/resource/resource_registry.h"
#include "engine/resource/resource_types/environment_resource.h"
#include "engine/resource/resource_types/material_resource.h"
#include "engine/resource/resource_types/mesh_resource.h"
#include "engine/resource/resource_types/texture_resource.h"

#include <gtest/gtest.h>
#include <memory>

#ifndef DUCT_ENGINE_RESOURCE_DIR
#define DUCT_ENGINE_RESOURCE_DIR "resources/engine"
#endif

class EngineBuiltinResourcesTest : public ::testing::Test {
  protected:
    void SetUp() override {
        duct::io::MountDesc mount;
        mount.virtualRoot = "/engine";
        mount.physicalRoot = DUCT_ENGINE_RESOURCE_DIR;
        mount.priority = 200;
        auto mountResult = vfs_.Mount(mount);
        EXPECT_TRUE(mountResult.IsOk()) << mountResult.GetMessage();
        registry_ = std::make_unique<duct::resource::ResourceRegistry>(vfs_);
    }

    duct::io::VFS vfs_{};
    std::unique_ptr<duct::resource::ResourceRegistry> registry_;
};

TEST_F(EngineBuiltinResourcesTest, PreviewSceneResourcesLoadFromEngineMount) {
    ASSERT_NE(registry_, nullptr);

    auto mesh =
        registry_->Load<duct::resource::MeshResource>(duct::scene_renderer::kPreviewMeshVfsPath);
    ASSERT_TRUE(mesh.IsOk()) << mesh.GetMessage();

    auto texture = registry_->Load<duct::resource::TextureResource>(
        duct::scene_renderer::kPreviewTextureVfsPath);
    ASSERT_TRUE(texture.IsOk()) << texture.GetMessage();

    auto material = registry_->Load<duct::resource::MaterialResource>(
        duct::scene_renderer::kPreviewMaterialVfsPath);
    ASSERT_TRUE(material.IsOk()) << material.GetMessage();

    auto materialResource = registry_->Get(material.Unwrap());
    ASSERT_TRUE(materialResource.IsOk()) << materialResource.GetMessage();
    EXPECT_TRUE(materialResource.Unwrap().get().GetAlbedoMap().assetId ==
                duct::scene_renderer::kPreviewTextureAssetId);
}

TEST_F(EngineBuiltinResourcesTest, DefaultEnvironmentLoadsFromEngineMount) {
    ASSERT_NE(registry_, nullptr);

    auto environment = registry_->Load<duct::resource::EnvironmentResource>(
        duct::scene_renderer::kDefaultEnvironmentVfsPath);
    ASSERT_TRUE(environment.IsOk()) << environment.GetMessage();

    auto environmentResource = registry_->Get(environment.Unwrap());
    ASSERT_TRUE(environmentResource.IsOk()) << environmentResource.GetMessage();
    EXPECT_GT(environmentResource.Unwrap().get().GetPrefilterMipLevels(), 1U);
}

TEST_F(EngineBuiltinResourcesTest, BrdfLutLoadsFromEngineMount) {
    ASSERT_NE(registry_, nullptr);

    auto texture =
        registry_->Load<duct::resource::TextureResource>(duct::scene_renderer::kBrdfLutVfsPath);
    ASSERT_TRUE(texture.IsOk()) << texture.GetMessage();

    auto textureResource = registry_->Get(texture.Unwrap());
    ASSERT_TRUE(textureResource.IsOk()) << textureResource.GetMessage();
    const auto& brdfLut = textureResource.Unwrap().get();
    EXPECT_EQ(brdfLut.GetWidth(), 256U);
    EXPECT_EQ(brdfLut.GetHeight(), 256U);
    EXPECT_EQ(brdfLut.GetFormat(), duct::resource::TextureFormat::R16G16_SFloat);
    EXPECT_EQ(brdfLut.GetBytesPerPixel(), 4U);
    EXPECT_EQ(brdfLut.GetByteSize(), 256U * 256U * 4U);
}
