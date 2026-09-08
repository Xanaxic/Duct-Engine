#pragma once

#include "rhi_device.h"

#include <cstdint>
#include <span>
#include <vector>

namespace duct::rhi::detail {

// Backend-private retirement policy for presentation resources. Native Vulkan/DXGI completion
// primitives and resource payloads stay in their backend; this tracker accepts only evidence
// produced by those owners and prevents GPU-only retirement from destroying a live WSI resource.
enum class WsiRetirementMode : std::uint8_t {
    AlreadyComplete,
    PollableCompletion,
    SharedPresentQueueDrain,
};

enum class PresentationRetirementMode : std::uint8_t {
    PollOnly,
    AllowPresentQueueDrain,
};

struct PresentationRetirementId {
    std::uint64_t value = 0;

    [[nodiscard]] constexpr auto IsValid() const noexcept -> bool { return value != 0; }
    constexpr auto operator==(const PresentationRetirementId&) const noexcept
        -> bool = default;
};

struct PresentationRetirementRequest {
    GpuProgressValue lastGpuProgress{};
    WsiRetirementMode wsiMode =
        WsiRetirementMode::AlreadyComplete;
    // Opaque backend-owned identity, such as a Vulkan present id/fence sequence. It is mandatory
    // only for PollableCompletion and is never interpreted by the shared tracker.
    std::uint64_t wsiCompletionIdentity = 0;
};

struct PresentCompletionEvidence {
    PresentationRetirementId id{};
    std::uint64_t completionIdentity = 0;
};

struct PresentationRetirementEvidence {
    // Zero means no new GPU frontier evidence. A non-zero value must be monotonic for the device.
    GpuProgressValue completedGpuProgress{};
    std::span<const PresentCompletionEvidence> completedPollablePresentations{};
    // The backend sets this only after an explicit shared present-queue drain has succeeded at a
    // product-approved safe point. PollOnly rejects this evidence.
    bool sharedPresentQueueDrainCompleted = false;
};

struct PresentationRetirementStatus {
    // Stable reservation order. Entries remain tracked and continue to appear until the backend
    // destroys native resources and calls AcknowledgeDestruction().
    std::vector<PresentationRetirementId> readyForDestruction;
    std::uint32_t outstandingRetirementCount = 0;
    bool presentQueueDrainRequired = false;
};

// Device-owned, single-threaded policy. Reserve before an irreversible native/registry transition,
// then commit only after that transition occurs. The bounded queue includes reservations and
// entries already ready for destruction so no failure path can silently exceed the resource budget.
class PresentationRetirementTracker {
  public:
    [[nodiscard]] static auto Create(std::uint32_t maxOutstandingRetirements)
        -> Result<PresentationRetirementTracker>;

    PresentationRetirementTracker(
        const PresentationRetirementTracker&) = delete;
    auto operator=(const PresentationRetirementTracker&)
        -> PresentationRetirementTracker& = delete;
    PresentationRetirementTracker(
        PresentationRetirementTracker&&) noexcept = default;
    auto operator=(PresentationRetirementTracker&&) noexcept
        -> PresentationRetirementTracker& = default;

    [[nodiscard]] auto Reserve(PresentationRetirementRequest request)
        -> Result<PresentationRetirementId>;
    [[nodiscard]] auto CommitReservation(PresentationRetirementId id) -> Result<void>;
    [[nodiscard]] auto CancelReservation(PresentationRetirementId id) -> Result<void>;
    [[nodiscard]] auto Service(PresentationRetirementMode mode,
                               PresentationRetirementEvidence evidence)
        -> Result<PresentationRetirementStatus>;

    // Call only after the backend-native payload has been destroyed in its required order. This
    // method never performs destruction and never completes a public presentation-target registry.
    [[nodiscard]] auto AcknowledgeDestruction(PresentationRetirementId id) -> Result<void>;

    [[nodiscard]] auto ValidateEmpty(const char* operation) const -> Result<void>;
    [[nodiscard]] auto OutstandingRetirementCount() const noexcept -> std::uint32_t;

  private:
    enum class EntryState : std::uint8_t {
        Reserved,
        WaitingForCompletion,
        ReadyForDestruction,
    };

    struct Entry {
        PresentationRetirementId id{};
        PresentationRetirementRequest request{};
        bool gpuComplete = false;
        bool wsiComplete = false;
        EntryState state = EntryState::Reserved;
    };

    explicit PresentationRetirementTracker(std::uint32_t maxOutstandingRetirements)
        : maxOutstandingRetirements_(maxOutstandingRetirements) {}

    [[nodiscard]] auto FindEntry(PresentationRetirementId id) noexcept -> Entry*;
    [[nodiscard]] auto FindEntry(PresentationRetirementId id) const noexcept -> const Entry*;
    void RefreshEntryState(Entry& entry) noexcept;

    std::vector<Entry> entries_;
    GpuProgressValue observedCompletedGpuProgress_{};
    std::uint64_t nextRetirementId_ = 1;
    std::uint32_t maxOutstandingRetirements_ = 0;
};

} // namespace duct::rhi::detail
