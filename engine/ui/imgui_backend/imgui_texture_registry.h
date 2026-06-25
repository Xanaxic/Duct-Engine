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
//     so at most `framesInFlight * maxTextures` bind groups ever exist.
//     Register() returns DescriptorPoolExhausted past the ceiling rather than
//     silently growing the pool.  Callers raise the ceiling explicitly through
//     ImGuiBackendDesc::textureBudget before initialization.
//
// All fallible operations return Result<T>; there is no silent fallback.

#include "engine/core/error/result.h"
#include "engine/rendering/rhi/rhi_handles.h"

#include <cstdint>
#include <vector>

namespace duct::rhi {
class RHIDevice;
} // namespace duct::rhi

namespace duct::imgui_backend {

// Opaque, stable identifier handed to ImGui as an ImTextureID.  Packs a slot
// index and a generation counter so that a stale id (referring to a freed or
// recycled slot) is detected at resolve time instead of silently aliasing.
//
// Value 0 is reserved as "invalid" so it never collides with ImGui's
// ImTextureID_Invalid (== 0).  A valid id therefore always has a non-zero
// packed representation.
struct UiTextureId {
    std::uint32_t index = 0;      // 1-based slot index; 0 means invalid.
    std::uint32_t generation = 0; // bumped each time the slot is recycled.

    [[nodiscard]] constexpr bool IsValid() const noexcept { return index != 0; }

    // Pack into a single 64-bit value for storage in ImGui's ImTextureID.
    // Layout: [generation:32][index:32].  An all-zero pack is invalid.
    [[nodiscard]] constexpr std::uint64_t Pack() const noexcept {
        return (static_cast<std::uint64_t>(generation) << 32) | static_cast<std::uint64_t>(index);
    }

    [[nodiscard]] static constexpr UiTextureId Unpack(std::uint64_t packed) noexcept {
        return UiTextureId{static_cast<std::uint32_t>(packed & 0xFFFFFFFFu),
                           static_cast<std::uint32_t>(packed >> 32)};
    }

    [[nodiscard]] constexpr bool operator==(const UiTextureId&) const noexcept = default;
};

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
        -> Result<UiTextureId>;

    // Point an existing id at a new texture+sampler (e.g. after a resize).
    // Updates ONLY the bind group for `currentFrameSlot`; all other slots are
    // marked dirty and refreshed lazily when they next become current via
    // ResolveForFrame.  Never touches a bind group that an in-flight command
    // list may still reference.  Returns Err on stale id / generation mismatch.
    [[nodiscard]] auto Update(UiTextureId id, rhi::TextureHandle texture,
                              rhi::SamplerHandle sampler, std::uint32_t currentFrameSlot)
        -> Result<void>;

    // Resolve an id to the bind group to bind for `currentFrameSlot`.  If
    // that slot is dirty (its resources changed while it was in flight), it is
    // refreshed here before being returned.  Returns Err on stale id /
    // generation mismatch / out-of-range slot.
    [[nodiscard]] auto ResolveForFrame(UiTextureId id, std::uint32_t currentFrameSlot)
        -> Result<rhi::BindGroupHandle>;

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
    struct Entry {
        rhi::TextureHandle texture{};
        rhi::SamplerHandle sampler{};
        std::uint32_t generation = 0;
        bool live = false;
        // One bind group per frame slot.
        std::vector<rhi::BindGroupHandle> bindGroups{};
        // Per-slot dirty flag: true when the slot's descriptor still points at an
        // older texture/sampler than the entry currently holds.
        std::vector<bool> slotDirty{};
    };

    // Write `texture`/`sampler` into the bind group for `slot` of `entry`.
    [[nodiscard]] auto WriteSlot(Entry& entry, std::uint32_t slot) -> Result<void>;

    // Validate `id` against the stored entry; returns the entry index on success.
    [[nodiscard]] auto Validate(UiTextureId id) const -> Result<std::size_t>;

    rhi::RHIDevice* device_ = nullptr;
    rhi::BindGroupLayoutHandle layout_{};
    std::uint32_t framesInFlight_ = 0;
    std::uint32_t maxTextures_ = 0; // fixed budget on live UiTextureIds.
    std::vector<Entry> entries_{};  // index 0 unused so UiTextureId::index is 1-based.
    std::uint32_t nextGeneration_ = 1;
};

} // namespace duct::imgui_backend
