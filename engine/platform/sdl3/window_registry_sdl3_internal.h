#pragma once

#include "engine/core/error/result.h"
#include "engine/platform/sdl3/resize_event_policy_sdl3_internal.h"
#include "engine/platform/window_id.h"

#include <SDL3/SDL_video.h>

#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <optional>
#include <unordered_map>
#include <vector>

namespace duct::platform::detail {

enum class SdlWindowLifecycle : std::uint8_t {
    Live,
    Retiring,
};

struct SdlWindowRegistryRecord {
    WindowId id{};
    SDL_Window* window = nullptr;
    SDL_WindowID sdlId = 0;
    std::uint64_t creationTimestampNs = 0;
    std::uint64_t creationPollEpoch = 0;
    SdlWindowLifecycle lifecycle = SdlWindowLifecycle::Live;
#if !defined(_WIN32)
    SdlResizeEventPolicy resizePolicy{};
#endif
};

enum class SdlWindowEventLookupStatus : std::uint8_t {
    Live,
    Unknown,
    Retired,
    PredatesLiveWindow,
    AmbiguousAfterReuse,
};

struct SdlWindowEventLookup {
    SdlWindowEventLookupStatus status = SdlWindowEventLookupStatus::Unknown;
    WindowId windowId{};
};

class SdlWindowRegistryTestAccess;

/// Platform-owner-thread registry for SDL native-window identities.
///
/// SDL_WindowID may be reused by SDL. The registry therefore combines a generational WindowId,
/// native event timestamps, and one-poll-epoch tombstones before an event can target a live lease.
/// The class is intentionally backend-private; SDL identity never crosses the Platform API.
class SdlWindowRegistry {
  public:
    [[nodiscard]] auto Register(SDL_Window* window, SDL_WindowID sdlId,
                                std::uint64_t creationTimestampNs) -> Result<WindowId>;

    [[nodiscard]] auto Resolve(WindowId id)
        -> Result<std::reference_wrapper<SdlWindowRegistryRecord>>;
    [[nodiscard]] auto Resolve(WindowId id) const
        -> Result<std::reference_wrapper<const SdlWindowRegistryRecord>>;
    [[nodiscard]] auto ResolveLive(WindowId id)
        -> Result<std::reference_wrapper<SdlWindowRegistryRecord>>;
    [[nodiscard]] auto ResolveLive(WindowId id) const
        -> Result<std::reference_wrapper<const SdlWindowRegistryRecord>>;
    [[nodiscard]] auto MatchesLive(WindowId id, const SDL_Window* window) const noexcept -> bool;

    [[nodiscard]] auto BeginRetirement(WindowId id, std::uint64_t timestampNs) -> Result<void>;
    [[nodiscard]] auto Release(WindowId id, std::uint64_t timestampNs) -> Result<void>;

    [[nodiscard]] auto ClassifyEvent(SDL_WindowID sdlId, std::uint64_t eventTimestampNs) const
        -> Result<SdlWindowEventLookup>;

    /// Advances the epoch only after Platform::PollEvents completes successfully. Tombstones
    /// retired in the previous epoch are purged after that poll has had a chance to discard them.
    [[nodiscard]] auto CompleteSuccessfulPoll() -> Result<void>;

    [[nodiscard]] auto GetLiveCount() const noexcept -> std::size_t { return liveCount_; }
    [[nodiscard]] auto GetLeaseCount() const noexcept -> std::size_t { return leaseCount_; }
    [[nodiscard]] auto GetSlotCount() const noexcept -> std::size_t { return slots_.size(); }
    [[nodiscard]] auto GetTombstoneCount() const noexcept -> std::size_t {
        return tombstonesBySdlId_.size();
    }
    [[nodiscard]] auto GetPermanentlyRetiredSlotCount() const noexcept -> std::size_t {
        return permanentlyRetiredSlotCount_;
    }
    [[nodiscard]] auto GetPollEpoch() const noexcept -> std::uint64_t { return pollEpoch_; }

    template <typename Visitor> void ForEachLive(Visitor&& visitor) {
        for (auto& slot : slots_) {
            if (slot.record.has_value() && slot.record->lifecycle == SdlWindowLifecycle::Live) {
                visitor(*slot.record);
            }
        }
    }

  private:
    friend class SdlWindowRegistryTestAccess;

    static constexpr std::uint32_t kInitialGeneration = 1;

    struct Slot {
        std::optional<SdlWindowRegistryRecord> record;
        std::uint32_t generation = kInitialGeneration;
        bool permanentlyRetired = false;
    };

    struct Tombstone {
        WindowId retiredId{};
        std::uint64_t retirementTimestampNs = 0;
        std::uint64_t retirementPollEpoch = 0;
    };

    [[nodiscard]] auto ResolveSlot(WindowId id) -> Result<std::reference_wrapper<Slot>>;
    [[nodiscard]] auto ResolveSlot(WindowId id) const -> Result<std::reference_wrapper<const Slot>>;
    void RemoveLiveMappings(const SdlWindowRegistryRecord& record) noexcept;
    void RecordTombstone(const SdlWindowRegistryRecord& record, std::uint64_t timestampNs);
    [[nodiscard]] auto SetGenerationForTesting(WindowId id, std::uint32_t generation)
        -> Result<WindowId>;

    std::deque<Slot> slots_;
    std::vector<std::uint32_t> freeSlots_;
    std::unordered_map<SDL_WindowID, WindowId> liveBySdlId_;
    std::unordered_map<SDL_Window*, WindowId> liveByWindow_;
    std::unordered_map<SDL_WindowID, Tombstone> tombstonesBySdlId_;
    std::size_t liveCount_ = 0;
    std::size_t leaseCount_ = 0;
    std::size_t permanentlyRetiredSlotCount_ = 0;
    std::uint64_t pollEpoch_ = 0;
};

class SdlWindowRegistryTestAccess {
  public:
    [[nodiscard]] static auto SetGeneration(SdlWindowRegistry& registry, WindowId id,
                                            std::uint32_t generation) -> Result<WindowId> {
        return registry.SetGenerationForTesting(id, generation);
    }
};

} // namespace duct::platform::detail
