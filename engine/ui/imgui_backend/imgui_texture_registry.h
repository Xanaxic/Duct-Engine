#pragma once

// ImGuiTextureRegistry — backend-owned mapping from a stable, opaque UiTextureId
// to GPU resources (texture + sampler) and their per-frame-slot bind groups.
//
// Rationale (spec §1.1 / §E1):
//   - ImGui's ImTextureID only ever stores a small backend id (never a raw RHI
//     handle).  The registry resolves that id, validates its generation, and
//     binds the bind group belonging to the *current* frame slot at draw time.
//   - Each registered texture owns `framesInFlight` bind groups.  A texture
//     swap (resize / content change) refreshes ONLY the bind group of the
//     current (safe) frame slot; bind groups that may still be referenced by
//     an in-flight command list are never updated or freed in place.  Other slots
//     are refreshed lazily the next time they become current.
//   - v0 descriptor budget is fixed and enforced: the registry is created with a
//     hard `maxTextures` ceiling (default E7 = 3: font + viewport + icon atlas),
//     so at most `framesInFlight * maxTextures` bind groups ever exist. A
//     logically unregistered texture continues to consume that budget until
//     the render lifecycle retires its final real draw.
//     Register() returns DescriptorPoolExhausted past the ceiling rather than
//     silently growing the pool.  Callers raise the ceiling explicitly through
//     ImGuiBackendDesc::textureBudget before initialization.
//
// All fallible operations return Result<T>; there is no silent fallback.

#include "engine/core/error/result.h"
#include "engine/rendering/rhi/rhi_handles.h"
#include "engine/ui/ui_runtime/ui_resource_handles.h"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace duct::rhi {
class RHIDevice;
} // namespace duct::rhi

namespace duct::imgui_backend {

using UiTextureHandle = ui_runtime::UiTextureHandle;

namespace detail {
struct ImGuiTextureRegistryTestAccess;
}

class ImGuiTextureRegistry {
  public:
    ImGuiTextureRegistry() noexcept = default;
    ~ImGuiTextureRegistry();

    ImGuiTextureRegistry(const ImGuiTextureRegistry&) = delete;
    auto operator=(const ImGuiTextureRegistry&) -> ImGuiTextureRegistry& = delete;
    ImGuiTextureRegistry(ImGuiTextureRegistry&&) = delete;
    auto operator=(ImGuiTextureRegistry&&) -> ImGuiTextureRegistry& = delete;

    // Initialise against a device.  `framesInFlight` fixes how many descriptor
    // sets each registered texture owns; it must match the RHI
    // FrameResourceContext.framesInFlight and be >= 1.  `maxTextures` is the hard
    // budget ceiling on simultaneously-live UiTextureIds.  The default backend
    // descriptor passes the E7 budget of 3: font + viewport + icon atlas.  A
    // single shared bind group layout (one combined image+sampler binding) is
    // created here; the global descriptor pool must accommodate
    // `framesInFlight * maxTextures` sets.
    [[nodiscard]] auto Initialize(rhi::RHIDevice& device, std::uint32_t framesInFlight,
                                  std::uint32_t maxTextures) -> Result<void>;

    // E7 descriptor budget: font atlas + viewport texture + editor icon atlas.
    static constexpr std::uint32_t kMaxUiTexturesE7 = 3;

    // Register a new texture+sampler pair, returning a stable UiTextureId.
    // Allocates `framesInFlight` bind groups and points all of them at the
    // given resources (safe: nothing is in flight at registration time).
    // Returns Err(DescriptorPoolExhausted) once the fixed `maxTextures` budget
    // would be exceeded — the registry never silently grows the descriptor pool.
    [[nodiscard]] auto Register(rhi::TextureHandle texture, rhi::SamplerHandle sampler)
        -> Result<UiTextureHandle>;

    // Point an existing id at a new texture+sampler while retaining the
    // per-current-slot update policy used by dynamic content.
    // Updates ONLY the bind group for `currentFrameSlot`; all other slots are
    // marked dirty and refreshed lazily when they next become current via
    // ResolveForFrame.  Never touches a bind group that an in-flight command
    // list may still reference.  Returns Err on stale id / generation mismatch.
    [[nodiscard]] auto Update(UiTextureHandle id, rhi::TextureHandle texture,
                              rhi::SamplerHandle sampler, std::uint32_t currentFrameSlot)
        -> Result<void>;

    // Replace every descriptor slot after the caller has drained all submitted
    // frames. This is the only replacement API suitable for destroying the
    // previous texture immediately after a successful call.
    [[nodiscard]] auto ReplaceAllSlotsAfterDrain(UiTextureHandle id, rhi::TextureHandle texture,
                                                 rhi::SamplerHandle sampler) -> Result<void>;

    // Resolve an id to the bind group to bind for `currentFrameSlot`.  If
    // that slot is dirty (its resources changed while it was in flight), it is
    // refreshed here before being returned.  Returns Err on stale id /
    // generation mismatch / out-of-range slot.
    [[nodiscard]] auto ResolveForFrame(UiTextureHandle id, std::uint32_t currentFrameSlot,
                                       std::uint64_t renderFrameSerial)
        -> Result<rhi::BindGroupHandle>;

    // Invalidate a public handle immediately, then retain its physical
    // descriptors until the lifecycle-published retirement frontier proves its
    // last real draw is no longer in flight. Callers never provide a serial.
    [[nodiscard]] auto RequestUnregister(UiTextureHandle id) -> Result<void>;

    // Consume the monotonic frontier published by RenderFrameLifecycle. A
    // zero, duplicate, or regression serial is a lifecycle contract violation
    // and terminates rather than risking premature descriptor reuse.
    void NotifyRenderFrameRetired(std::uint64_t renderFrameSerial) noexcept;
    // Remove references recorded by one frame that never reached GPU submission.
    // This is exact and does not change the GPU retirement frontier.
    void NotifyRenderFrameCanceled(std::uint64_t renderFrameSerial) noexcept;

    // The bind group layout used for all UI textures (for pipeline layout creation).
    [[nodiscard]] auto GetBindGroupLayout() const noexcept -> rhi::BindGroupLayoutHandle {
        return layout_;
    }

    [[nodiscard]] auto GetFramesInFlight() const noexcept -> std::uint32_t {
        return framesInFlight_;
    }

    // Release all bind groups and the layout.  Idempotent.
    void Shutdown() noexcept;

  private:
    friend struct detail::ImGuiTextureRegistryTestAccess;

    struct Entry {
        rhi::TextureHandle texture{};
        rhi::SamplerHandle sampler{};
        std::uint32_t generation = 0;
        bool live = false;
        bool retirementPending = false;
        // Unique serials that may still be referenced by submitted or not-yet-canceled frames.
        // The set is bounded by framesInFlight_ and kept sorted for deterministic retirement.
        std::vector<std::uint64_t> inFlightRenderSerials{};
        // One bind group per frame slot.
        std::vector<rhi::BindGroupHandle> bindGroups{};
        // Per-slot dirty flag: true when the slot's descriptor still points at an
        // older texture/sampler than the entry currently holds.
        std::vector<bool> slotDirty{};
    };

    // Write `texture`/`sampler` into the bind group for `slot` of `entry`.
    [[nodiscard]] auto WriteSlot(Entry& entry, std::uint32_t slot) -> Result<void>;

    // Validate `id` against the stored entry; returns the entry index on success.
    [[nodiscard]] auto Validate(UiTextureHandle id) const -> Result<std::size_t>;

    [[nodiscard]] auto AllocateGeneration() -> Result<std::uint32_t>;
    [[nodiscard]] auto OccupiedEntryCount() const noexcept -> std::uint32_t;
    void ReleaseEntry(std::uint32_t index) noexcept;
    void CollectRetiredEntries() noexcept;

    rhi::RHIDevice* device_ = nullptr;
    rhi::BindGroupLayoutHandle layout_{};
    std::uint32_t framesInFlight_ = 0;
    std::uint32_t maxTextures_ = 0; // fixed budget on live + retirement-pending ids.
    std::vector<Entry> entries_{};  // index 0 unused so UiTextureId::index is 1-based.
    std::vector<std::uint32_t> freeSlots_{};
    std::uint64_t retiredThroughRenderSerial_ = 0;
    // Monotonic for the lifetime of this registry object, including
    // Initialize/Shutdown cycles. Resetting this value can resurrect a handle
    // from an earlier Product UI generation.
    std::uint64_t nextGeneration_ = 1;
};

} // namespace duct::imgui_backend
