#include "engine/core/hash/sha256.h"

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <gtest/gtest.h>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

namespace {

[[nodiscard]] auto Bytes(std::string_view text) -> std::vector<std::byte> {
    std::vector<std::byte> bytes(text.size());
    if (!text.empty()) {
        std::memcpy(bytes.data(), text.data(), text.size());
    }
    return bytes;
}

void ExpectSha256(std::string_view text, std::string_view expectedHex) {
    const auto bytes = Bytes(text);
    const auto digest = duct::core::Sha256(std::span<const std::byte>{bytes.data(), bytes.size()});
    EXPECT_TRUE(duct::core::FormatSha256Hex(digest) == expectedHex);
    auto parseResult = duct::core::ParseSha256Hex(expectedHex);
    ASSERT_TRUE(parseResult.IsOk());
    EXPECT_TRUE(std::move(parseResult).Unwrap() == digest);
}

} // namespace

TEST(Sha256, MigratedCases) {
    ExpectSha256("", "e3b0c44298fc1c149afbf4c8996fb924"
                     "27ae41e4649b934ca495991b7852b855");
    ExpectSha256("abc", "ba7816bf8f01cfea414140de5dae2223"
                        "b00361a396177a9cb410ff61f20015ad");
    ExpectSha256("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq",
                 "248d6a61d20638b8e5c026930c3e6039"
                 "a33ce45964ff2167f6ecedd419db06c1");

    auto bad = duct::core::ParseSha256Hex("abc");
    EXPECT_TRUE(bad.IsErr());
}

TEST(Sha256, IncrementalDigestMatchesStandardVectorsAcrossEveryChunkBoundary) {
    const std::pair<std::string_view, std::string_view> vectors[]{
        {"", "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"},
        {"abc", "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"},
        {"abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq",
         "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1"},
        {"abcdefghbcdefghicdefghijdefghijkefghijklfghijklmghijklmnhijklmno"
         "ijklmnopjklmnopqklmnopqrlmnopqrsmnopqrstnopqrstu",
         "cf5b16a778af8380036ce59e7b0492370b249b11e8f07a51afac45037afee9d1"}};
    for (const auto& [text, expected] : vectors)
        for (std::size_t chunk = 1; chunk <= text.size() + 1; ++chunk) {
            SCOPED_TRACE(text.size());
            SCOPED_TRACE(chunk);
            duct::core::Sha256Hasher hasher;
            auto bytes = std::as_bytes(std::span{text});
            while (!bytes.empty()) {
                const auto count = std::min(chunk, bytes.size());
                hasher.Update(bytes.first(count));
                bytes = bytes.subspan(count);
            }
            EXPECT_EQ(duct::core::FormatSha256Hex(hasher.Digest()), expected);
        }
}

TEST(Sha256, DigestDoesNotConsumeTheIncrementalState) {
    duct::core::Sha256Hasher hasher;
    EXPECT_EQ(duct::core::FormatSha256Hex(hasher.Digest()),
              "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    const std::string_view text = "abc";
    hasher.Update(std::as_bytes(std::span{text}).first(1));
    const auto prefix = hasher.Digest();
    hasher.Update({});
    EXPECT_EQ(hasher.Digest(), prefix);
    hasher.Update(std::as_bytes(std::span{text}).subspan(1));
    EXPECT_EQ(duct::core::FormatSha256Hex(hasher.Digest()),
              "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
}
