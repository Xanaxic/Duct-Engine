#include "engine/core/identity/asset_id.h"
#include "engine/core/identity/artifact_id.h"

#include <cassert>
#include <cstddef>
#include <string>
#include <type_traits>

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
    static_assert(sizeof(duct::core::ArtifactId) == 16, "ArtifactId must be 16 bytes");
    static_assert(!std::is_convertible_v<duct::core::ArtifactId, duct::core::AssetId>,
                  "ArtifactId must not be implicitly convertible to AssetId");
    static_assert(!std::is_convertible_v<duct::core::AssetId, duct::core::ArtifactId>,
                  "AssetId must not be implicitly convertible to ArtifactId");
}

static void TestAssetIdUuidFormat() {
    duct::core::AssetId id{0x550E8400E29B41D4ULL, 0xA716446655440000ULL};
    const std::string text = duct::core::FormatGuid(id);
    assert(text == "550e8400-e29b-41d4-a716-446655440000");

    auto parseResult = duct::core::ParseAssetId(text);
    assert(parseResult.IsOk());
    assert(parseResult.Unwrap() == id);

    auto badCompact = duct::core::ParseAssetId("550E8400E29B41D4A716446655440000");
    assert(badCompact.IsErr());
}

static void TestGeneratedAssetIdIsUuidV4() {
    const auto id = duct::core::GenerateAssetIdV4();
    assert(!id.IsNull());

    const std::string text = duct::core::FormatGuid(id);
    assert(text.size() == 36);
    assert(text[14] == '4');
    assert(text[19] == '8' || text[19] == '9' || text[19] == 'a' || text[19] == 'b');
}

int main() {
    TestAssetIdNull();
    TestAssetIdEquality();
    TestAssetIdHash();
    TestAssetIdSizeof();
    TestAssetIdUuidFormat();
    TestGeneratedAssetIdIsUuidV4();
    return 0;
}
