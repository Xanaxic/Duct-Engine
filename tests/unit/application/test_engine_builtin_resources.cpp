#include "engine/application/engine_resources.h"
#include "engine/core/io/vfs.h"
#include "engine/rendering/scene_renderer/builtin_assets.h"
#include "engine/resource/asset_registry.h"
#include "engine/resource/resource_registry.h"
#include "engine/resource/resource_traits.h"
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
        auto mountResult = duct::app::MountEngineResourcesAndRegisterBuiltinAssets(
            assetRegistry_, vfs_, DUCT_ENGINE_RESOURCE_DIR);
        EXPECT_TRUE(mountResult.IsOk()) << mountResult.GetError().Message();
        registry_ = std::make_unique<duct::resource::ResourceRegistry>(vfs_);
    }

    duct::io::VFS vfs_{};
    duct::resource::AssetRegistry assetRegistry_{};
    std::unique_ptr<duct::resource::ResourceRegistry> registry_;
};

TEST_F(EngineBuiltinResourcesTest, PreviewSceneResourcesLoadFromEngineMount) {
    ASSERT_NE(registry_, nullptr);

    auto mesh =
        registry_->Load<duct::resource::MeshResource>(duct::scene_renderer::kPreviewMeshVfsPath);
    ASSERT_TRUE(mesh.IsOk()) << mesh.GetError().Message();

    auto texture = registry_->Load<duct::resource::TextureResource>(
        duct::scene_renderer::kPreviewTextureVfsPath);
    ASSERT_TRUE(texture.IsOk()) << texture.GetError().Message();

    auto material = registry_->Load<duct::resource::MaterialResource>(
        duct::scene_renderer::kPreviewMaterialVfsPath);
    ASSERT_TRUE(material.IsOk()) << material.GetError().Message();

    auto materialResource = registry_->Get(material.Unwrap());
    ASSERT_TRUE(materialResource.IsOk()) << materialResource.GetError().Message();
    EXPECT_TRUE(materialResource.Unwrap().get().GetAlbedoMap().assetId ==
                duct::scene_renderer::kPreviewTextureAssetId);

    auto registeredTexturePath =
        assetRegistry_.GetPath(duct::scene_renderer::kPreviewTextureAssetId);
    ASSERT_TRUE(registeredTexturePath.IsOk()) << registeredTexturePath.GetError().Message();
    EXPECT_TRUE(registeredTexturePath.Unwrap() == duct::scene_renderer::kPreviewTextureVfsPath);
}

TEST_F(EngineBuiltinResourcesTest, DefaultEnvironmentLoadsFromEngineMount) {
    ASSERT_NE(registry_, nullptr);

    auto environment = registry_->Load<duct::resource::EnvironmentResource>(
        duct::scene_renderer::kDefaultEnvironmentVfsPath);
    ASSERT_TRUE(environment.IsOk()) << environment.GetError().Message();

    auto environmentResource = registry_->Get(environment.Unwrap());
    ASSERT_TRUE(environmentResource.IsOk()) << environmentResource.GetError().Message();
    EXPECT_GT(environmentResource.Unwrap().get().GetPrefilterMipLevels(), 1U);
}

TEST_F(EngineBuiltinResourcesTest, EditorBoxResourcesLoadFromEngineMount) {
    ASSERT_NE(registry_, nullptr);

    auto mesh =
        registry_->Load<duct::resource::MeshResource>(duct::scene_renderer::kEditorBoxMeshVfsPath);
    ASSERT_TRUE(mesh.IsOk()) << mesh.GetError().Message();

    auto material = registry_->Load<duct::resource::MaterialResource>(
        duct::scene_renderer::kEditorBoxMaterialVfsPath);
    ASSERT_TRUE(material.IsOk()) << material.GetError().Message();

    auto materialResource = registry_->Get(material.Unwrap());
    ASSERT_TRUE(materialResource.IsOk()) << materialResource.GetError().Message();
    EXPECT_TRUE(materialResource.Unwrap().get().GetAlbedoMap().assetId.IsNull());
    EXPECT_NE(materialResource.Unwrap().get().GetAlbedoMap().assetId,
              duct::scene_renderer::kPreviewTextureAssetId);

    auto registeredMeshPath = assetRegistry_.GetPath(duct::scene_renderer::kEditorBoxMeshAssetId);
    ASSERT_TRUE(registeredMeshPath.IsOk()) << registeredMeshPath.GetError().Message();
    EXPECT_EQ(registeredMeshPath.Unwrap(), duct::scene_renderer::kEditorBoxMeshVfsPath);

    auto registeredMaterialPath =
        assetRegistry_.GetPath(duct::scene_renderer::kEditorBoxMaterialAssetId);
    ASSERT_TRUE(registeredMaterialPath.IsOk()) << registeredMaterialPath.GetError().Message();
    EXPECT_EQ(registeredMaterialPath.Unwrap(), duct::scene_renderer::kEditorBoxMaterialVfsPath);
}

TEST_F(EngineBuiltinResourcesTest, BrdfLutLoadsFromEngineMount) {
    ASSERT_NE(registry_, nullptr);

    auto texture =
        registry_->Load<duct::resource::TextureResource>(duct::scene_renderer::kBrdfLutVfsPath);
    ASSERT_TRUE(texture.IsOk()) << texture.GetError().Message();

    auto textureResource = registry_->Get(texture.Unwrap());
    ASSERT_TRUE(textureResource.IsOk()) << textureResource.GetError().Message();
    const auto& brdfLut = textureResource.Unwrap().get();
    EXPECT_EQ(brdfLut.GetWidth(), 256U);
    EXPECT_EQ(brdfLut.GetHeight(), 256U);
    EXPECT_EQ(brdfLut.GetFormat(), duct::resource::TextureFormat::R16G16_SFloat);
    EXPECT_EQ(brdfLut.GetBytesPerPixel(), 4U);
    EXPECT_EQ(brdfLut.GetByteSize(), 256U * 256U * 4U);

    auto registeredType =
        assetRegistry_.GetRegisteredTypeHash(duct::scene_renderer::kBrdfLutAssetId);
    ASSERT_TRUE(registeredType.IsOk()) << registeredType.GetError().Message();
    EXPECT_EQ(registeredType.Unwrap(),
              duct::resource::ResourceTraits<duct::resource::TextureResource>::GetTypeHash());
}
