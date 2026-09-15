#include "editor-app/app/product/editor_placement_resource_lease.h"

#include "engine/core/error/assert.h"
#include "engine/core/log/log.h"
#include "engine/resource/resource_registry.h"
#include "engine/resource/resource_types/material_resource.h"
#include "engine/resource/resource_types/mesh_resource.h"
#include "engine/resource/resource_types/texture_resource.h"

#include <algorithm>
#include <string>
#include <type_traits>
#include <utility>

namespace duct::editor {

PlacementResourceLease::PlacementResourceLease(resource::Registry& resources) noexcept
    : resources_(&resources) {}

PlacementResourceLease::~PlacementResourceLease() {
    Release();
}

PlacementResourceLease::PlacementResourceLease(PlacementResourceLease&& other) noexcept
    : resources_(other.resources_), entries_(std::move(other.entries_)) {
    other.resources_ = nullptr;
    other.entries_.clear();
}

auto PlacementResourceLease::operator=(PlacementResourceLease&& other) noexcept
    -> PlacementResourceLease& {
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

void PlacementResourceLease::Hold(resource::Handle<resource::MeshResource> handle) noexcept {
    Hold(Entry{handle});
}

void PlacementResourceLease::Hold(resource::Handle<resource::MaterialResource> handle) noexcept {
    Hold(Entry{handle});
}

void PlacementResourceLease::Hold(resource::Handle<resource::TextureResource> handle) noexcept {
    Hold(Entry{handle});
}

void PlacementResourceLease::Adopt(PlacementResourceLease&& other) noexcept {
    if (this == &other) {
        return;
    }
    DUCT_ASSERT(resources_ == nullptr || other.resources_ == nullptr ||
                    resources_ == other.resources_,
                "PlacementResourceLease::Adopt requires both leases to share one registry");
    if (resources_ == nullptr) {
        resources_ = other.resources_;
    }
    for (auto& entry : other.entries_) {
        Hold(std::move(entry));
    }
    other.entries_.clear();
    other.resources_ = nullptr;
}

void PlacementResourceLease::Release() noexcept {
    for (const auto& entry : entries_) {
        UnloadEntry(entry);
    }
    entries_.clear();
}

void PlacementResourceLease::Hold(Entry entry) noexcept {
    if (resources_ == nullptr) {
        return;
    }
    if (Contains(entry)) {
        UnloadEntry(entry);
        return;
    }
    entries_.push_back(std::move(entry));
}

auto PlacementResourceLease::Contains(const Entry& entry) const noexcept -> bool {
    return std::ranges::any_of(entries_, [&entry](const Entry& held) {
        return std::visit(
            [&entry](const auto& typed) {
                using Held = std::remove_cvref_t<decltype(typed)>;
                const auto* candidate = std::get_if<Held>(&entry);
                return candidate != nullptr && *candidate == typed;
            },
            held);
    });
}

void PlacementResourceLease::UnloadEntry(const Entry& entry) noexcept {
    if (resources_ == nullptr) {
        return;
    }
    std::visit(
        [this](auto handle) {
            auto released = resources_->Unload(handle);
            if (released.IsErr()) {
                DUCT_LOG_ERROR(log::Category{"PlacementResourceLease"},
                               "Placement resource release failed: %s",
                               std::string(released.GetError().Message()).c_str());
            }
        },
        entry);
}

} // namespace duct::editor
