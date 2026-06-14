#include "engine/core/reflection/type_registry.h"

#include <cstddef>
#include <cstdint>
#include <gtest/gtest.h>
#include <string>

namespace {

struct PodAccessSample {
    int count = 4;
    float scale = 1.5F;
};

struct StringAccessSample {
    std::string label = "initial";
};

struct RuntimeHandleLike {
    std::uint32_t index = 0;
    std::uint32_t generation = 0;
};

struct HandleAccessSample {
    RuntimeHandleLike handle{};
};

[[nodiscard]] auto CountProperty(duct::core::PropertyHints hints = duct::core::PropertyHints::None)
    -> duct::core::PropertyInfo {
    return duct::core::PropertyInfo{
        .name = "count",
        .offset = offsetof(PodAccessSample, count),
        .size = sizeof(PodAccessSample::count),
        .type = duct::core::PropertyType::Int32,
        .hints = hints,
        .access = duct::core::MakePropertyAccessor<PodAccessSample, int, &PodAccessSample::count>(),
    };
}

} // namespace

TEST(ReflectionPropertyAccess, NumericOffsetGetSet) {
    PodAccessSample sample;
    const auto property = CountProperty();

    EXPECT_TRUE(property.access.kind == duct::core::PropertyAccessKind::OffsetTrivialCopy);

    auto read = property.GetValue<int>(&sample);
    ASSERT_TRUE(read.IsOk());
    EXPECT_TRUE(read.Unwrap() == 4);

    auto write = property.SetValue<int>(&sample, 42);
    ASSERT_TRUE(write.IsOk());
    EXPECT_TRUE(sample.count == 42);
}

TEST(ReflectionPropertyAccess, StringUsesCallbackAccessor) {
    StringAccessSample sample;
    const duct::core::PropertyInfo property{
        .name = "label",
        .offset = 0,
        .size = sizeof(StringAccessSample::label),
        .type = duct::core::PropertyType::String,
        .hints = duct::core::PropertyHints::None,
        .access = duct::core::MakePropertyAccessor<StringAccessSample, std::string,
                                                   &StringAccessSample::label>(),
    };

    EXPECT_TRUE(property.access.kind == duct::core::PropertyAccessKind::Callback);

    auto write = property.SetValue<std::string>(&sample, std::string("updated"));
    ASSERT_TRUE(write.IsOk());
    EXPECT_TRUE(sample.label == "updated");

    auto read = property.GetValue<std::string>(&sample);
    ASSERT_TRUE(read.IsOk());
    EXPECT_TRUE(read.Unwrap() == "updated");
}

TEST(ReflectionPropertyAccess, NonArithmeticTrivialFieldsUseCallbackAccessor) {
    HandleAccessSample sample;
    const duct::core::PropertyInfo property{
        .name = "handle",
        .offset = offsetof(HandleAccessSample, handle),
        .size = sizeof(HandleAccessSample::handle),
        .type = duct::core::PropertyType::EntityHandle,
        .hints = duct::core::PropertyHints::None,
        .access = duct::core::MakePropertyAccessor<HandleAccessSample, RuntimeHandleLike,
                                                   &HandleAccessSample::handle>(),
    };

    EXPECT_TRUE(property.access.kind == duct::core::PropertyAccessKind::Callback);

    const RuntimeHandleLike value{.index = 17, .generation = 3};
    ASSERT_TRUE(property.SetValue<RuntimeHandleLike>(&sample, value).IsOk());
    EXPECT_TRUE(sample.handle.index == 17);
    EXPECT_TRUE(sample.handle.generation == 3);
}

TEST(ReflectionPropertyAccess, ReadOnlyBlocksSetter) {
    PodAccessSample sample;
    const auto property = CountProperty(duct::core::PropertyHints::ReadOnly);

    EXPECT_FALSE(property.CanWrite());
    auto write = property.SetValue<int>(&sample, 99);
    ASSERT_TRUE(write.IsErr());
    EXPECT_TRUE(write.GetError() == duct::ErrorCode::InvalidData);
    EXPECT_TRUE(sample.count == 4);
}

TEST(ReflectionPropertyAccess, HiddenBlocksReadAndWrite) {
    PodAccessSample sample;
    const auto property = CountProperty(duct::core::PropertyHints::Hidden);

    EXPECT_FALSE(property.IsVisible());
    EXPECT_FALSE(property.CanWrite());

    auto read = property.GetValue<int>(&sample);
    ASSERT_TRUE(read.IsErr());
    EXPECT_TRUE(read.GetError() == duct::ErrorCode::InvalidData);

    auto write = property.SetValue<int>(&sample, 99);
    ASSERT_TRUE(write.IsErr());
    EXPECT_TRUE(write.GetError() == duct::ErrorCode::InvalidData);
    EXPECT_TRUE(sample.count == 4);
}

TEST(ReflectionPropertyAccess, TransientDisablesSerializationFlagOnly) {
    PodAccessSample sample;
    const auto property = CountProperty(duct::core::PropertyHints::Transient);

    EXPECT_FALSE(property.ShouldSerialize());
    EXPECT_TRUE(property.IsVisible());
    EXPECT_TRUE(property.CanWrite());

    auto write = property.SetValue<int>(&sample, 11);
    ASSERT_TRUE(write.IsOk());
    EXPECT_TRUE(sample.count == 11);
}

TEST(ReflectionPropertyAccess, ReplicatedIsOpaqueAndDoesNotAffectAccess) {
    // Replicated is replication-eligibility metadata read by the future networking
    // layer. core must never interpret it (same policy as AssetRef/Color): a
    // Replicated-hinted property reads, writes, serializes, and stays visible
    // exactly as an unhinted one. See batch-N0 spec §5.
    PodAccessSample sample;
    const auto property = CountProperty(duct::core::PropertyHints::Replicated);

    EXPECT_TRUE(property.HasHint(duct::core::PropertyHints::Replicated));
    EXPECT_TRUE(property.IsVisible());
    EXPECT_TRUE(property.CanWrite());
    EXPECT_TRUE(property.ShouldSerialize());

    auto write = property.SetValue<int>(&sample, 7);
    ASSERT_TRUE(write.IsOk());
    EXPECT_TRUE(sample.count == 7);

    auto read = property.GetValue<int>(&sample);
    ASSERT_TRUE(read.IsOk());
    EXPECT_TRUE(read.Unwrap() == 7);
}

TEST(ReflectionPropertyAccess, ReplicatedComposesWithOtherHints) {
    // Replicated occupies its own bit and composes with existing hints without
    // disturbing their semantics.
    const auto property =
        CountProperty(duct::core::PropertyHints::Replicated | duct::core::PropertyHints::Transient);

    EXPECT_TRUE(property.HasHint(duct::core::PropertyHints::Replicated));
    EXPECT_TRUE(property.HasHint(duct::core::PropertyHints::Transient));
    EXPECT_FALSE(property.ShouldSerialize()); // Transient still governs serialization
    EXPECT_TRUE(property.IsVisible());        // Replicated does not hide
    EXPECT_FALSE(property.HasHint(duct::core::PropertyHints::ReadOnly));
}
