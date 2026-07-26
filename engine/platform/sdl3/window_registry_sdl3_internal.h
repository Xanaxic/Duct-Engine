#pragma once

#include "engine/core/error/result.h"
#include "engine/platform/sdl3/resize_event_policy_sdl3_internal.h"
#include "engine/platform/window_id.h"
#include "engine/platform/window_types.h"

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
    std::optional<WindowId> parent;
    // Last actual virtual-desktop origin observed in SDL event order. Lazily initialized from
    // SDL_GetWindowPosition on backends whose capability contract supports desktop pointer data.
    std::optional<WindowLogicalPosition> desktopLogicalOrigin = std::nullopt;
#if !defined(_WIN32)
    SdlResizeEventPolicy resizePolicy{};
#endif
};

struct SdlWindowParentChange {
    WindowId childId{};
    std::optional<WindowId> previousParent;
    std::optional<WindowId> requestedParent;
    SDL_Window* childWindow = nullptr;
    SDL_Window* previousParentWindow = nullptr;
    SDL_Window* requestedParentWindow = nullptr;
};

struct SdlWindowChildSnapshot {
    WindowId id{};
    SDL_Window* window = nullptr;
    SdlWindowLifecycle lifecycle = SdlWindowLifecycle::Live;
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

/// Process-lifetime generation state for registries created by successive Platform owners.
/// A bare WindowId must never alias a window from a later Platform lifetime.
class SdlWindowGenerationDomain {
  public:
    SdlWindowGenerationDomain() = default;
    SdlWindowGenerationDomain(const SdlWindowGenerationDomain&) = delete;
    auto operator=(const SdlWindowGenerationDomain&) -> SdlWindowGenerationDomain& = delete;
    SdlWindowGenerationDomain(SdlWindowGenerationDomain&&) = delete;
    auto operator=(SdlWindowGenerationDomain&&) -> SdlWindowGenerationDomain& = delete;

    [[nodiscard]] auto GenerationForSlot(std::uint32_t slotIndex) -> Result<std::uint32_t>;
    [[nodiscard]] auto Advance(std::uint32_t slotIndex, std::uint32_t currentGeneration) noexcept
        -> bool;

  private:
    std::vector<std::uint32_t> generations_;
};

/// Platform-owner-thread registry for SDL native-window identities.
///
/// SDL_WindowID may be reused by SDL. The registry therefore combines a generational WindowId,
/// native event timestamps, and one-poll-epoch tombstones before an event can target a live lease.
/// The class is intentionally backend-private; SDL identity never crosses the Platform API.
class SdlWindowRegistry {
  public:
    explicit SdlWindowRegistry(SdlWindowGenerationDomain* generationDomain = nullptr) noexcept;
    ~SdlWindowRegistry();

    SdlWindowRegistry(const SdlWindowRegistry&) = delete;
    auto operator=(const SdlWindowRegistry&) -> SdlWindowRegistry& = delete;
    SdlWindowRegistry(SdlWindowRegistry&&) = delete;
    auto operator=(SdlWindowRegistry&&) -> SdlWindowRegistry& = delete;

    [[nodiscard]] auto Register(SDL_Window* window, SDL_WindowID sdlId,
                                std::uint64_t creationTimestampNs,
                                std::optional<WindowId> parent = std::nullopt) -> Result<WindowId>;

    [[nodiscard]] auto Resolve(WindowId id)
        -> Result<std::reference_wrapper<SdlWindowRegistryRecord>>;
    [[nodiscard]] auto Resolve(WindowId id) const
        -> Result<std::reference_wrapper<const SdlWindowRegistryRecord>>;
    [[nodiscard]] auto ResolveLive(WindowId id)
        -> Result<std::reference_wrapper<SdlWindowRegistryRecord>>;
    [[nodiscard]] auto ResolveLive(WindowId id) const
        -> Result<std::reference_wrapper<const SdlWindowRegistryRecord>>;
    [[nodiscard]] auto ResolveLiveWindow(const SDL_Window* window) const -> Result<WindowId>;
    [[nodiscard]] auto MatchesLease(WindowId id, const SDL_Window* window) const noexcept -> bool;
    [[nodiscard]] auto MatchesLive(WindowId id, const SDL_Window* window) const noexcept -> bool;

    [[nodiscard]] auto PrepareParentChange(WindowId child, std::optional<WindowId> parent) const
        -> Result<SdlWindowParentChange>;
    [[nodiscard]] auto CommitParentChange(const SdlWindowParentChange& change) noexcept -> bool;
    [[nodiscard]] auto FindFirstChild(WindowId parent) const noexcept
        -> std::optional<SdlWindowChildSnapshot>;
    [[nodiscard]] auto ClearParentForDestruction(WindowId child, WindowId expectedParent) noexcept
        -> bool;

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
    friend class SdlWindowGenerationDomain;

    static constexpr std::uint32_t kInitialGeneration = 1;

    struct Slot {
        std::optional<SdlWindowRegistryRecord> record = std::nullopt;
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
    SdlWindowGenerationDomain* generationDomain_ = nullptr;
};

class SdlWindowRegistryTestAccess {
  public:
    [[nodiscard]] static auto SetGeneration(SdlWindowRegistry& registry, WindowId id,
                                            std::uint32_t generation) -> Result<WindowId> {
        return registry.SetGenerationForTesting(id, generation);
    }
};

} // namespace duct::platform::detail
