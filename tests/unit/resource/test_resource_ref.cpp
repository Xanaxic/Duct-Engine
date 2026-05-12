#include "engine/core/identity/asset_id.h"
#include "engine/resource/resource_ref.h"

#include <cassert>
#include <type_traits>

namespace duct::resource {
class MeshResource;
class MaterialResource;
} // namespace duct::resource

static void TestResourceRefDefault() {
    duct::resource::ResourceRef<duct::resource::MeshResource> ref;
    assert(ref.IsNull());
    assert(ref.assetId.IsNull());
    assert(ref.GetCachedHandle().IsNull());
}

static void TestResourceRefNull() {
    auto null = duct::resource::ResourceRef<duct::resource::MeshResource>::Null();
    assert(null.IsNull());
}

static void TestResourceRefEqualityOnlyComparesAssetId() {
    duct::resource::ResourceRef<duct::resource::MeshResource> a;
    a.assetId = duct::core::AssetId{1, 2};

    duct::resource::ResourceRef<duct::resource::MeshResource> b;
    b.assetId = duct::core::AssetId{1, 2};
    b.CacheHandle({42, 1}); // different cache

    duct::resource::ResourceRef<duct::resource::MeshResource> c;
    c.assetId = duct::core::AssetId{3, 4};

    assert(a == b);    // same AssetId
    assert(!(a == c)); // different AssetId
    assert(!(a == duct::resource::ResourceRef<duct::resource::MeshResource>::Null()));
}

static void TestResourceRefCacheHandle() {
    duct::resource::ResourceRef<duct::resource::MeshResource> ref;
    duct::resource::ResourceHandle<duct::resource::MeshResource> h;
    h.index = 5;
    h.generation = 3;

    ref.CacheHandle(h);
    auto cached = ref.GetCachedHandle();
    assert(cached.index == 5);
    assert(cached.generation == 3);
}

static void TestResourceRefInvalidateCache() {
    duct::resource::ResourceRef<duct::resource::MeshResource> ref;
    ref.CacheHandle({10, 2});
    assert(!ref.GetCachedHandle().IsNull());

    ref.InvalidateCache();
    assert(ref.GetCachedHandle().IsNull());
}

static void TestResourceRefSerializableLayout() {
    static_assert(duct::resource::kResourceRefSerializableLayout<duct::resource::MeshResource>,
                  "ResourceRef layout must be serializable");
    static_assert(duct::resource::kResourceRefSerializableLayout<duct::resource::MaterialResource>,
                  "ResourceRef layout must be serializable");
}

int main() {
    TestResourceRefDefault();
    TestResourceRefNull();
    TestResourceRefEqualityOnlyComparesAssetId();
    TestResourceRefCacheHandle();
    TestResourceRefInvalidateCache();
    TestResourceRefSerializableLayout();
    return 0;
}
