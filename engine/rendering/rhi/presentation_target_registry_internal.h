#pragma once

#include "engine/core/error/result.h"
#include "engine/platform/window_id.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace duct::rhi::detail {

// Backend-private identity policy backing the public PresentationTargetHandle contract without
// exposing backend storage or lifecycle state.
struct PresentationTargetRegistryHandle {
    static constexpr std::uint32_t kInvalidIndex = 0xFFFFFFFFU;

    std::uint32_t index = kInvalidIndex;
    std::uint32_t generation = 0;

    [[nodiscard]] constexpr auto IsValid() const noexcept -> bool {
        return index != kInvalidIndex && generation != 0;
    }

    friend constexpr auto operator==(PresentationTargetRegistryHandle,
                                     PresentationTargetRegistryHandle) noexcept -> bool = default;
};

enum class PresentationTargetPacingRole : std::uint8_t {
    PrimaryFramePacer,
    Follower,
};

enum class PresentationTargetRegistryState : std::uint8_t {
    Creating,
    Live,
    Retiring,
};

struct PresentationTargetRetirementKey {
    std::uint64_t serial = 0;
    std::uint32_t index = PresentationTargetRegistryHandle::kInvalidIndex;
    std::uint32_t generation = 0;

    [[nodiscard]] constexpr auto IsValid() const noexcept -> bool {
        return serial != 0 && index != PresentationTargetRegistryHandle::kInvalidIndex &&
               generation != 0;
    }

    friend constexpr auto operator==(PresentationTargetRetirementKey,
                                     PresentationTargetRetirementKey) noexcept
        -> bool = default;
};

struct PresentationTargetRegistryRecord {
    PresentationTargetRegistryHandle handle{};
    platform::WindowId windowId{};
    PresentationTargetPacingRole pacingRole = PresentationTargetPacingRole::Follower;
    PresentationTargetRegistryState state = PresentationTargetRegistryState::Creating;
    std::uint64_t retirementSerial = 0;
    std::string debugName;
};

// Device-owned, single-threaded policy for target identity and create/retire quarantine. Native
// surfaces, swapchains, views, and synchronization remain in each backend's record storage. This
// policy prevents those storages from diverging on handle generation, WindowId uniqueness, or
// primary/follower lifetime ordering.
class PresentationTargetRegistry {
  public:
    PresentationTargetRegistry() = default;

    PresentationTargetRegistry(const PresentationTargetRegistry&) = delete;
    auto operator=(const PresentationTargetRegistry&)
        -> PresentationTargetRegistry& = delete;
    PresentationTargetRegistry(PresentationTargetRegistry&&) = delete;
    auto operator=(PresentationTargetRegistry&&)
        -> PresentationTargetRegistry& = delete;

    [[nodiscard]] auto ReserveCreation(platform::WindowId windowId,
                                       PresentationTargetPacingRole pacingRole,
                                       std::string debugName)
        -> Result<PresentationTargetRegistryHandle>;
    [[nodiscard]] auto CommitCreation(PresentationTargetRegistryHandle handle) -> Result<void>;
    [[nodiscard]] auto RollbackCreation(PresentationTargetRegistryHandle handle) -> Result<void>;

    [[nodiscard]] auto Resolve(PresentationTargetRegistryHandle handle, const char* operation) const
        -> Result<std::reference_wrapper<const PresentationTargetRegistryRecord>>;
    [[nodiscard]] auto ResolveLive(PresentationTargetRegistryHandle handle,
                                   const char* operation) const
        -> Result<std::reference_wrapper<const PresentationTargetRegistryRecord>>;

    [[nodiscard]] auto BeginRetirement(PresentationTargetRegistryHandle handle)
        -> Result<PresentationTargetRetirementKey>;
    [[nodiscard]] auto ResolveRetiring(PresentationTargetRetirementKey key,
                                       const char* operation) const
        -> Result<std::reference_wrapper<const PresentationTargetRegistryRecord>>;
    [[nodiscard]] auto CompleteRetirement(PresentationTargetRetirementKey key)
        -> Result<void>;

    [[nodiscard]] auto ValidateEmpty(const char* operation) const -> Result<void>;
    [[nodiscard]] auto TargetCount() const noexcept -> std::uint32_t { return targetCount_; }
    [[nodiscard]] auto FollowerCount() const noexcept -> std::uint32_t { return followerCount_; }
    [[nodiscard]] auto LiveTargetCount() const noexcept -> std::uint32_t;
    [[nodiscard]] auto HasLivePrimary() const noexcept -> bool;

  private:
    friend class PresentationTargetRegistryTestAccess;

    struct WindowIdHasher {
        [[nodiscard]] auto operator()(platform::WindowId id) const noexcept -> std::size_t {
            return platform::Hash(id);
        }
    };

    struct Slot {
        std::uint32_t generation = 1;
        bool permanentlyRetired = false;
        std::optional<PresentationTargetRegistryRecord> record;
    };

    [[nodiscard]] auto ResolveSlot(PresentationTargetRegistryHandle handle, const char* operation)
        -> Result<std::reference_wrapper<Slot>>;
    [[nodiscard]] auto ResolveSlot(PresentationTargetRegistryHandle handle,
                                   const char* operation) const
        -> Result<std::reference_wrapper<const Slot>>;
    [[nodiscard]] auto EraseRecordAndRecycle(std::uint32_t index, const char* operation)
        -> Result<void>;
    [[nodiscard]] auto SetGenerationForTesting(PresentationTargetRegistryHandle handle,
                                               std::uint32_t generation)
        -> Result<PresentationTargetRegistryHandle>;

    std::vector<Slot> slots_;
    std::vector<std::uint32_t> freeIndices_;
    std::unordered_map<platform::WindowId, std::uint32_t, WindowIdHasher> windowSlots_;
    std::optional<std::uint32_t> primarySlot_;
    std::uint64_t nextRetirementSerial_ = 1;
    std::uint32_t targetCount_ = 0;
    std::uint32_t followerCount_ = 0;
    bool primaryEverCommitted_ = false;
};

class PresentationTargetRegistryTestAccess {
  public:
    [[nodiscard]] static auto SetGeneration(PresentationTargetRegistry& registry,
                                            PresentationTargetRegistryHandle handle,
                                            std::uint32_t generation)
        -> Result<PresentationTargetRegistryHandle> {
        return registry.SetGenerationForTesting(handle, generation);
    }
};

} // namespace duct::rhi::detail
