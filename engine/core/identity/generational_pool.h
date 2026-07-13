#pragma once

#include "engine/core/error/result.h"

#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <limits>
#include <optional>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

namespace duct::core {

template <typename T> class GenerationalPool;

#if defined(DUCT_CORE_GENERATIONAL_POOL_TEST_ACCESS)
namespace detail {

template <typename T> struct GenerationalPoolTestAccess;

} // namespace detail
#endif

struct GenerationalIndex {
    std::uint32_t index = 0;
    std::uint32_t generation = 0;

    static constexpr auto Null() noexcept -> GenerationalIndex { return {}; }
    [[nodiscard]] constexpr bool IsNull() const noexcept { return index == 0 && generation == 0; }

    bool operator==(const GenerationalIndex&) const = default;
    bool operator!=(const GenerationalIndex&) const = default;

    struct Hash {
        [[nodiscard]] auto operator()(GenerationalIndex handle) const noexcept -> std::size_t {
            return std::hash<std::uint64_t>{}(
                (static_cast<std::uint64_t>(handle.generation) << 32) | handle.index);
        }
    };
};

inline constexpr GenerationalIndex kNullGenerationalIndex{};

/// Owner-thread generational slot pool.
///
/// The pool owns values and validates runtime-only {index,generation} handles. It deliberately
/// contains no internal synchronization; the owning registry decides thread ownership or locking.
/// Public indices are 1-based so {0,0} remains the null handle and must never be serialized as
/// persistent identity.
template <typename T> class GenerationalPool {
    static_assert(std::is_nothrow_destructible_v<T>,
                  "GenerationalPool requires nothrow destructible values");

  public:
    [[nodiscard]] auto Acquire(T value) -> Result<GenerationalIndex> {
        if (!freeList_.empty()) {
            const std::uint32_t slotIndex = freeList_.back();
            freeList_.pop_back();

            Slot& slot = slots_[slotIndex];
            try {
                slot.value.emplace(std::move(value));
            } catch (...) {
                freeList_.push_back(slotIndex);
                throw;
            }
            ++liveCount_;
            return Result<GenerationalIndex>::Ok(MakeHandle(slotIndex, slot.generation));
        }

        if (slots_.size() >= static_cast<std::size_t>(std::numeric_limits<std::uint32_t>::max())) {
            return Result<GenerationalIndex>::Err(
                ErrorCode::PoolExhausted,
                "GenerationalPool cannot allocate more public handle indices",
                duct::ErrorSubsystem::Core);
        }

        const auto slotIndex = static_cast<std::uint32_t>(slots_.size());
        slots_.push_back(Slot{});
        Slot& slot = slots_.back();
        try {
            slot.value.emplace(std::move(value));
        } catch (...) {
            slots_.pop_back();
            throw;
        }
        ++liveCount_;
        return Result<GenerationalIndex>::Ok(MakeHandle(slotIndex, slot.generation));
    }

    [[nodiscard]] auto Resolve(GenerationalIndex handle) -> Result<std::reference_wrapper<T>> {
        auto slotResult = ResolveSlot(handle);
        if (slotResult.IsErr()) {
            return Result<std::reference_wrapper<T>>::Err(std::move(slotResult).TakeError());
        }

        Slot& slot = slotResult.Unwrap().get();
        return Result<std::reference_wrapper<T>>::Ok(std::ref(*slot.value));
    }

    [[nodiscard]] auto Resolve(GenerationalIndex handle) const
        -> Result<std::reference_wrapper<const T>> {
        auto slotResult = ResolveSlot(handle);
        if (slotResult.IsErr()) {
            return Result<std::reference_wrapper<const T>>::Err(std::move(slotResult).TakeError());
        }

        const Slot& slot = slotResult.Unwrap().get();
        return Result<std::reference_wrapper<const T>>::Ok(std::cref(*slot.value));
    }

    [[nodiscard]] auto Release(GenerationalIndex handle) -> Result<void> {
        auto slotResult = ResolveSlot(handle);
        if (slotResult.IsErr()) {
            return Result<void>::Err(std::move(slotResult).TakeError());
        }

        Slot& slot = slotResult.Unwrap().get();
        const auto nextGeneration = NextGeneration(slot.generation);
        if (nextGeneration == 0) {
            return Result<void>::Err(
                ErrorCode::PoolExhausted,
                "GenerationalPool slot generation is exhausted; release would alias stale handles",
                duct::ErrorSubsystem::Core);
        }

        const std::uint32_t slotIndex = ToSlotIndex(handle.index);
        freeList_.push_back(slotIndex);
        slot.value.reset();
        slot.generation = nextGeneration;
        --liveCount_;
        return Result<void>::Ok();
    }

    [[nodiscard]] auto Contains(GenerationalIndex handle) const noexcept -> bool {
        if (handle.index == 0 || handle.generation == 0) {
            return false;
        }

        const std::uint32_t slotIndex = handle.index - 1;
        if (slotIndex >= slots_.size()) {
            return false;
        }

        const Slot& slot = slots_[slotIndex];
        return slot.value.has_value() && slot.generation == handle.generation;
    }

    [[nodiscard]] auto GetLiveCount() const noexcept -> std::size_t { return liveCount_; }
    [[nodiscard]] auto GetSlotCount() const noexcept -> std::size_t { return slots_.size(); }

  private:
#if defined(DUCT_CORE_GENERATIONAL_POOL_TEST_ACCESS)
    friend struct detail::GenerationalPoolTestAccess<T>;
#endif

    static constexpr std::uint32_t kInitialGeneration = 1;

    struct Slot {
        std::optional<T> value;
        std::uint32_t generation = kInitialGeneration;
    };

    [[nodiscard]] static constexpr auto MakeHandle(std::uint32_t slotIndex,
                                                   std::uint32_t generation) noexcept
        -> GenerationalIndex {
        return GenerationalIndex{slotIndex + 1, generation};
    }

    [[nodiscard]] static constexpr auto ToSlotIndex(std::uint32_t handleIndex) noexcept
        -> std::uint32_t {
        return handleIndex - 1;
    }

    [[nodiscard]] static constexpr auto NextGeneration(std::uint32_t generation) noexcept
        -> std::uint32_t {
        if (generation == std::numeric_limits<std::uint32_t>::max()) {
            return 0;
        }

        ++generation;
        if (generation == 0) {
            ++generation;
        }
        return generation;
    }

    [[nodiscard]] auto ResolveSlot(GenerationalIndex handle)
        -> Result<std::reference_wrapper<Slot>> {
        if (handle.IsNull()) {
            return Result<std::reference_wrapper<Slot>>::Err(ErrorCode::InvalidData,
                                                             "GenerationalPool handle is null",
                                                             duct::ErrorSubsystem::Core);
        }
        if (handle.index == 0) {
            return Result<std::reference_wrapper<Slot>>::Err(
                ErrorCode::InvalidData, "GenerationalPool handle index is zero",
                duct::ErrorSubsystem::Core);
        }
        if (handle.generation == 0) {
            return Result<std::reference_wrapper<Slot>>::Err(
                ErrorCode::InvalidData, "GenerationalPool handle generation is zero",
                duct::ErrorSubsystem::Core);
        }

        const std::uint32_t slotIndex = ToSlotIndex(handle.index);
        if (slotIndex >= slots_.size()) {
            return Result<std::reference_wrapper<Slot>>::Err(
                ErrorCode::InvalidData, "GenerationalPool handle index is out of range",
                duct::ErrorSubsystem::Core);
        }

        Slot& slot = slots_[slotIndex];
        if (!slot.value.has_value()) {
            return Result<std::reference_wrapper<Slot>>::Err(
                ErrorCode::InvalidData, "GenerationalPool handle refers to a released slot",
                duct::ErrorSubsystem::Core);
        }
        if (slot.generation != handle.generation) {
            return Result<std::reference_wrapper<Slot>>::Err(
                ErrorCode::InvalidData, "GenerationalPool handle generation mismatch",
                duct::ErrorSubsystem::Core);
        }

        return Result<std::reference_wrapper<Slot>>::Ok(std::ref(slot));
    }

    [[nodiscard]] auto ResolveSlot(GenerationalIndex handle) const
        -> Result<std::reference_wrapper<const Slot>> {
        if (handle.IsNull()) {
            return Result<std::reference_wrapper<const Slot>>::Err(
                ErrorCode::InvalidData, "GenerationalPool handle is null",
                duct::ErrorSubsystem::Core);
        }
        if (handle.index == 0) {
            return Result<std::reference_wrapper<const Slot>>::Err(
                ErrorCode::InvalidData, "GenerationalPool handle index is zero",
                duct::ErrorSubsystem::Core);
        }
        if (handle.generation == 0) {
            return Result<std::reference_wrapper<const Slot>>::Err(
                ErrorCode::InvalidData, "GenerationalPool handle generation is zero",
                duct::ErrorSubsystem::Core);
        }

        const std::uint32_t slotIndex = ToSlotIndex(handle.index);
        if (slotIndex >= slots_.size()) {
            return Result<std::reference_wrapper<const Slot>>::Err(
                ErrorCode::InvalidData, "GenerationalPool handle index is out of range",
                duct::ErrorSubsystem::Core);
        }

        const Slot& slot = slots_[slotIndex];
        if (!slot.value.has_value()) {
            return Result<std::reference_wrapper<const Slot>>::Err(
                ErrorCode::InvalidData, "GenerationalPool handle refers to a released slot",
                duct::ErrorSubsystem::Core);
        }
        if (slot.generation != handle.generation) {
            return Result<std::reference_wrapper<const Slot>>::Err(
                ErrorCode::InvalidData, "GenerationalPool handle generation mismatch",
                duct::ErrorSubsystem::Core);
        }

        return Result<std::reference_wrapper<const Slot>>::Ok(std::cref(slot));
    }

#if defined(DUCT_CORE_GENERATIONAL_POOL_TEST_ACCESS)
    [[nodiscard]] auto SetSlotGenerationForTesting(GenerationalIndex handle,
                                                   std::uint32_t generation)
        -> Result<GenerationalIndex> {
        auto slotResult = ResolveSlot(handle);
        if (slotResult.IsErr()) {
            return Result<GenerationalIndex>::Err(std::move(slotResult).TakeError());
        }
        if (generation == 0) {
            return Result<GenerationalIndex>::Err(
                ErrorCode::InvalidData, "GenerationalPool test generation must be non-zero",
                duct::ErrorSubsystem::Core);
        }

        Slot& slot = slotResult.Unwrap().get();
        slot.generation = generation;
        return Result<GenerationalIndex>::Ok(GenerationalIndex{handle.index, generation});
    }
#endif

    std::deque<Slot> slots_;
    std::vector<std::uint32_t> freeList_;
    std::size_t liveCount_ = 0;
};

#if defined(DUCT_CORE_GENERATIONAL_POOL_TEST_ACCESS)
namespace detail {

template <typename T> struct GenerationalPoolTestAccess {
    [[nodiscard]] static auto SetSlotGeneration(GenerationalPool<T>& pool, GenerationalIndex handle,
                                                std::uint32_t generation)
        -> Result<GenerationalIndex> {
        return pool.SetSlotGenerationForTesting(handle, generation);
    }
};

} // namespace detail
#endif

} // namespace duct::core
