#include "engine/core/identity/asset_id.h"
#include "engine/resource/resource_ref.h"

#include <gtest/gtest.h>
#include <type_traits>

namespace duct::resource {
class MeshResource;
class MaterialResource;
} // namespace duct::resource

TEST(ResourceRef, ResourceRefDefault) {
    duct::resource::ResourceRef<duct::resource::MeshResource> ref;
    EXPECT_TRUE(ref.IsNull());
    EXPECT_TRUE(ref.assetId.IsNull());
    EXPECT_TRUE(ref.GetCachedHandle().IsNull());
}

TEST(ResourceRef, ResourceRefNull) {
    auto null = duct::resource::ResourceRef<duct::resource::MeshResource>::Null();
    EXPECT_TRUE(null.IsNull());
}

TEST(ResourceRef, ResourceRefEqualityOnlyComparesAssetId) {
    duct::resource::ResourceRef<duct::resource::MeshResource> a;
    a.assetId = duct::core::AssetId{1, 2};

    duct::resource::ResourceRef<duct::resource::MeshResource> b;
    b.assetId = duct::core::AssetId{1, 2};
    b.CacheHandle({42, 1}); // different cache

    duct::resource::ResourceRef<duct::resource::MeshResource> c;
    c.assetId = duct::core::AssetId{3, 4};

    EXPECT_TRUE(a == b);    // same AssetId
    EXPECT_TRUE(!(a == c)); // different AssetId
    EXPECT_TRUE(!(a == duct::resource::ResourceRef<duct::resource::MeshResource>::Null()));
}

TEST(ResourceRef, ResourceRefCacheHandle) {
    duct::resource::ResourceRef<duct::resource::MeshResource> ref;
    duct::resource::ResourceHandle<duct::resource::MeshResource> h;
    h.index = 5;
    h.generation = 3;

    ref.CacheHandle(h);
    auto cached = ref.GetCachedHandle();
    EXPECT_TRUE(cached.index == 5);
    EXPECT_TRUE(cached.generation == 3);
}

TEST(ResourceRef, ResourceRefInvalidateCache) {
    duct::resource::ResourceRef<duct::resource::MeshResource> ref;
    ref.CacheHandle({10, 2});
    EXPECT_TRUE(!ref.GetCachedHandle().IsNull());

    ref.InvalidateCache();
    EXPECT_TRUE(ref.GetCachedHandle().IsNull());
}

TEST(ResourceRef, ResourceRefSerializableLayout) {
    static_assert(duct::resource::kResourceRefSerializableLayout<duct::resource::MeshResource>,
                  "ResourceRef layout must be serializable");
    static_assert(duct::resource::kResourceRefSerializableLayout<duct::resource::MaterialResource>,
                  "ResourceRef layout must be serializable");
}
