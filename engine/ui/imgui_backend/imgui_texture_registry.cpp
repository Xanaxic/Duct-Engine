#include "imgui_texture_registry.h"

#include "engine/core/error/error_code.h"
#include "engine/core/log/log.h"
#include "engine/rendering/rhi/rhi_descriptor.h"
#include "engine/rendering/rhi/rhi_device.h"

#include <array>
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
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ImGuiTextureRegistry already initialized");
    }
    if (framesInFlight == 0) {
        return Result<void>::Err(ErrorCode::InvalidData, "framesInFlight must be >= 1");
    }
    if (maxTextures == 0) {
        return Result<void>::Err(ErrorCode::InvalidData, "maxTextures must be >= 1");
    }

    rhi::DescriptorBindingDesc binding{};
    binding.binding = 0;
    binding.type = rhi::DescriptorType::CombinedImageSampler;
    binding.stages = rhi::ShaderStageMask::Fragment;
    binding.count = 1;

    rhi::DescriptorLayoutDesc layoutDesc{};
    const std::array<rhi::DescriptorBindingDesc, 1> bindings{binding};
    layoutDesc.bindings = bindings;
    layoutDesc.debugName = "ImGuiTextureLayout";

    auto layoutResult = device.CreateDescriptorLayout(layoutDesc);
    if (layoutResult.IsErr()) {
        return Result<void>::Err(layoutResult.GetError(), std::string(layoutResult.GetMessage()));
    }

    device_ = &device;
    layout_ = layoutResult.Unwrap();
    framesInFlight_ = framesInFlight;
    maxTextures_ = maxTextures;
    entries_.clear();
    entries_.emplace_back(); // index 0 reserved (UiTextureId::index is 1-based).
    nextGeneration_ = 1;
    return Result<void>::Ok();
}

auto ImGuiTextureRegistry::WriteSlot(Entry& entry, std::uint32_t slot) -> Result<void> {
    rhi::DescriptorWrite write{};
    write.set = entry.descriptorSets[slot];
    write.binding = 0;
    write.type = rhi::DescriptorType::CombinedImageSampler;
    write.image.texture = entry.texture;
    write.image.sampler = entry.sampler;

    const std::array<rhi::DescriptorWrite, 1> writes{write};
    auto result = device_->UpdateDescriptorSet(writes);
    if (result.IsErr()) {
        return result;
    }
    entry.slotDirty[slot] = false;
    return Result<void>::Ok();
}

auto ImGuiTextureRegistry::Register(rhi::TextureHandle texture, rhi::SamplerHandle sampler)
    -> Result<UiTextureId> {
    if (device_ == nullptr) {
        return Result<UiTextureId>::Err(ErrorCode::InvalidData,
                                        "ImGuiTextureRegistry not initialized");
    }
    if (!texture.IsValid() || !sampler.IsValid()) {
        return Result<UiTextureId>::Err(ErrorCode::InvalidData,
                                        "Register: invalid texture or sampler handle");
    }

    // Enforce the fixed E1 descriptor budget.  entries_[0] is the reserved
    // 1-based sentinel, so the number of live textures is entries_.size() - 1.
    if (entries_.size() - 1 >= maxTextures_) {
        return Result<UiTextureId>::Err(
            ErrorCode::DescriptorPoolExhausted,
            "ImGuiTextureRegistry budget exceeded (max " + std::to_string(maxTextures_) +
                " textures: E1 = font + viewport only)");
    }

    Entry entry{};
    entry.texture = texture;
    entry.sampler = sampler;
    entry.generation = nextGeneration_++;
    entry.live = true;
    entry.descriptorSets.resize(framesInFlight_);
    entry.slotDirty.assign(framesInFlight_, true);

    // Allocate one descriptor set per frame slot and point each at the resources.
    // Nothing is in flight at registration, so writing every slot now is safe.
    for (std::uint32_t slot = 0; slot < framesInFlight_; ++slot) {
        auto setResult = device_->AllocateDescriptorSet(layout_);
        if (setResult.IsErr()) {
            // Roll back any sets allocated so far.
            for (std::uint32_t freed = 0; freed < slot; ++freed) {
                device_->FreeDescriptorSet(entry.descriptorSets[freed]);
            }
            return Result<UiTextureId>::Err(setResult.GetError(),
                                            std::string(setResult.GetMessage()));
        }
        entry.descriptorSets[slot] = setResult.Unwrap();
        auto writeResult = WriteSlot(entry, slot);
        if (writeResult.IsErr()) {
            for (std::uint32_t freed = 0; freed <= slot; ++freed) {
                device_->FreeDescriptorSet(entry.descriptorSets[freed]);
            }
            return Result<UiTextureId>::Err(writeResult.GetError(),
                                            std::string(writeResult.GetMessage()));
        }
    }

    const auto index = static_cast<std::uint32_t>(entries_.size());
    UiTextureId id{index, entry.generation};
    entries_.push_back(std::move(entry));

    DUCT_LOG_INFO(kLogCategory, "Registered UI texture id=%u gen=%u (%u descriptor sets)", id.index,
                  id.generation, framesInFlight_);
    return Result<UiTextureId>::Ok(id);
}

auto ImGuiTextureRegistry::Validate(UiTextureId id) const -> Result<std::size_t> {
    if (device_ == nullptr) {
        return Result<std::size_t>::Err(ErrorCode::InvalidData,
                                        "ImGuiTextureRegistry not initialized");
    }
    if (!id.IsValid() || id.index >= entries_.size()) {
        return Result<std::size_t>::Err(ErrorCode::InvalidData, "UI texture id out of range");
    }
    const auto& entry = entries_[id.index];
    if (!entry.live) {
        return Result<std::size_t>::Err(ErrorCode::InvalidData, "UI texture id refers to dead slot");
    }
    if (entry.generation != id.generation) {
        return Result<std::size_t>::Err(ErrorCode::InvalidData,
                                        "UI texture id generation mismatch (stale id)");
    }
    return Result<std::size_t>::Ok(id.index);
}

auto ImGuiTextureRegistry::Update(UiTextureId id, rhi::TextureHandle texture,
                                  rhi::SamplerHandle sampler, std::uint32_t currentFrameSlot)
    -> Result<void> {
    auto indexResult = Validate(id);
    if (indexResult.IsErr()) {
        return Result<void>::Err(indexResult.GetError(), std::string(indexResult.GetMessage()));
    }
    if (!texture.IsValid() || !sampler.IsValid()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Update: invalid texture or sampler handle");
    }
    if (currentFrameSlot >= framesInFlight_) {
        return Result<void>::Err(ErrorCode::InvalidData, "Update: currentFrameSlot out of range");
    }

    auto& entry = entries_[indexResult.Unwrap()];
    entry.texture = texture;
    entry.sampler = sampler;

    // Mark every slot dirty: the new resources must reach all of them eventually.
    entry.slotDirty.assign(framesInFlight_, true);

    // Refresh ONLY the current (safe) slot now.  Other slots are refreshed
    // lazily by ResolveForFrame when they next become current — this guarantees
    // we never rewrite a descriptor set that an in-flight command list may still
    // be reading.
    return WriteSlot(entry, currentFrameSlot);
}

auto ImGuiTextureRegistry::ResolveForFrame(UiTextureId id, std::uint32_t currentFrameSlot)
    -> Result<rhi::DescriptorSetHandle> {
    auto indexResult = Validate(id);
    if (indexResult.IsErr()) {
        return Result<rhi::DescriptorSetHandle>::Err(indexResult.GetError(),
                                                     std::string(indexResult.GetMessage()));
    }
    if (currentFrameSlot >= framesInFlight_) {
        return Result<rhi::DescriptorSetHandle>::Err(ErrorCode::InvalidData,
                                                     "ResolveForFrame: currentFrameSlot out of range");
    }

    auto& entry = entries_[indexResult.Unwrap()];

    // If this slot's descriptor is stale (resources changed while it was in
    // flight), refresh it now — it is the current slot, so this is safe.
    if (entry.slotDirty[currentFrameSlot]) {
        auto writeResult = WriteSlot(entry, currentFrameSlot);
        if (writeResult.IsErr()) {
            return Result<rhi::DescriptorSetHandle>::Err(writeResult.GetError(),
                                                         std::string(writeResult.GetMessage()));
        }
    }

    return Result<rhi::DescriptorSetHandle>::Ok(entry.descriptorSets[currentFrameSlot]);
}

void ImGuiTextureRegistry::Shutdown() noexcept {
    if (device_ == nullptr) {
        return;
    }
    for (std::size_t i = 1; i < entries_.size(); ++i) {
        auto& entry = entries_[i];
        if (!entry.live) {
            continue;
        }
        for (auto set : entry.descriptorSets) {
            if (set.IsValid()) {
                device_->FreeDescriptorSet(set);
            }
        }
        entry.live = false;
    }
    if (layout_.IsValid()) {
        device_->DestroyDescriptorLayout(layout_);
        layout_.Reset();
    }
    entries_.clear();
    framesInFlight_ = 0;
    device_ = nullptr;
}

} // namespace duct::imgui_backend
