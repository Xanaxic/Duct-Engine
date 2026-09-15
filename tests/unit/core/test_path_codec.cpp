#include "engine/core/io/path_codec.h"

#include <gtest/gtest.h>

#include <filesystem>
#include <string>

namespace {

[[nodiscard]] auto Utf8(std::u8string_view text) -> std::string {
    return {reinterpret_cast<const char*>(text.data()), text.size()};
}

} // namespace

TEST(PathCodec, UnicodeAndEmojiRoundTripThroughNativePath) {
    const auto source = Utf8(u8"C:/项目🚀/场景🎮.ductproj");

    auto native = duct::io::PathFromUtf8(source);
    ASSERT_TRUE(native.IsOk()) << native.GetError().Message();
    auto encoded = duct::io::PathToGenericUtf8(native.Unwrap());

    ASSERT_TRUE(encoded.IsOk()) << encoded.GetError().Message();
    EXPECT_EQ(encoded.Unwrap(), source);
}

TEST(PathCodec, InvalidUtf8ReturnsExplicitInvalidPath) {
    const std::string invalidUtf8{"\xF0\x28\x8C\x28", 4};

    auto result = duct::io::PathFromUtf8(invalidUtf8);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidPath);
}

TEST(PathCodec, LongPathTextIsNeverTruncated) {
    const std::string source = "C:/" + std::string(300, 'a') + "/project.ductproj";

    auto native = duct::io::PathFromUtf8(source);
    ASSERT_TRUE(native.IsOk()) << native.GetError().Message();
    auto encoded = duct::io::PathToGenericUtf8(native.Unwrap());

    ASSERT_TRUE(encoded.IsOk()) << encoded.GetError().Message();
    EXPECT_EQ(encoded.Unwrap(), source);
    EXPECT_GT(encoded.Unwrap().size(), 260U);
}

TEST(PathCodec, ContainmentIsLexicalAndIncludesTheRootItself) {
    EXPECT_TRUE(duct::io::IsPathContained("root", "root/child"));
    EXPECT_TRUE(duct::io::IsPathContained("root", "root"));
    EXPECT_FALSE(duct::io::IsPathContained("root", "other"));
    EXPECT_FALSE(duct::io::IsPathContained("root", "root/../other"));
    EXPECT_FALSE(duct::io::IsPathContained("root/a", "root"));
    EXPECT_FALSE(duct::io::IsPathContained("root", "root/child/../../other"));
}

TEST(PathCodec, StrictContainmentRejectsTheRootAndLiteralDotComponents) {
    EXPECT_TRUE(duct::io::IsPathStrictlyContained("root", "root/child"));
    EXPECT_FALSE(duct::io::IsPathStrictlyContained("root", "root"));
    EXPECT_FALSE(duct::io::IsPathStrictlyContained("root", "root/./child"));
    EXPECT_FALSE(duct::io::IsPathStrictlyContained("root", "root/../root/child"));
}

TEST(PathCodec, ParentTraversalMatchesWholeComponentsOnly) {
    EXPECT_TRUE(duct::io::ContainsParentTraversal("a/../b"));
    EXPECT_TRUE(duct::io::ContainsParentTraversal(".."));
    EXPECT_FALSE(duct::io::ContainsParentTraversal("a/b"));
    EXPECT_FALSE(duct::io::ContainsParentTraversal("..foo"));
    EXPECT_FALSE(duct::io::ContainsParentTraversal("."));
}
