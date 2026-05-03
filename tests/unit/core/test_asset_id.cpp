#include "engine/core/asset_id.h"

#include <cassert>
#include <cstddef>
#include <functional>

static void TestAssetIdNull() {
    auto null = duct::core::AssetId::Null();
    assert(null.IsNull());
    assert(null.hi == 0);
    assert(null.lo == 0);

    duct::core::AssetId defaultId;
    assert(defaultId.IsNull());
}

static void TestAssetIdEquality() {
    duct::core::AssetId a{1, 2};
    duct::core::AssetId b{1, 2};
    duct::core::AssetId c{3, 4};

    assert(a == b);
    assert(!(a == c));
    assert(!(a == duct::core::AssetId::Null()));
}

static void TestAssetIdHash() {
    duct::core::AssetIdHash hasher;
    duct::core::AssetId a{1, 2};
    duct::core::AssetId b{1, 2};
    duct::core::AssetId c{3, 4};

    assert(hasher(a) == hasher(b));
    assert(hasher(a) != hasher(c));
    assert(hasher(a) != hasher(duct::core::AssetId::Null()));
}

static void TestAssetIdSizeof() {
    static_assert(sizeof(duct::core::AssetId) == 16, "AssetId must be 16 bytes");
}

int main() {
    TestAssetIdNull();
    TestAssetIdEquality();
    TestAssetIdHash();
    TestAssetIdSizeof();
    return 0;
}
