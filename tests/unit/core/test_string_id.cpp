#include "engine/core/hash/string_interner.h"
#include "engine/core/identity/asset_id.h"
#include "engine/core/identity/guid.h"
#include "engine/core/identity/scene_entity_id.h"

#include <cstdint>
#include <gtest/gtest.h>
#include <string_view>
#include <thread>
#include <type_traits>

namespace {

[[nodiscard]] std::uint64_t ConstantCollisionHash(std::string_view text) {
    (void)text;
    return 42U;
}

[[nodiscard]] std::uint64_t NullHash(std::string_view text) {
    (void)text;
    return 0U;
}

} // namespace

TEST(StringId, NullIsInvalid) {
    const auto id = duct::core::StringId::Null();

    EXPECT_TRUE(id.IsNull());
    EXPECT_TRUE(id.value == 0U);
    EXPECT_TRUE(id == duct::core::StringId{});
}

TEST(StringId, HashUsesValue) {
    duct::core::StringId::Hash hasher;

    EXPECT_TRUE(hasher(duct::core::StringId{.value = 12U}) ==
                hasher(duct::core::StringId{.value = 12U}));
    EXPECT_TRUE(duct::core::StringId{.value = 12U} != duct::core::StringId{.value = 13U});
}

TEST(StringInterner, SameStringReturnsSameId) {
    duct::core::StringInterner interner;

    auto first = interner.Intern("player.mesh");
    auto second = interner.Intern("player.mesh");

    ASSERT_TRUE(first.IsOk());
    ASSERT_TRUE(second.IsOk());
    EXPECT_TRUE(first.Unwrap() == second.Unwrap());
    EXPECT_FALSE(first.Unwrap().IsNull());
}

TEST(StringInterner, DifferentStringsReturnDifferentIds) {
    duct::core::StringInterner interner;

    auto first = interner.Intern("player.mesh");
    auto second = interner.Intern("enemy.mesh");

    ASSERT_TRUE(first.IsOk());
    ASSERT_TRUE(second.IsOk());
    EXPECT_TRUE(first.Unwrap() != second.Unwrap());
}

TEST(StringInterner, ReverseLookupReturnsOriginalText) {
    duct::core::StringInterner interner;

    auto id = interner.Intern("runtime.debug.label");
    ASSERT_TRUE(id.IsOk());

    auto text = interner.Find(id.Unwrap());
    ASSERT_TRUE(text.IsOk());
    EXPECT_TRUE(text.Unwrap() == "runtime.debug.label");
}

TEST(StringInterner, NullLookupFails) {
    duct::core::StringInterner interner;

    auto result = interner.Find(duct::core::StringId::Null());

    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

TEST(StringInterner, ClearInvalidatesLookup) {
    duct::core::StringInterner interner;

    auto id = interner.Intern("temporary.symbol");
    ASSERT_TRUE(id.IsOk());

    interner.Clear();
    auto lookup = interner.Find(id.Unwrap());

    ASSERT_TRUE(lookup.IsErr());
    EXPECT_TRUE(lookup.GetError().Code() == duct::ErrorCode::InvalidData);
}

TEST(StringInterner, ClearThenRebuildDoesNotReviveOldId) {
    duct::core::StringInterner interner;

    auto oldId = interner.Intern("temporary.symbol");
    ASSERT_TRUE(oldId.IsOk());

    interner.Clear();
    auto newId = interner.Intern("temporary.symbol");
    ASSERT_TRUE(newId.IsOk());

    EXPECT_TRUE(oldId.Unwrap() != newId.Unwrap());
    EXPECT_TRUE(interner.Find(oldId.Unwrap()).IsErr());
    auto lookup = interner.Find(newId.Unwrap());
    ASSERT_TRUE(lookup.IsOk());
    EXPECT_TRUE(lookup.Unwrap() == "temporary.symbol");
}

TEST(StringInterner, CollisionDifferentTextReturnsError) {
    duct::core::StringInterner interner(ConstantCollisionHash);

    auto first = interner.Intern("first");
    auto second = interner.Intern("second");
    auto repeat = interner.Intern("first");

    ASSERT_TRUE(first.IsOk());
    ASSERT_TRUE(second.IsErr());
    EXPECT_TRUE(second.GetError().Code() == duct::ErrorCode::AlreadyExists);
    ASSERT_TRUE(repeat.IsOk());
    EXPECT_TRUE(repeat.Unwrap() == first.Unwrap());
}

TEST(StringInterner, ReservedNullHashReturnsError) {
    duct::core::StringInterner interner(NullHash);

    auto result = interner.Intern("not-null-text");

    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

TEST(StringInterner, PersistentBoundaryIsNotIdentityAlias) {
    static_assert(!std::is_same_v<duct::core::StringId, duct::core::AssetId>);
    static_assert(!std::is_same_v<duct::core::StringId, duct::core::SceneEntityId>);
    static_assert(!std::is_constructible_v<duct::core::AssetId, duct::core::StringId>);
    static_assert(!std::is_constructible_v<duct::core::SceneEntityId, duct::core::StringId>);
    static_assert(!std::is_convertible_v<duct::core::StringId, duct::core::Guid>);

    SUCCEED() << "StringId remains a runtime-only value, not a persistent identity type";
}

#if defined(DUCT_DEBUG) || defined(DUCT_DEVELOPMENT)
TEST(StringInterner, CrossThreadAccessAsserts) {
    ::testing::FLAGS_gtest_death_test_style = "threadsafe";

    duct::core::StringInterner interner;
    EXPECT_DEATH(
        {
            std::thread worker([&interner]() { (void)interner.Intern("worker-symbol"); });
            worker.join();
        },
        "cross-thread access detected");
}
#endif
