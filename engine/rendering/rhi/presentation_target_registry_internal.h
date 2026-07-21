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

// Backend-private identity used while RHI v2 remains the only public frame protocol. The public
// v3 handle is introduced only by the atomic cutover; backend registries keep the same scoped,
// generation-checked semantics.
struct BackendPresentationTargetHandle {
    static constexpr std::uint32_t kInvalidIndex = 0xFFFFFFFFU;

    std::uint32_t index = kInvalidIndex;
    std::uint32_t generation = 0;

    [[nodiscard]] constexpr auto IsValid() const noexcept -> bool {
        return index != kInvalidIndex && generation != 0;
    }

    friend constexpr auto operator==(BackendPresentationTargetHandle,
                                     BackendPresentationTargetHandle) noexcept -> bool = default;
};

enum class BackendPresentationTargetPacingRole : std::uint8_t {
    PrimaryFramePacer,
    Follower,
};

enum class BackendPresentationTargetRegistryState : std::uint8_t {
    Creating,
    Live,
    Retiring,
};

struct BackendPresentationTargetRetirementKey {
    std::uint64_t serial = 0;
    std::uint32_t index = BackendPresentationTargetHandle::kInvalidIndex;
    std::uint32_t generation = 0;

    [[nodiscard]] constexpr auto IsValid() const noexcept -> bool {
        return serial != 0 && index != BackendPresentationTargetHandle::kInvalidIndex &&
               generation != 0;
    }

    friend constexpr auto operator==(BackendPresentationTargetRetirementKey,
                                     BackendPresentationTargetRetirementKey) noexcept
        -> bool = default;
};

struct BackendPresentationTargetRegistryRecord {
    BackendPresentationTargetHandle handle{};
    platform::WindowId windowId{};
    BackendPresentationTargetPacingRole pacingRole = BackendPresentationTargetPacingRole::Follower;
    BackendPresentationTargetRegistryState state = BackendPresentationTargetRegistryState::Creating;
    std::uint64_t retirementSerial = 0;
    std::string debugName;
};

// Device-owned, single-threaded policy for target identity and create/retire quarantine. Native
// surfaces, swapchains, views, and synchronization remain in each backend's record storage. This
// policy prevents those storages from diverging on handle generation, WindowId uniqueness, or
// primary/follower lifetime ordering.
class BackendPresentationTargetRegistry {
  public:
    BackendPresentationTargetRegistry() = default;

    BackendPresentationTargetRegistry(const BackendPresentationTargetRegistry&) = delete;
    auto operator=(const BackendPresentationTargetRegistry&)
        -> BackendPresentationTargetRegistry& = delete;
    BackendPresentationTargetRegistry(BackendPresentationTargetRegistry&&) = delete;
    auto operator=(BackendPresentationTargetRegistry&&)
        -> BackendPresentationTargetRegistry& = delete;

    [[nodiscard]] auto ReserveCreation(platform::WindowId windowId,
                                       BackendPresentationTargetPacingRole pacingRole,
                                       std::string debugName)
        -> Result<BackendPresentationTargetHandle>;
    [[nodiscard]] auto CommitCreation(BackendPresentationTargetHandle handle) -> Result<void>;
    [[nodiscard]] auto RollbackCreation(BackendPresentationTargetHandle handle) -> Result<void>;

    [[nodiscard]] auto Resolve(BackendPresentationTargetHandle handle, const char* operation) const
        -> Result<std::reference_wrapper<const BackendPresentationTargetRegistryRecord>>;
    [[nodiscard]] auto ResolveLive(BackendPresentationTargetHandle handle,
                                   const char* operation) const
        -> Result<std::reference_wrapper<const BackendPresentationTargetRegistryRecord>>;

    [[nodiscard]] auto BeginRetirement(BackendPresentationTargetHandle handle)
        -> Result<BackendPresentationTargetRetirementKey>;
    [[nodiscard]] auto ResolveRetiring(BackendPresentationTargetRetirementKey key,
                                       const char* operation) const
        -> Result<std::reference_wrapper<const BackendPresentationTargetRegistryRecord>>;
    [[nodiscard]] auto CompleteRetirement(BackendPresentationTargetRetirementKey key)
        -> Result<void>;

    [[nodiscard]] auto ValidateEmpty(const char* operation) const -> Result<void>;
    [[nodiscard]] auto TargetCount() const noexcept -> std::uint32_t { return targetCount_; }
    [[nodiscard]] auto FollowerCount() const noexcept -> std::uint32_t { return followerCount_; }
    [[nodiscard]] auto LiveTargetCount() const noexcept -> std::uint32_t;
    [[nodiscard]] auto HasLivePrimary() const noexcept -> bool;

  private:
    friend class BackendPresentationTargetRegistryTestAccess;

    struct WindowIdHasher {
        [[nodiscard]] auto operator()(platform::WindowId id) const noexcept -> std::size_t {
            return platform::Hash(id);
        }
    };

    struct Slot {
        std::uint32_t generation = 1;
        bool permanentlyRetired = false;
        std::optional<BackendPresentationTargetRegistryRecord> record;
    };

    [[nodiscard]] auto ResolveSlot(BackendPresentationTargetHandle handle, const char* operation)
        -> Result<std::reference_wrapper<Slot>>;
    [[nodiscard]] auto ResolveSlot(BackendPresentationTargetHandle handle,
                                   const char* operation) const
        -> Result<std::reference_wrapper<const Slot>>;
    [[nodiscard]] auto EraseRecordAndRecycle(std::uint32_t index, const char* operation)
        -> Result<void>;
    [[nodiscard]] auto SetGenerationForTesting(BackendPresentationTargetHandle handle,
                                               std::uint32_t generation)
        -> Result<BackendPresentationTargetHandle>;

    std::vector<Slot> slots_;
    std::vector<std::uint32_t> freeIndices_;
    std::unordered_map<platform::WindowId, std::uint32_t, WindowIdHasher> windowSlots_;
    std::optional<std::uint32_t> primarySlot_;
    std::uint64_t nextRetirementSerial_ = 1;
    std::uint32_t targetCount_ = 0;
    std::uint32_t followerCount_ = 0;
    bool primaryEverCommitted_ = false;
};

class BackendPresentationTargetRegistryTestAccess {
  public:
    [[nodiscard]] static auto SetGeneration(BackendPresentationTargetRegistry& registry,
                                            BackendPresentationTargetHandle handle,
                                            std::uint32_t generation)
        -> Result<BackendPresentationTargetHandle> {
        return registry.SetGenerationForTesting(handle, generation);
    }
};

} // namespace duct::rhi::detail
