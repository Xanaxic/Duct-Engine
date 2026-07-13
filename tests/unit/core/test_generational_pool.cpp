#include "engine/core/identity/generational_pool.h"

#include <gtest/gtest.h>

#include <cstdint>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string>
#include <unordered_set>

namespace {

struct MoveOnlyValue {
    explicit MoveOnlyValue(int input) : value(input) {}

    MoveOnlyValue(const MoveOnlyValue&) = delete;
    auto operator=(const MoveOnlyValue&) -> MoveOnlyValue& = delete;
    MoveOnlyValue(MoveOnlyValue&&) noexcept = default;
    auto operator=(MoveOnlyValue&&) noexcept -> MoveOnlyValue& = default;

    int value = 0;
};

struct ThrowingMoveValue {
    explicit ThrowingMoveValue(int input = 0) : value(input) {}

    ThrowingMoveValue(const ThrowingMoveValue&) noexcept = default;
    auto operator=(const ThrowingMoveValue&) noexcept -> ThrowingMoveValue& = default;

    ThrowingMoveValue(ThrowingMoveValue&& other) {
        if (throwOnMove) {
            throw std::runtime_error("intentional move failure");
        }
        value = other.value;
    }

    auto operator=(ThrowingMoveValue&& other) -> ThrowingMoveValue& {
        if (throwOnMove) {
            throw std::runtime_error("intentional move assignment failure");
        }
        value = other.value;
        return *this;
    }

    ~ThrowingMoveValue() noexcept = default;

    int value = 0;
    inline static bool throwOnMove = false;
};

} // namespace

TEST(GenerationalIndex, NullAndHash) {
    const auto nullHandle = duct::core::GenerationalIndex::Null();
    EXPECT_TRUE(nullHandle.IsNull());
    EXPECT_TRUE(nullHandle == duct::core::kNullGenerationalIndex);

    std::unordered_set<duct::core::GenerationalIndex, duct::core::GenerationalIndex::Hash> handles;
    handles.insert(duct::core::GenerationalIndex{1, 2});
    handles.insert(duct::core::GenerationalIndex{1, 3});
    handles.insert(duct::core::GenerationalIndex{2, 2});
    EXPECT_EQ(handles.size(), 3U);
}

TEST(GenerationalPool, AcquireReturnsNonNullAndResolveReturnsOriginalObject) {
    duct::core::GenerationalPool<std::string> pool;

    auto handleResult = pool.Acquire(std::string("alpha"));

    ASSERT_TRUE(handleResult.IsOk()) << handleResult.GetError().Message();
    const duct::core::GenerationalIndex handle = handleResult.Unwrap();
    EXPECT_FALSE(handle.IsNull());
    EXPECT_EQ(handle.index, 1U);
    EXPECT_NE(handle.generation, 0U);
    EXPECT_EQ(pool.GetLiveCount(), 1U);
    EXPECT_EQ(pool.GetSlotCount(), 1U);

    auto valueResult = pool.Resolve(handle);
    ASSERT_TRUE(valueResult.IsOk()) << valueResult.GetError().Message();
    EXPECT_EQ(valueResult.Unwrap().get(), "alpha");
}

TEST(GenerationalPool, ConstResolveWorks) {
    duct::core::GenerationalPool<int> pool;
    auto handleResult = pool.Acquire(42);
    ASSERT_TRUE(handleResult.IsOk()) << handleResult.GetError().Message();

    const duct::core::GenerationalPool<int>& constPool = pool;
    auto valueResult = constPool.Resolve(handleResult.Unwrap());

    ASSERT_TRUE(valueResult.IsOk()) << valueResult.GetError().Message();
    EXPECT_EQ(valueResult.Unwrap().get(), 42);
}

TEST(GenerationalPool, ReleaseInvalidNullAndStaleReturnErrors) {
    duct::core::GenerationalPool<int> pool;

    auto nullRelease = pool.Release(duct::core::GenerationalIndex::Null());
    EXPECT_TRUE(nullRelease.IsErr());
    EXPECT_EQ(nullRelease.GetError().Code(), duct::ErrorCode::InvalidData);

    auto zeroGenerationRelease = pool.Release(duct::core::GenerationalIndex{1, 0});
    EXPECT_TRUE(zeroGenerationRelease.IsErr());
    EXPECT_EQ(zeroGenerationRelease.GetError().Code(), duct::ErrorCode::InvalidData);

    auto outOfRangeRelease = pool.Release(duct::core::GenerationalIndex{9, 1});
    EXPECT_TRUE(outOfRangeRelease.IsErr());
    EXPECT_EQ(outOfRangeRelease.GetError().Code(), duct::ErrorCode::InvalidData);

    auto handleResult = pool.Acquire(7);
    ASSERT_TRUE(handleResult.IsOk()) << handleResult.GetError().Message();
    const duct::core::GenerationalIndex handle = handleResult.Unwrap();

    auto releaseResult = pool.Release(handle);
    ASSERT_TRUE(releaseResult.IsOk()) << releaseResult.GetError().Message();

    auto staleRelease = pool.Release(handle);
    EXPECT_TRUE(staleRelease.IsErr());
    EXPECT_EQ(staleRelease.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(GenerationalPool, ReleasedSlotReuseIncrementsGenerationAndOldHandleIsStale) {
    duct::core::GenerationalPool<std::string> pool;

    auto oldHandleResult = pool.Acquire(std::string("old"));
    ASSERT_TRUE(oldHandleResult.IsOk()) << oldHandleResult.GetError().Message();
    const duct::core::GenerationalIndex oldHandle = oldHandleResult.Unwrap();

    auto releaseResult = pool.Release(oldHandle);
    ASSERT_TRUE(releaseResult.IsOk()) << releaseResult.GetError().Message();

    auto newHandleResult = pool.Acquire(std::string("new"));
    ASSERT_TRUE(newHandleResult.IsOk()) << newHandleResult.GetError().Message();
    const duct::core::GenerationalIndex newHandle = newHandleResult.Unwrap();

    EXPECT_EQ(newHandle.index, oldHandle.index);
    EXPECT_NE(newHandle.generation, oldHandle.generation);

    auto oldResolve = pool.Resolve(oldHandle);
    EXPECT_TRUE(oldResolve.IsErr());
    EXPECT_EQ(oldResolve.GetError().Code(), duct::ErrorCode::InvalidData);

    auto newResolve = pool.Resolve(newHandle);
    ASSERT_TRUE(newResolve.IsOk()) << newResolve.GetError().Message();
    EXPECT_EQ(newResolve.Unwrap().get(), "new");
}

TEST(GenerationalPool, ContainsFollowsValidStaleAndNullHandles) {
    duct::core::GenerationalPool<int> pool;

    EXPECT_FALSE(pool.Contains(duct::core::GenerationalIndex::Null()));
    EXPECT_FALSE(pool.Contains(duct::core::GenerationalIndex{1, 0}));
    EXPECT_FALSE(pool.Contains(duct::core::GenerationalIndex{99, 1}));

    auto handleResult = pool.Acquire(3);
    ASSERT_TRUE(handleResult.IsOk()) << handleResult.GetError().Message();
    const duct::core::GenerationalIndex handle = handleResult.Unwrap();

    EXPECT_TRUE(pool.Contains(handle));

    auto releaseResult = pool.Release(handle);
    ASSERT_TRUE(releaseResult.IsOk()) << releaseResult.GetError().Message();
    EXPECT_FALSE(pool.Contains(handle));

    auto reusedResult = pool.Acquire(4);
    ASSERT_TRUE(reusedResult.IsOk()) << reusedResult.GetError().Message();
    EXPECT_FALSE(pool.Contains(handle));
    EXPECT_TRUE(pool.Contains(reusedResult.Unwrap()));
}

TEST(GenerationalPool, GenerationExhaustionDoesNotReleaseOrAlias) {
    duct::core::GenerationalPool<int> pool;

    auto handleResult = pool.Acquire(11);
    ASSERT_TRUE(handleResult.IsOk()) << handleResult.GetError().Message();

    auto exhaustedHandleResult =
        duct::core::detail::GenerationalPoolTestAccess<int>::SetSlotGeneration(
            pool, handleResult.Unwrap(), std::numeric_limits<std::uint32_t>::max());
    ASSERT_TRUE(exhaustedHandleResult.IsOk()) << exhaustedHandleResult.GetError().Message();
    const duct::core::GenerationalIndex exhaustedHandle = exhaustedHandleResult.Unwrap();

    auto releaseResult = pool.Release(exhaustedHandle);
    EXPECT_TRUE(releaseResult.IsErr());
    EXPECT_EQ(releaseResult.GetError().Code(), duct::ErrorCode::PoolExhausted);

    EXPECT_TRUE(pool.Contains(exhaustedHandle));
    auto resolveResult = pool.Resolve(exhaustedHandle);
    ASSERT_TRUE(resolveResult.IsOk()) << resolveResult.GetError().Message();
    EXPECT_EQ(resolveResult.Unwrap().get(), 11);
    EXPECT_EQ(pool.GetLiveCount(), 1U);
}

TEST(GenerationalPool, MoveOnlyTWorks) {
    duct::core::GenerationalPool<std::unique_ptr<MoveOnlyValue>> pool;

    auto handleResult = pool.Acquire(std::make_unique<MoveOnlyValue>(17));
    ASSERT_TRUE(handleResult.IsOk()) << handleResult.GetError().Message();

    auto valueResult = pool.Resolve(handleResult.Unwrap());
    ASSERT_TRUE(valueResult.IsOk()) << valueResult.GetError().Message();
    ASSERT_NE(valueResult.Unwrap().get(), nullptr);
    EXPECT_EQ(valueResult.Unwrap().get()->value, 17);
}

TEST(GenerationalPool, AcquireThrowOnNewSlotKeepsPoolUnchanged) {
    duct::core::GenerationalPool<ThrowingMoveValue> pool;

    ThrowingMoveValue value{5};
    ThrowingMoveValue::throwOnMove = true;
    EXPECT_THROW((void)pool.Acquire(value), std::runtime_error);
    ThrowingMoveValue::throwOnMove = false;

    EXPECT_EQ(pool.GetLiveCount(), 0U);
    EXPECT_EQ(pool.GetSlotCount(), 0U);

    auto handleResult = pool.Acquire(ThrowingMoveValue{7});
    ASSERT_TRUE(handleResult.IsOk()) << handleResult.GetError().Message();
    EXPECT_EQ(handleResult.Unwrap().index, 1U);
    EXPECT_EQ(pool.GetLiveCount(), 1U);
    EXPECT_EQ(pool.GetSlotCount(), 1U);
}

TEST(GenerationalPool, AcquireThrowOnReleasedSlotRestoresFreeSlot) {
    duct::core::GenerationalPool<ThrowingMoveValue> pool;

    auto oldHandleResult = pool.Acquire(ThrowingMoveValue{1});
    ASSERT_TRUE(oldHandleResult.IsOk()) << oldHandleResult.GetError().Message();
    const duct::core::GenerationalIndex oldHandle = oldHandleResult.Unwrap();

    auto releaseResult = pool.Release(oldHandle);
    ASSERT_TRUE(releaseResult.IsOk()) << releaseResult.GetError().Message();
    EXPECT_EQ(pool.GetLiveCount(), 0U);
    EXPECT_EQ(pool.GetSlotCount(), 1U);

    ThrowingMoveValue replacement{2};
    ThrowingMoveValue::throwOnMove = true;
    EXPECT_THROW((void)pool.Acquire(replacement), std::runtime_error);
    ThrowingMoveValue::throwOnMove = false;

    EXPECT_EQ(pool.GetLiveCount(), 0U);
    EXPECT_EQ(pool.GetSlotCount(), 1U);

    auto newHandleResult = pool.Acquire(ThrowingMoveValue{3});
    ASSERT_TRUE(newHandleResult.IsOk()) << newHandleResult.GetError().Message();
    const duct::core::GenerationalIndex newHandle = newHandleResult.Unwrap();
    EXPECT_EQ(newHandle.index, oldHandle.index);
    EXPECT_NE(newHandle.generation, oldHandle.generation);
    EXPECT_EQ(pool.GetLiveCount(), 1U);
    EXPECT_EQ(pool.GetSlotCount(), 1U);
}
