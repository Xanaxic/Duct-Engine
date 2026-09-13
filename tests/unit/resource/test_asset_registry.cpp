#include "engine/resource/asset_registry.h"

#include <gtest/gtest.h>
#include <string>

TEST(AssetRegistry, RegisterValid) {
    duct::resource::AssetRegistry registry;
    auto result =
        registry.RegisterAsset(duct::core::AssetId{1, 2}, "/textures/test.png", 0x12345678);
    EXPECT_TRUE(result.IsOk());
    EXPECT_TRUE(registry.IsRegistered(duct::core::AssetId{1, 2}));
    EXPECT_TRUE(registry.GetEntryCount() == 1);
}

TEST(AssetRegistry, RegisterDuplicate) {
    duct::resource::AssetRegistry registry;
    EXPECT_TRUE(registry.RegisterAsset(duct::core::AssetId{1, 2}, "/a.png", 0x10).IsOk());
    auto result = registry.RegisterAsset(duct::core::AssetId{1, 2}, "/a.png", 0x10);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::AlreadyExists);
}

TEST(AssetRegistry, RegisterDuplicatePathDifferentAssetId) {
    duct::resource::AssetRegistry registry;
    EXPECT_TRUE(registry.RegisterAsset(duct::core::AssetId{1, 2}, "/a.png", 0x10).IsOk());
    auto result = registry.RegisterAsset(duct::core::AssetId{3, 4}, "/a.png", 0x10);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::AlreadyExists);
}

TEST(AssetRegistry, RegisterNullAssetId) {
    duct::resource::AssetRegistry registry;
    auto result = registry.RegisterAsset(duct::core::AssetId::Null(), "/path", 0x10);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

TEST(AssetRegistry, RegisterEmptyPath) {
    duct::resource::AssetRegistry registry;
    auto result = registry.RegisterAsset(duct::core::AssetId{1, 2}, "", 0x10);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidPath);
}

TEST(AssetRegistry, RegisterZeroTypeHash) {
    duct::resource::AssetRegistry registry;
    auto result = registry.RegisterAsset(duct::core::AssetId{1, 2}, "/path", 0);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

TEST(AssetRegistry, GetPath) {
    duct::resource::AssetRegistry registry;
    EXPECT_TRUE(
        registry.RegisterAsset(duct::core::AssetId{5, 6}, "/textures/foo.png", 0x20).IsOk());

    auto pathRes = registry.GetPath(duct::core::AssetId{5, 6});
    ASSERT_TRUE(pathRes.IsOk());
    EXPECT_TRUE(pathRes.Unwrap() == "/textures/foo.png");
}

TEST(AssetRegistry, GetPathMissing) {
    duct::resource::AssetRegistry registry;
    auto result = registry.GetPath(duct::core::AssetId{99, 99});
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::AssetNotFound);
}

TEST(AssetRegistry, GetPathNullAssetId) {
    duct::resource::AssetRegistry registry;
    auto result = registry.GetPath(duct::core::AssetId::Null());
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

TEST(AssetRegistry, GetAssetIdForPath) {
    duct::resource::AssetRegistry registry;
    const duct::core::AssetId assetId{5, 6};
    EXPECT_TRUE(registry.RegisterAsset(assetId, "/textures/foo.png", 0x20).IsOk());

    auto idResult = registry.GetAssetIdForPath("/textures/foo.png");
    ASSERT_TRUE(idResult.IsOk());
    EXPECT_TRUE(idResult.Unwrap() == assetId);
}

TEST(AssetRegistry, GetAssetIdForPathMissing) {
    duct::resource::AssetRegistry registry;
    auto result = registry.GetAssetIdForPath("/missing.png");
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::AssetNotFound);
}

TEST(AssetRegistry, GetAssetIdForPathEmptyPath) {
    duct::resource::AssetRegistry registry;
    auto result = registry.GetAssetIdForPath("");
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidPath);
}

TEST(AssetRegistry, Unregister) {
    duct::resource::AssetRegistry registry;
    EXPECT_TRUE(registry.RegisterAsset(duct::core::AssetId{1, 2}, "/path", 0x10).IsOk());
    EXPECT_TRUE(registry.GetEntryCount() == 1);

    auto result = registry.Unregister(duct::core::AssetId{1, 2});
    EXPECT_TRUE(result.IsOk());
    EXPECT_TRUE(registry.GetEntryCount() == 0);
    EXPECT_TRUE(!registry.IsRegistered(duct::core::AssetId{1, 2}));
    EXPECT_TRUE(registry.GetAssetIdForPath("/path").GetError().Code() ==
                duct::ErrorCode::AssetNotFound);
}

TEST(AssetRegistry, UnregisterMissing) {
    duct::resource::AssetRegistry registry;
    auto result = registry.Unregister(duct::core::AssetId{99, 99});
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::AssetNotFound);
}

TEST(AssetRegistry, GetRegisteredTypeHash) {
    duct::resource::AssetRegistry registry;
    EXPECT_TRUE(
        registry.RegisterAsset(duct::core::AssetId{5, 6}, "/textures/foo.png", 0xBEEFCAFE).IsOk());
    auto result = registry.GetRegisteredTypeHash(duct::core::AssetId{5, 6});
    ASSERT_TRUE(result.IsOk());
    EXPECT_TRUE(result.Unwrap() == 0xBEEFCAFE);
}

TEST(AssetRegistry, GetRegisteredTypeHashNullAssetId) {
    duct::resource::AssetRegistry registry;
    auto result = registry.GetRegisteredTypeHash(duct::core::AssetId::Null());
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

TEST(AssetRegistry, GetRegisteredTypeHashMissing) {
    duct::resource::AssetRegistry registry;
    auto result = registry.GetRegisteredTypeHash(duct::core::AssetId{99, 99});
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::AssetNotFound);
}

TEST(AssetRegistry, UnregisterNullAssetId) {
    duct::resource::AssetRegistry registry;
    auto result = registry.Unregister(duct::core::AssetId::Null());
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}
