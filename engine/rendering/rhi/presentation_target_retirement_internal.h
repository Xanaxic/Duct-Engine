#pragma once

#include "rhi_device.h"

#include <cstdint>
#include <span>
#include <vector>

namespace duct::rhi::detail {

// Backend-private retirement policy for presentation resources. Native Vulkan/DXGI completion
// primitives and resource payloads stay in their backend; this tracker accepts only evidence
// produced by those owners and prevents GPU-only retirement from destroying a live WSI resource.
enum class BackendPresentationWsiRetirementMode : std::uint8_t {
    AlreadyComplete,
    PollableCompletion,
    SharedPresentQueueDrain,
};

enum class BackendPresentationRetirementServiceMode : std::uint8_t {
    PollOnly,
    AllowPresentQueueDrain,
};

struct BackendPresentationRetirementId {
    std::uint64_t value = 0;

    [[nodiscard]] constexpr auto IsValid() const noexcept -> bool { return value != 0; }
    constexpr auto operator==(const BackendPresentationRetirementId&) const noexcept
        -> bool = default;
};

struct BackendPresentationResourceRetirementRequest {
    GpuProgressValue lastGpuProgress{};
    BackendPresentationWsiRetirementMode wsiMode =
        BackendPresentationWsiRetirementMode::AlreadyComplete;
    // Opaque backend-owned identity, such as a Vulkan present id/fence sequence. It is mandatory
    // only for PollableCompletion and is never interpreted by the shared tracker.
    std::uint64_t wsiCompletionIdentity = 0;
};

struct BackendPollablePresentCompletionEvidence {
    BackendPresentationRetirementId id{};
    std::uint64_t completionIdentity = 0;
};

struct BackendPresentationRetirementServiceEvidence {
    // Zero means no new GPU frontier evidence. A non-zero value must be monotonic for the device.
    GpuProgressValue completedGpuProgress{};
    std::span<const BackendPollablePresentCompletionEvidence> completedPollablePresentations{};
    // The backend sets this only after an explicit shared present-queue drain has succeeded at a
    // product-approved safe point. PollOnly rejects this evidence.
    bool sharedPresentQueueDrainCompleted = false;
};

struct BackendPresentationRetirementServiceResult {
    // Stable reservation order. Entries remain tracked and continue to appear until the backend
    // destroys native resources and calls AcknowledgeDestruction().
    std::vector<BackendPresentationRetirementId> readyForDestruction;
    std::uint32_t outstandingRetirementCount = 0;
    bool presentQueueDrainRequired = false;
};

// Device-owned, single-threaded policy. Reserve before an irreversible native/registry transition,
// then commit only after that transition occurs. The bounded queue includes reservations and
// entries already ready for destruction so no failure path can silently exceed the resource budget.
class BackendPresentationResourceRetirementTracker {
  public:
    [[nodiscard]] static auto Create(std::uint32_t maxOutstandingRetirements)
        -> Result<BackendPresentationResourceRetirementTracker>;

    BackendPresentationResourceRetirementTracker(
        const BackendPresentationResourceRetirementTracker&) = delete;
    auto operator=(const BackendPresentationResourceRetirementTracker&)
        -> BackendPresentationResourceRetirementTracker& = delete;
    BackendPresentationResourceRetirementTracker(
        BackendPresentationResourceRetirementTracker&&) noexcept = default;
    auto operator=(BackendPresentationResourceRetirementTracker&&) noexcept
        -> BackendPresentationResourceRetirementTracker& = default;

    [[nodiscard]] auto Reserve(BackendPresentationResourceRetirementRequest request)
        -> Result<BackendPresentationRetirementId>;
    [[nodiscard]] auto CommitReservation(BackendPresentationRetirementId id) -> Result<void>;
    [[nodiscard]] auto CancelReservation(BackendPresentationRetirementId id) -> Result<void>;
    [[nodiscard]] auto Service(BackendPresentationRetirementServiceMode mode,
                               BackendPresentationRetirementServiceEvidence evidence)
        -> Result<BackendPresentationRetirementServiceResult>;

    // Call only after the backend-native payload has been destroyed in its required order. This
    // method never performs destruction and never completes a public presentation-target registry.
    [[nodiscard]] auto AcknowledgeDestruction(BackendPresentationRetirementId id) -> Result<void>;

    [[nodiscard]] auto ValidateEmpty(const char* operation) const -> Result<void>;
    [[nodiscard]] auto OutstandingRetirementCount() const noexcept -> std::uint32_t;

  private:
    enum class EntryState : std::uint8_t {
        Reserved,
        WaitingForCompletion,
        ReadyForDestruction,
    };

    struct Entry {
        BackendPresentationRetirementId id{};
        BackendPresentationResourceRetirementRequest request{};
        bool gpuComplete = false;
        bool wsiComplete = false;
        EntryState state = EntryState::Reserved;
    };

    explicit BackendPresentationResourceRetirementTracker(std::uint32_t maxOutstandingRetirements)
        : maxOutstandingRetirements_(maxOutstandingRetirements) {}

    [[nodiscard]] auto FindEntry(BackendPresentationRetirementId id) noexcept -> Entry*;
    [[nodiscard]] auto FindEntry(BackendPresentationRetirementId id) const noexcept -> const Entry*;
    void RefreshEntryState(Entry& entry) noexcept;

    std::vector<Entry> entries_;
    GpuProgressValue observedCompletedGpuProgress_{};
    std::uint64_t nextRetirementId_ = 1;
    std::uint32_t maxOutstandingRetirements_ = 0;
};

} // namespace duct::rhi::detail
