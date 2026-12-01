#pragma once

#include "engine/core/identity/asset_id.h"
#include "engine/resource/resource_handle.h"

#include <span>
#include <variant>
#include <vector>

namespace duct::resource {
class AssetRegistry;
class Registry;
class MeshResource;
class MaterialResource;
class TextureResource;
class MaterialTextureSource;
class EnvironmentResource;
class ReflectionProbeResource;
class IrradianceVolumeResource;
class LightmapResource;
} // namespace duct::resource

namespace duct::editor {

/// Move-only set of resource references held by the editor. Holds at most one reference per
/// runtime handle: holding a handle that is already held unloads the incoming duplicate
/// reference immediately. Release (or destruction) unloads every held reference once.
///
/// A default-constructed lease is only a member placeholder. Hold requires a registry bound
/// by constructor or move assignment.
class ResourceLease final {
  public:
    ResourceLease() = default;
    explicit ResourceLease(resource::Registry& resources) noexcept;
    ~ResourceLease();

    ResourceLease(const ResourceLease&) = delete;
    auto operator=(const ResourceLease&) -> ResourceLease& = delete;
    ResourceLease(ResourceLease&& other) noexcept;
    auto operator=(ResourceLease&& other) noexcept -> ResourceLease&;

    void Hold(core::AssetId assetId, resource::Handle<resource::MeshResource> handle) noexcept;
    void Hold(core::AssetId assetId, resource::Handle<resource::MaterialResource> handle) noexcept;
    void Hold(core::AssetId assetId, resource::Handle<resource::TextureResource> handle) noexcept;
    void Hold(core::AssetId assetId,
              resource::Handle<resource::MaterialTextureSource> handle) noexcept;
    void Hold(core::AssetId assetId,
              resource::Handle<resource::EnvironmentResource> handle) noexcept;

    void Hold(core::AssetId assetId,
              resource::Handle<resource::ReflectionProbeResource> handle) noexcept;

    void Hold(core::AssetId assetId,
              resource::Handle<resource::IrradianceVolumeResource> handle) noexcept;
    void Hold(core::AssetId assetId, resource::Handle<resource::LightmapResource> handle) noexcept;

    /// Take over the references of `other`; overlapping handles keep one reference in total.
    void Adopt(ResourceLease&& other) noexcept;

    /// Replace leased handles whose AssetId is listed. Loads the current registry path first,
    /// then unloads the previous handle.
    void ReloadAssets(std::span<const core::AssetId> assetIds,
                      const resource::AssetRegistry& assets) noexcept;

    /// Unload every held reference. Safe to call repeatedly and on an empty lease.
    void Release() noexcept;

  private:
    struct Entry {
        core::AssetId assetId{};
        std::variant<resource::Handle<resource::MeshResource>,
                     resource::Handle<resource::MaterialResource>,
                     resource::Handle<resource::TextureResource>,
                     resource::Handle<resource::MaterialTextureSource>,
                     resource::Handle<resource::EnvironmentResource>,
                     resource::Handle<resource::ReflectionProbeResource>,
                     resource::Handle<resource::IrradianceVolumeResource>,
                     resource::Handle<resource::LightmapResource>>
            handle{};
    };

    void Hold(Entry entry) noexcept;
    [[nodiscard]] auto Contains(const Entry& entry) const noexcept -> bool;
    void UnloadEntry(const Entry& entry) noexcept;

    resource::Registry* resources_ = nullptr;
    std::vector<Entry> entries_{};
};

} // namespace duct::editor
