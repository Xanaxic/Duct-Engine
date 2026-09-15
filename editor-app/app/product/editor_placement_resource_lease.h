#pragma once

#include "engine/resource/resource_handle.h"

#include <variant>
#include <vector>

namespace duct::resource {
class Registry;
class MeshResource;
class MaterialResource;
class TextureResource;
} // namespace duct::resource

namespace duct::editor {

/// Move-only owner for placement resource references. Holds at most one reference per
/// runtime handle: holding a handle that is already held unloads the incoming duplicate
/// reference immediately. Release (or destruction) unloads every held reference once.
///
/// Preconditions: the lease must be bound to a live resource::Registry before Hold
/// (constructor or Adopt). A default-constructed lease is only a member placeholder;
/// Hold on an unbound lease drops the handle.
class PlacementResourceLease final {
  public:
    PlacementResourceLease() = default;
    explicit PlacementResourceLease(resource::Registry& resources) noexcept;
    ~PlacementResourceLease();

    PlacementResourceLease(const PlacementResourceLease&) = delete;
    auto operator=(const PlacementResourceLease&) -> PlacementResourceLease& = delete;
    PlacementResourceLease(PlacementResourceLease&& other) noexcept;
    auto operator=(PlacementResourceLease&& other) noexcept -> PlacementResourceLease&;

    void Hold(resource::Handle<resource::MeshResource> handle) noexcept;
    void Hold(resource::Handle<resource::MaterialResource> handle) noexcept;
    void Hold(resource::Handle<resource::TextureResource> handle) noexcept;

    /// Take over the references of `other`; overlapping handles keep one reference in total.
    void Adopt(PlacementResourceLease&& other) noexcept;

    /// Unload every held reference. Safe to call repeatedly and on an empty lease.
    void Release() noexcept;

  private:
    using Entry = std::variant<resource::Handle<resource::MeshResource>,
                               resource::Handle<resource::MaterialResource>,
                               resource::Handle<resource::TextureResource>>;

    void Hold(Entry entry) noexcept;
    [[nodiscard]] auto Contains(const Entry& entry) const noexcept -> bool;
    void UnloadEntry(const Entry& entry) noexcept;

    resource::Registry* resources_ = nullptr;
    std::vector<Entry> entries_{};
};

} // namespace duct::editor
