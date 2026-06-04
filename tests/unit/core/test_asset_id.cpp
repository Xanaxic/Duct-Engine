#include "engine/core/hash/sha256.h"
#include "engine/core/identity/artifact_id.h"
#include "engine/core/identity/asset_id.h"

#include <cstddef>
#include <cstring>
#include <gtest/gtest.h>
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

TEST(AssetId, AssetIdNull) {
    auto null = duct::core::AssetId::Null();
    EXPECT_TRUE(null.IsNull());
    EXPECT_TRUE(null.hi == 0);
    EXPECT_TRUE(null.lo == 0);
    duct::core::AssetId defaultId;
    EXPECT_TRUE(defaultId.IsNull());
}

TEST(AssetId, AssetIdEquality) {
    duct::core::AssetId a{1, 2};
    duct::core::AssetId b{1, 2};
    duct::core::AssetId c{3, 4};

    EXPECT_TRUE(a == b);
    EXPECT_TRUE(!(a == c));
    EXPECT_TRUE(!(a == duct::core::AssetId::Null()));
}

TEST(AssetId, AssetIdHash) {
    duct::core::AssetIdHash hasher;
    duct::core::AssetId a{1, 2};
    duct::core::AssetId b{1, 2};
    duct::core::AssetId c{3, 4};

    EXPECT_TRUE(hasher(a) == hasher(b));
    EXPECT_TRUE(hasher(a) != hasher(c));
    EXPECT_TRUE(hasher(a) != hasher(duct::core::AssetId::Null()));
}

TEST(AssetId, AssetIdSizeof) {
    static_assert(sizeof(duct::core::AssetId) == 16, "AssetId must be 16 bytes");
    static_assert(sizeof(duct::core::ArtifactId) == 16, "ArtifactId must be 16 bytes");
    static_assert(!std::is_convertible_v<duct::core::ArtifactId, duct::core::AssetId>,
                  "ArtifactId must not be implicitly convertible to AssetId");
    static_assert(!std::is_convertible_v<duct::core::AssetId, duct::core::ArtifactId>,
                  "AssetId must not be implicitly convertible to ArtifactId");
}

TEST(AssetId, AssetIdUuidFormat) {
    duct::core::AssetId id{0x550E8400E29B41D4ULL, 0xA716446655440000ULL};
    const std::string text = duct::core::FormatGuid(id);
    EXPECT_TRUE(text == "550e8400-e29b-41d4-a716-446655440000");
    auto parseResult = duct::core::ParseAssetId(text);
    ASSERT_TRUE(parseResult.IsOk());
    EXPECT_TRUE(parseResult.Unwrap() == id);
    auto badCompact = duct::core::ParseAssetId("550E8400E29B41D4A716446655440000");
    EXPECT_TRUE(badCompact.IsErr());
}

TEST(AssetId, GeneratedAssetIdIsUuidV4) {
    const auto id = duct::core::GenerateAssetIdV4();
    EXPECT_TRUE(!id.IsNull());
    const std::string text = duct::core::FormatGuid(id);
    EXPECT_TRUE(text.size() == 36);
    EXPECT_TRUE(text[14] == '4');
    EXPECT_TRUE(text[19] == '8' || text[19] == '9' || text[19] == 'a' || text[19] == 'b');
}

TEST(AssetId, ArtifactIdDerivationGoldenAndSensitivity) {
    auto assetResult = duct::core::ParseAssetId("01234567-89ab-cdef-1122-334455667788");
    ASSERT_TRUE(assetResult.IsOk());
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

    EXPECT_TRUE(duct::core::FormatGuid(artifactId) == "8e9feac2-12c7-8c5b-ae95-ca4816793ac1");
    const std::string text = duct::core::FormatGuid(artifactId);
    EXPECT_TRUE(text[14] == '8');
    EXPECT_TRUE(text[19] == '8' || text[19] == '9' || text[19] == 'a' || text[19] == 'b');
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

    EXPECT_TRUE(changedProfile != artifactId);
    EXPECT_TRUE(changedSource != artifactId);
}
