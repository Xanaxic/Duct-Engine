#include "engine/core/identity/asset_id.h"
#include "engine/core/identity/artifact_id.h"
#include "engine/core/hash/sha256.h"

#include <cassert>
#include <cstddef>
#include <cstring>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

namespace {

[[nodiscard]] auto Bytes(std::string_view text) -> std::vector<std::byte> {
    std::vector<std::byte> bytes(text.size());
    std::memcpy(bytes.data(), text.data(), text.size());
    return bytes;
}

[[nodiscard]] auto Sha256Text(std::string_view text) -> duct::core::Sha256Digest {
    const auto bytes = Bytes(text);
    return duct::core::Sha256(std::span<const std::byte>{bytes.data(), bytes.size()});
}

} // namespace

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

static void TestArtifactIdDerivationGoldenAndSensitivity() {
    auto assetResult = duct::core::ParseAssetId("01234567-89ab-cdef-1122-334455667788");
    assert(assetResult.IsOk());
    const auto assetId = std::move(assetResult).Unwrap();

    const auto sourceHash = Sha256Text("source");
    const auto artifactId = duct::core::DeriveArtifactId(duct::core::ArtifactIdentityInput{
        .assetId = assetId,
        .sourceContentHash = sourceHash,
        .importerProfile = "gltf-default-v1",
        .subassetKey = "",
        .platform = "pc",
        .format = "ductmesh.v1",
    });

    assert(duct::core::FormatGuid(artifactId) == "8e9feac2-12c7-8c5b-ae95-ca4816793ac1");
    const std::string text = duct::core::FormatGuid(artifactId);
    assert(text[14] == '8');
    assert(text[19] == '8' || text[19] == '9' || text[19] == 'a' || text[19] == 'b');

    const auto changedProfile = duct::core::DeriveArtifactId(duct::core::ArtifactIdentityInput{
        .assetId = assetId,
        .sourceContentHash = sourceHash,
        .importerProfile = "custom",
        .subassetKey = "",
        .platform = "pc",
        .format = "ductmesh.v1",
    });
    const auto changedSource = duct::core::DeriveArtifactId(duct::core::ArtifactIdentityInput{
        .assetId = assetId,
        .sourceContentHash = Sha256Text("source2"),
        .importerProfile = "gltf-default-v1",
        .subassetKey = "",
        .platform = "pc",
        .format = "ductmesh.v1",
    });

    assert(changedProfile != artifactId);
    assert(changedSource != artifactId);
}

int main() {
    TestAssetIdNull();
    TestAssetIdEquality();
    TestAssetIdHash();
    TestAssetIdSizeof();
    TestAssetIdUuidFormat();
    TestGeneratedAssetIdIsUuidV4();
    TestArtifactIdDerivationGoldenAndSensitivity();
    return 0;
}
