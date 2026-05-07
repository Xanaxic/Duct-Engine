#include "engine/resource/asset_registry.h"

#include <cassert>
#include <string>

static void TestRegisterValid() {
    duct::resource::AssetRegistry registry;
    auto result =
        registry.RegisterAsset(duct::core::AssetId{1, 2}, "/textures/test.png", 0x12345678);
    assert(result.IsOk());
    assert(registry.IsRegistered(duct::core::AssetId{1, 2}));
    assert(registry.GetEntryCount() == 1);
}

static void TestRegisterDuplicate() {
    duct::resource::AssetRegistry registry;
    assert(registry.RegisterAsset(duct::core::AssetId{1, 2}, "/a.png", 0x10).IsOk());
    auto result = registry.RegisterAsset(duct::core::AssetId{1, 2}, "/a.png", 0x10);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::AlreadyExists);
}

static void TestRegisterDuplicatePathDifferentAssetId() {
    duct::resource::AssetRegistry registry;
    assert(registry.RegisterAsset(duct::core::AssetId{1, 2}, "/a.png", 0x10).IsOk());
    auto result = registry.RegisterAsset(duct::core::AssetId{3, 4}, "/a.png", 0x10);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::AlreadyExists);
}

static void TestRegisterNullAssetId() {
    duct::resource::AssetRegistry registry;
    auto result = registry.RegisterAsset(duct::core::AssetId::Null(), "/path", 0x10);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

static void TestRegisterEmptyPath() {
    duct::resource::AssetRegistry registry;
    auto result = registry.RegisterAsset(duct::core::AssetId{1, 2}, "", 0x10);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidPath);
}

static void TestRegisterZeroTypeHash() {
    duct::resource::AssetRegistry registry;
    auto result = registry.RegisterAsset(duct::core::AssetId{1, 2}, "/path", 0);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

static void TestGetPath() {
    duct::resource::AssetRegistry registry;
    assert(registry.RegisterAsset(duct::core::AssetId{5, 6}, "/textures/foo.png", 0x20).IsOk());

    auto pathRes = registry.GetPath(duct::core::AssetId{5, 6});
    assert(pathRes.IsOk());
    assert(pathRes.Unwrap() == "/textures/foo.png");
}

static void TestGetPathMissing() {
    duct::resource::AssetRegistry registry;
    auto result = registry.GetPath(duct::core::AssetId{99, 99});
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::AssetNotFound);
}

static void TestGetPathNullAssetId() {
    duct::resource::AssetRegistry registry;
    auto result = registry.GetPath(duct::core::AssetId::Null());
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

static void TestGetAssetIdForPath() {
    duct::resource::AssetRegistry registry;
    const duct::core::AssetId assetId{5, 6};
    assert(registry.RegisterAsset(assetId, "/textures/foo.png", 0x20).IsOk());

    auto idResult = registry.GetAssetIdForPath("/textures/foo.png");
    assert(idResult.IsOk());
    assert(idResult.Unwrap() == assetId);
}

static void TestGetAssetIdForPathMissing() {
    duct::resource::AssetRegistry registry;
    auto result = registry.GetAssetIdForPath("/missing.png");
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::AssetNotFound);
}

static void TestGetAssetIdForPathEmptyPath() {
    duct::resource::AssetRegistry registry;
    auto result = registry.GetAssetIdForPath("");
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidPath);
}

static void TestUnregister() {
    duct::resource::AssetRegistry registry;
    assert(registry.RegisterAsset(duct::core::AssetId{1, 2}, "/path", 0x10).IsOk());
    assert(registry.GetEntryCount() == 1);

    auto result = registry.Unregister(duct::core::AssetId{1, 2});
    assert(result.IsOk());
    assert(registry.GetEntryCount() == 0);
    assert(!registry.IsRegistered(duct::core::AssetId{1, 2}));
    assert(registry.GetAssetIdForPath("/path").GetError() == duct::ErrorCode::AssetNotFound);
}

static void TestUnregisterMissing() {
    duct::resource::AssetRegistry registry;
    auto result = registry.Unregister(duct::core::AssetId{99, 99});
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::AssetNotFound);
}

static void TestGetRegisteredTypeHash() {
    duct::resource::AssetRegistry registry;
    assert(
        registry.RegisterAsset(duct::core::AssetId{5, 6}, "/textures/foo.png", 0xBEEFCAFE).IsOk());
    auto result = registry.GetRegisteredTypeHash(duct::core::AssetId{5, 6});
    assert(result.IsOk());
    assert(result.Unwrap() == 0xBEEFCAFE);
}

static void TestGetRegisteredTypeHashNullAssetId() {
    duct::resource::AssetRegistry registry;
    auto result = registry.GetRegisteredTypeHash(duct::core::AssetId::Null());
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

static void TestGetRegisteredTypeHashMissing() {
    duct::resource::AssetRegistry registry;
    auto result = registry.GetRegisteredTypeHash(duct::core::AssetId{99, 99});
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::AssetNotFound);
}

static void TestUnregisterNullAssetId() {
    duct::resource::AssetRegistry registry;
    auto result = registry.Unregister(duct::core::AssetId::Null());
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

int main() {
    TestRegisterValid();
    TestRegisterDuplicate();
    TestRegisterDuplicatePathDifferentAssetId();
    TestRegisterNullAssetId();
    TestRegisterEmptyPath();
    TestRegisterZeroTypeHash();
    TestGetPath();
    TestGetPathMissing();
    TestGetPathNullAssetId();
    TestGetAssetIdForPath();
    TestGetAssetIdForPathMissing();
    TestGetAssetIdForPathEmptyPath();
    TestGetRegisteredTypeHash();
    TestGetRegisteredTypeHashNullAssetId();
    TestGetRegisteredTypeHashMissing();
    TestUnregister();
    TestUnregisterMissing();
    TestUnregisterNullAssetId();
    return 0;
}
