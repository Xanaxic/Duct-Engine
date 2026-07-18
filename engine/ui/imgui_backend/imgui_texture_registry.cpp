#include "imgui_texture_registry.h"

#include "engine/core/error/error_code.h"
#include "engine/core/log/log.h"
#include "engine/rendering/rhi/rhi_bind_group.h"
#include "engine/rendering/rhi/rhi_device.h"

#include <algorithm>
#include <array>
#include <exception>
#include <limits>
#include <string>
#include <utility>

namespace duct::imgui_backend {

namespace {
constexpr log::Category kLogCategory{"ImGuiTextureRegistry"};
} // namespace

ImGuiTextureRegistry::~ImGuiTextureRegistry() {
    Shutdown();
}

auto ImGuiTextureRegistry::Initialize(rhi::RHIDevice& device, std::uint32_t framesInFlight,
                                      std::uint32_t maxTextures) -> Result<void> {
    if (device_ != nullptr) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "ImGuiTextureRegistry already initialized",
                                 duct::ErrorSubsystem::Editor);
    }
    if (framesInFlight == 0) {
        return Result<void>::Err(ErrorCode::InvalidData, "framesInFlight must be >= 1",
                                 duct::ErrorSubsystem::Editor);
    }
    if (maxTextures == 0) {
        return Result<void>::Err(ErrorCode::InvalidData, "maxTextures must be >= 1",
                                 duct::ErrorSubsystem::Editor);
    }

    rhi::BindGroupLayoutEntry binding{};
    binding.binding = 0;
    binding.type = rhi::BindingType::CombinedImageSampler;
    binding.stages = rhi::ShaderStageMask::Fragment;
    binding.count = 1;

    rhi::BindGroupLayoutDesc layoutDesc{};
    const std::array<rhi::BindGroupLayoutEntry, 1> bindings{binding};
    layoutDesc.bindings = bindings;
    layoutDesc.debugName = "ImGuiTextureLayout";

    auto layoutResult = device.CreateBindGroupLayout(layoutDesc);
    if (layoutResult.IsErr()) {
        return Result<void>::Err(std::move(layoutResult).TakeError());
    }

    device_ = &device;
    layout_ = layoutResult.Unwrap();
    framesInFlight_ = framesInFlight;
    maxTextures_ = maxTextures;
    entries_.clear();
    entries_.emplace_back(); // index 0 is reserved; handles use 1-based slots.
    freeSlots_.clear();
    retiredThroughRenderSerial_ = 0;
    return Result<void>::Ok();
}

auto ImGuiTextureRegistry::WriteSlot(Entry& entry, std::uint32_t slot) -> Result<void> {
    rhi::BindGroupWrite write{};
    write.bindGroup = entry.bindGroups[slot];
    write.binding = 0;
    write.type = rhi::BindingType::CombinedImageSampler;
    write.image.texture = entry.texture;
    write.image.sampler = entry.sampler;

    const std::array<rhi::BindGroupWrite, 1> writes{write};
    auto result = device_->UpdateBindGroup(writes);
    if (result.IsErr()) {
        return result;
    }
    entry.slotDirty[slot] = false;
    return Result<void>::Ok();
}

auto ImGuiTextureRegistry::AllocateGeneration() -> Result<std::uint32_t> {
    if (nextGeneration_ == 0 || nextGeneration_ > std::numeric_limits<std::uint32_t>::max()) {
        return Result<std::uint32_t>::Err(
            ErrorCode::PoolExhausted,
            "ImGuiTextureRegistry generation space exhausted; reusing a value would alias stale "
            "handles",
            duct::ErrorSubsystem::Editor);
    }
    const auto generation = static_cast<std::uint32_t>(nextGeneration_);
    ++nextGeneration_;
    return Result<std::uint32_t>::Ok(generation);
}

auto ImGuiTextureRegistry::OccupiedEntryCount() const noexcept -> std::uint32_t {
    std::uint32_t count = 0;
    for (std::size_t index = 1; index < entries_.size(); ++index) {
        const Entry& entry = entries_[index];
        if (entry.live || entry.retirementPending) {
            ++count;
        }
    }
    return count;
}

void ImGuiTextureRegistry::ReleaseEntry(std::uint32_t index) noexcept {
    Entry& entry = entries_[index];
    for (const rhi::BindGroupHandle bindGroup : entry.bindGroups) {
        if (bindGroup.IsValid()) {
            device_->FreeBindGroup(bindGroup);
        }
    }
    entry = Entry{};
    freeSlots_.push_back(index);
}

void ImGuiTextureRegistry::CollectRetiredEntries() noexcept {
    for (std::size_t index = 1; index < entries_.size(); ++index) {
        Entry& entry = entries_[index];
        if (!entry.retirementPending || !entry.inFlightRenderSerials.empty()) {
            continue;
        }
        ReleaseEntry(static_cast<std::uint32_t>(index));
    }
}

auto ImGuiTextureRegistry::Register(rhi::TextureHandle texture, rhi::SamplerHandle sampler)
    -> Result<UiTextureHandle> {
    if (device_ == nullptr) {
        return Result<UiTextureHandle>::Err(ErrorCode::NotInitialized,
                                            "ImGuiTextureRegistry not initialized",
                                            duct::ErrorSubsystem::Editor);
    }
    if (!texture.IsValid() || !sampler.IsValid()) {
        return Result<UiTextureHandle>::Err(ErrorCode::InvalidData,
                                            "Register: invalid texture or sampler handle",
                                            duct::ErrorSubsystem::Editor);
    }

    // A logically unregistered texture still owns descriptors until the
    // lifecycle retires its last actual draw. Only recycled free-list slots
    // may bypass the live + pending budget check.
    const bool reusingFreeSlot = !freeSlots_.empty();
    if (!reusingFreeSlot && OccupiedEntryCount() >= maxTextures_) {
        return Result<UiTextureHandle>::Err(ErrorCode::DescriptorPoolExhausted,
                                            "ImGuiTextureRegistry budget exceeded (max " +
                                                std::to_string(maxTextures_) +
                                                " textures: E7 = font + viewport + icon atlas)",
                                            duct::ErrorSubsystem::Rendering);
    }

    Entry entry{};
    entry.texture = texture;
    entry.sampler = sampler;
    auto generation = AllocateGeneration();
    if (generation.IsErr()) {
        return Result<UiTextureHandle>::Err(std::move(generation).TakeError());
    }
    entry.generation = generation.Unwrap();
    entry.live = true;
    entry.bindGroups.resize(framesInFlight_);
    entry.slotDirty.assign(framesInFlight_, true);

    // Allocate one bind group per frame slot and point each at the resources.
    // Nothing is in flight at registration, so writing every slot now is safe.
    for (std::uint32_t slot = 0; slot < framesInFlight_; ++slot) {
        auto bindGroupResult = device_->AllocateBindGroup(layout_);
        if (bindGroupResult.IsErr()) {
            // Roll back any bind groups allocated so far.
            for (std::uint32_t freed = 0; freed < slot; ++freed) {
                device_->FreeBindGroup(entry.bindGroups[freed]);
            }
            return Result<UiTextureHandle>::Err(std::move(bindGroupResult).TakeError());
        }
        entry.bindGroups[slot] = bindGroupResult.Unwrap();
        auto writeResult = WriteSlot(entry, slot);
        if (writeResult.IsErr()) {
            for (std::uint32_t freed = 0; freed <= slot; ++freed) {
                device_->FreeBindGroup(entry.bindGroups[freed]);
            }
            return Result<UiTextureHandle>::Err(std::move(writeResult).TakeError());
        }
    }

    const std::uint32_t index =
        reusingFreeSlot ? freeSlots_.back() : static_cast<std::uint32_t>(entries_.size());
    UiTextureHandle id{index, entry.generation};
    if (reusingFreeSlot) {
        entries_[index] = std::move(entry);
        freeSlots_.pop_back();
    } else {
        entries_.push_back(std::move(entry));
    }

    DUCT_LOG_INFO(kLogCategory, "Registered UI texture id=%u gen=%u (%u bind groups)", id.index,
                  id.generation, framesInFlight_);
    return Result<UiTextureHandle>::Ok(id);
}

auto ImGuiTextureRegistry::Validate(UiTextureHandle id) const -> Result<std::size_t> {
    if (device_ == nullptr) {
        return Result<std::size_t>::Err(ErrorCode::NotInitialized,
                                        "ImGuiTextureRegistry not initialized",
                                        duct::ErrorSubsystem::Editor);
    }
    if (!id.IsValid() || id.index >= entries_.size()) {
        return Result<std::size_t>::Err(ErrorCode::InvalidData, "UI texture id out of range",
                                        duct::ErrorSubsystem::Editor);
    }
    const auto& entry = entries_[id.index];
    if (!entry.live) {
        return Result<std::size_t>::Err(ErrorCode::InvalidData, "UI texture id refers to dead slot",
                                        duct::ErrorSubsystem::Editor);
    }
    if (entry.generation != id.generation) {
        return Result<std::size_t>::Err(ErrorCode::InvalidData,
                                        "UI texture id generation mismatch (stale id)",
                                        duct::ErrorSubsystem::Editor);
    }
    return Result<std::size_t>::Ok(id.index);
}

auto ImGuiTextureRegistry::Update(UiTextureHandle id, rhi::TextureHandle texture,
                                  rhi::SamplerHandle sampler, std::uint32_t currentFrameSlot)
    -> Result<void> {
    auto indexResult = Validate(id);
    if (indexResult.IsErr()) {
        return Result<void>::Err(std::move(indexResult).TakeError());
    }
    if (!texture.IsValid() || !sampler.IsValid()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Update: invalid texture or sampler handle",
                                 duct::ErrorSubsystem::Editor);
    }
    if (currentFrameSlot >= framesInFlight_) {
        return Result<void>::Err(ErrorCode::InvalidData, "Update: currentFrameSlot out of range",
                                 duct::ErrorSubsystem::Editor);
    }

    auto& entry = entries_[indexResult.Unwrap()];
    entry.texture = texture;
    entry.sampler = sampler;

    // Mark every slot dirty: the new resources must reach all of them eventually.
    entry.slotDirty.assign(framesInFlight_, true);

    // Refresh ONLY the current (safe) slot now.  Other slots are refreshed
    // lazily by ResolveForFrame when they next become current — this guarantees
    // we never rewrite a bind group that an in-flight command list may still
    // be reading.
    return WriteSlot(entry, currentFrameSlot);
}

auto ImGuiTextureRegistry::ReplaceAllSlotsAfterDrain(UiTextureHandle id, rhi::TextureHandle texture,
                                                     rhi::SamplerHandle sampler) -> Result<void> {
    auto indexResult = Validate(id);
    if (indexResult.IsErr()) {
        return Result<void>::Err(std::move(indexResult).TakeError());
    }
    if (!texture.IsValid() || !sampler.IsValid()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ReplaceAllSlotsAfterDrain: invalid texture or sampler handle",
                                 duct::ErrorSubsystem::Editor);
    }

    Entry& entry = entries_[indexResult.Unwrap()];
    entry.texture = texture;
    entry.sampler = sampler;
    entry.slotDirty.assign(framesInFlight_, true);
    for (std::uint32_t slot = 0; slot < framesInFlight_; ++slot) {
        auto write = WriteSlot(entry, slot);
        if (write.IsErr()) {
            return write;
        }
    }
    return Result<void>::Ok();
}

auto ImGuiTextureRegistry::ResolveForFrame(UiTextureHandle id, std::uint32_t currentFrameSlot,
                                           std::uint64_t renderFrameSerial)
    -> Result<rhi::BindGroupHandle> {
    if (renderFrameSerial == 0) {
        return Result<rhi::BindGroupHandle>::Err(
            ErrorCode::InvalidData, "ResolveForFrame requires a non-zero render frame serial",
            duct::ErrorSubsystem::Editor);
    }
    auto indexResult = Validate(id);
    if (indexResult.IsErr()) {
        return Result<rhi::BindGroupHandle>::Err(std::move(indexResult).TakeError());
    }
    if (currentFrameSlot >= framesInFlight_) {
        return Result<rhi::BindGroupHandle>::Err(ErrorCode::InvalidData,
                                                 "ResolveForFrame: currentFrameSlot out of range",
                                                 duct::ErrorSubsystem::Editor);
    }

    auto& entry = entries_[indexResult.Unwrap()];

    // If this slot's descriptor is stale (resources changed while it was in
    // flight), refresh it now — it is the current slot, so this is safe.
    if (entry.slotDirty[currentFrameSlot]) {
        auto writeResult = WriteSlot(entry, currentFrameSlot);
        if (writeResult.IsErr()) {
            return Result<rhi::BindGroupHandle>::Err(std::move(writeResult).TakeError());
        }
    }

    const auto insertAt = std::lower_bound(entry.inFlightRenderSerials.begin(),
                                           entry.inFlightRenderSerials.end(), renderFrameSerial);
    if (insertAt == entry.inFlightRenderSerials.end() || *insertAt != renderFrameSerial) {
        if (entry.inFlightRenderSerials.size() >= framesInFlight_) {
            return Result<rhi::BindGroupHandle>::Err(
                ErrorCode::InvalidData, "ResolveForFrame exceeded the bounded in-flight serial set",
                duct::ErrorSubsystem::Editor);
        }
        entry.inFlightRenderSerials.insert(insertAt, renderFrameSerial);
    }

    return Result<rhi::BindGroupHandle>::Ok(entry.bindGroups[currentFrameSlot]);
}

auto ImGuiTextureRegistry::RequestUnregister(UiTextureHandle id) -> Result<void> {
    auto indexResult = Validate(id);
    if (indexResult.IsErr()) {
        return Result<void>::Err(std::move(indexResult).TakeError());
    }

    const std::uint32_t index = static_cast<std::uint32_t>(indexResult.Unwrap());
    Entry& entry = entries_[index];
    entry.live = false;
    if (entry.inFlightRenderSerials.empty()) {
        ReleaseEntry(index);
    } else {
        entry.retirementPending = true;
    }
    return Result<void>::Ok();
}

void ImGuiTextureRegistry::NotifyRenderFrameRetired(std::uint64_t renderFrameSerial) noexcept {
    if (renderFrameSerial == 0 || renderFrameSerial <= retiredThroughRenderSerial_) {
        DUCT_LOG_ERROR(kLogCategory,
                       "Invalid render retirement frontier: previous=%llu, incoming=%llu",
                       static_cast<unsigned long long>(retiredThroughRenderSerial_),
                       static_cast<unsigned long long>(renderFrameSerial));
        std::terminate();
    }
    retiredThroughRenderSerial_ = renderFrameSerial;
    for (std::size_t index = 1; index < entries_.size(); ++index) {
        auto& serials = entries_[index].inFlightRenderSerials;
        const auto firstLive = std::upper_bound(serials.begin(), serials.end(), renderFrameSerial);
        serials.erase(serials.begin(), firstLive);
    }
    CollectRetiredEntries();
}

void ImGuiTextureRegistry::NotifyRenderFrameCanceled(std::uint64_t renderFrameSerial) noexcept {
    if (renderFrameSerial == 0) {
        DUCT_LOG_ERROR(kLogCategory, "Invalid zero render cancellation serial");
        std::terminate();
    }
    for (std::size_t index = 1; index < entries_.size(); ++index) {
        auto& serials = entries_[index].inFlightRenderSerials;
        const auto canceled = std::lower_bound(serials.begin(), serials.end(), renderFrameSerial);
        if (canceled != serials.end() && *canceled == renderFrameSerial) {
            serials.erase(canceled);
        }
    }
    CollectRetiredEntries();
}

void ImGuiTextureRegistry::Shutdown() noexcept {
    if (device_ == nullptr) {
        return;
    }
    for (std::size_t i = 1; i < entries_.size(); ++i) {
        auto& entry = entries_[i];
        for (auto set : entry.bindGroups) {
            if (set.IsValid()) {
                device_->FreeBindGroup(set);
            }
        }
    }
    if (layout_.IsValid()) {
        device_->DestroyBindGroupLayout(layout_);
        layout_.Reset();
    }
    entries_.clear();
    freeSlots_.clear();
    framesInFlight_ = 0;
    maxTextures_ = 0;
    retiredThroughRenderSerial_ = 0;
    device_ = nullptr;
}

} // namespace duct::imgui_backend
