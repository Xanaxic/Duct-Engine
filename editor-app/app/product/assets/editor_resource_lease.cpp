#include "editor-app/app/product/editor_resource_lease.h"

#include "engine/core/error/assert.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/log/log.h"
#include "engine/resource/material_texture_source.h"
#include "engine/resource/resource_load_request.h"
#include "engine/resource/resource_registry.h"
#include "engine/resource/resource_types/environment_resource.h"
#include "engine/resource/resource_types/irradiance_volume_resource.h"
#include "engine/resource/resource_types/lightmap_resource.h"
#include "engine/resource/resource_types/material_resource.h"
#include "engine/resource/resource_types/mesh_resource.h"
#include "engine/resource/resource_types/reflection_probe_resource.h"
#include "engine/resource/resource_types/texture_resource.h"

#include <algorithm>
#include <cstddef>
#include <string>
#include <type_traits>
#include <utility>

namespace duct::editor {

ResourceLease::ResourceLease(resource::Registry& resources) noexcept : resources_(&resources) {}

ResourceLease::~ResourceLease() {
    Release();
}

ResourceLease::ResourceLease(ResourceLease&& other) noexcept
    : resources_(other.resources_), entries_(std::move(other.entries_)) {
    other.resources_ = nullptr;
    other.entries_.clear();
}

auto ResourceLease::operator=(ResourceLease&& other) noexcept -> ResourceLease& {
    if (this == &other) {
        return *this;
    }
    Release();
    resources_ = other.resources_;
    entries_ = std::move(other.entries_);
    other.resources_ = nullptr;
    other.entries_.clear();
    return *this;
}

void ResourceLease::Hold(core::AssetId assetId,
                         resource::Handle<resource::MeshResource> handle) noexcept {
    Hold(Entry{assetId, handle});
}

void ResourceLease::Hold(core::AssetId assetId,
                         resource::Handle<resource::MaterialResource> handle) noexcept {
    Hold(Entry{assetId, handle});
}

void ResourceLease::Hold(core::AssetId assetId,
                         resource::Handle<resource::TextureResource> handle) noexcept {
    Hold(Entry{assetId, handle});
}

void ResourceLease::Hold(core::AssetId assetId,
                         resource::Handle<resource::MaterialTextureSource> handle) noexcept {
    Hold(Entry{assetId, handle});
}

void ResourceLease::Hold(core::AssetId assetId,
                         resource::Handle<resource::EnvironmentResource> handle) noexcept {
    Hold(Entry{assetId, handle});
}

void ResourceLease::Hold(core::AssetId assetId,
                         resource::Handle<resource::ReflectionProbeResource> handle) noexcept {
    Hold(Entry{assetId, handle});
}

void ResourceLease::Hold(core::AssetId assetId,
                         resource::Handle<resource::IrradianceVolumeResource> handle) noexcept {
    Hold(Entry{assetId, handle});
}

void ResourceLease::Hold(core::AssetId assetId,
                         resource::Handle<resource::LightmapResource> handle) noexcept {
    Hold(Entry{assetId, handle});
}

void ResourceLease::ReloadAssets(std::span<const core::AssetId> assetIds,
                                 const resource::AssetRegistry& assets) noexcept {
    if (resources_ == nullptr) {
        return;
    }
    std::vector<std::size_t> dropped;
    const auto reloadOne = [&]<typename T>(std::size_t index, resource::Handle<T> oldHandle) {
        auto& entry = entries_[index];
        auto loaded = [&]() -> Result<resource::Handle<T>> {
            if constexpr (std::is_same_v<T, resource::MaterialTextureSource>) {
                DUCT_TRY_ASSIGN(const auto lease, resource::AcquireMaterialTexture(
                                                      *resources_, assets, entry.assetId));
                if (const auto* file = std::get_if<resource::Handle<T>>(&lease))
                    return Result<resource::Handle<T>>::Ok(*file);
                DUCT_TRY(resources_->Unload(
                    std::get<resource::Handle<resource::TextureResource>>(lease)));
                return Result<resource::Handle<T>>::Err(
                    ErrorCode::InvalidState, "Published material texture lost its file identity",
                    ErrorSubsystem::Editor);
            } else {
                return resource::LoadResourceNow<T>(*resources_, assets,
                                                    resource::LoadRequest::For<T>(entry.assetId));
            }
        }();
        if (loaded.IsErr()) {
            DUCT_LOG_ERROR_OBJECT(
                log::Category{"ResourceLease"},
                std::move(loaded).TakeError().WithContext("Leased resource was not reloaded"));
            return;
        }
        const auto next = loaded.Unwrap();
        const bool heldElsewhere = std::ranges::any_of(entries_, [&](const Entry& held) {
            if (&held == &entry) {
                return false;
            }
            const auto* existing = std::get_if<resource::Handle<T>>(&held.handle);
            return existing != nullptr && *existing == next;
        });
        if (heldElsewhere) {
            UnloadEntry(Entry{entry.assetId, next});
            UnloadEntry(entry);
            dropped.push_back(index);
            return;
        }
        entry.handle = next;
        UnloadEntry(Entry{entry.assetId, oldHandle});
    };
    for (std::size_t index = 0; index < entries_.size(); ++index) {
        if (std::ranges::find(assetIds, entries_[index].assetId) == assetIds.end()) {
            continue;
        }
        std::visit([&](auto oldHandle) { reloadOne(index, oldHandle); }, entries_[index].handle);
    }
    for (auto index = dropped.rbegin(); index != dropped.rend(); ++index) {
        entries_.erase(entries_.begin() + static_cast<std::ptrdiff_t>(*index));
    }
}

void ResourceLease::Adopt(ResourceLease&& other) noexcept {
    if (this == &other) {
        return;
    }
    DUCT_ASSERT(resources_ == nullptr || other.resources_ == nullptr ||
                    resources_ == other.resources_,
                "ResourceLease::Adopt requires both leases to share one registry");
    if (resources_ == nullptr) {
        resources_ = other.resources_;
    }
    for (auto& entry : other.entries_) {
        Hold(std::move(entry));
    }
    other.entries_.clear();
    other.resources_ = nullptr;
}

void ResourceLease::Release() noexcept {
    for (const auto& entry : entries_) {
        UnloadEntry(entry);
    }
    entries_.clear();
}

void ResourceLease::Hold(Entry entry) noexcept {
    DUCT_ASSERT(resources_ != nullptr, "ResourceLease::Hold requires a bound registry");
    if (Contains(entry)) {
        UnloadEntry(entry);
        return;
    }
    entries_.push_back(std::move(entry));
}

auto ResourceLease::Contains(const Entry& entry) const noexcept -> bool {
    return std::ranges::any_of(entries_, [&entry](const Entry& held) {
        return std::visit(
            [&entry](const auto& typed) {
                using Held = std::remove_cvref_t<decltype(typed)>;
                const auto* candidate = std::get_if<Held>(&entry.handle);
                return candidate != nullptr && *candidate == typed;
            },
            held.handle);
    });
}

void ResourceLease::UnloadEntry(const Entry& entry) noexcept {
    if (resources_ == nullptr) {
        return;
    }
    std::visit(
        [this](auto handle) {
            auto released = resources_->Unload(handle);
            if (released.IsErr()) {
                DUCT_LOG_ERROR(log::Category{"ResourceLease"}, "Resource release failed: %s",
                               std::string(released.GetError().Message()).c_str());
            }
        },
        entry.handle);
}

} // namespace duct::editor
