#pragma once

#include "presentation_target_registry_internal.h"
#include "rhi_device.h"

#include <cstdint>
#include <span>
#include <vector>

namespace duct::rhi::detail {

// Backend-private retirement policy used while RHI v2 remains the only public/product frame
// protocol. Native Vulkan/DXGI completion primitives stay in their backend; this tracker accepts
// only evidence produced by those owners and prevents GPU-only retirement from destroying a live
// presentation resource.
enum class BackendPresentationWsiRetirementMode : std::uint8_t {
    AlreadyComplete,
    PollableCompletion,
    SharedPresentQueueDrain,
};

enum class BackendPresentationRetirementServiceMode : std::uint8_t {
    PollOnly,
    AllowPresentQueueDrain,
};

struct BackendPresentationTargetRetirementRequest {
    BackendPresentationTargetRetirementKey key{};
    GpuProgressValue lastGpuProgress{};
    BackendPresentationWsiRetirementMode wsiMode =
        BackendPresentationWsiRetirementMode::AlreadyComplete;
    // Opaque backend-owned identity, such as a Vulkan present id/fence sequence. It is mandatory
    // only for PollableCompletion and is never interpreted by the shared tracker.
    std::uint64_t wsiCompletionIdentity = 0;
};

struct BackendPollablePresentCompletionEvidence {
    BackendPresentationTargetRetirementKey key{};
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
    // Stable enqueue order. Entries remain tracked and continue to appear until the backend
    // destroys native resources and calls AcknowledgeDestruction().
    std::vector<BackendPresentationTargetRetirementKey> readyForDestruction;
    std::uint32_t outstandingTicketCount = 0;
    bool presentQueueDrainRequired = false;
};

// Device-owned, single-threaded policy. The bounded queue includes entries already ready for
// destruction so a stalled native destroy/registry completion path cannot silently exceed budget.
class BackendPresentationTargetRetirementTracker {
  public:
    [[nodiscard]] static auto Create(std::uint32_t maxOutstandingTickets)
        -> Result<BackendPresentationTargetRetirementTracker>;

    BackendPresentationTargetRetirementTracker(const BackendPresentationTargetRetirementTracker&) =
        delete;
    auto operator=(const BackendPresentationTargetRetirementTracker&)
        -> BackendPresentationTargetRetirementTracker& = delete;
    BackendPresentationTargetRetirementTracker(
        BackendPresentationTargetRetirementTracker&&) noexcept = default;
    auto operator=(BackendPresentationTargetRetirementTracker&&) noexcept
        -> BackendPresentationTargetRetirementTracker& = default;

    [[nodiscard]] auto Enqueue(BackendPresentationTargetRetirementRequest request) -> Result<void>;
    [[nodiscard]] auto Service(BackendPresentationRetirementServiceMode mode,
                               BackendPresentationRetirementServiceEvidence evidence)
        -> Result<BackendPresentationRetirementServiceResult>;

    // Call only after backend-native views/framebuffers, swapchain, and surface have been destroyed
    // in that order. This method never performs destruction and never completes the registry key.
    [[nodiscard]] auto AcknowledgeDestruction(BackendPresentationTargetRetirementKey key)
        -> Result<void>;

    [[nodiscard]] auto ValidateEmpty(const char* operation) const -> Result<void>;
    [[nodiscard]] auto OutstandingTicketCount() const noexcept -> std::uint32_t;

  private:
    enum class EntryState : std::uint8_t {
        WaitingForCompletion,
        ReadyForDestruction,
    };

    struct Entry {
        BackendPresentationTargetRetirementRequest request{};
        bool gpuComplete = false;
        bool wsiComplete = false;
        EntryState state = EntryState::WaitingForCompletion;
    };

    explicit BackendPresentationTargetRetirementTracker(std::uint32_t maxOutstandingTickets)
        : maxOutstandingTickets_(maxOutstandingTickets) {}

    [[nodiscard]] auto FindEntry(BackendPresentationTargetRetirementKey key) noexcept -> Entry*;
    [[nodiscard]] auto FindEntry(BackendPresentationTargetRetirementKey key) const noexcept
        -> const Entry*;
    void RefreshEntryState(Entry& entry) noexcept;

    std::vector<Entry> entries_;
    GpuProgressValue observedCompletedGpuProgress_{};
    std::uint32_t maxOutstandingTickets_ = 0;
};

} // namespace duct::rhi::detail
