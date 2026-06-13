#include "engine/core/config/cvar_snapshot.h"

#include "engine/core/config/cvar.h"

#include <utility>

namespace duct::config {

CVarSnapshot::CVarSnapshot(std::vector<CVarSnapshotEntry> entries) : entries_(std::move(entries)) {
    for (std::size_t index = 0; index < entries_.size(); ++index) {
        index_.emplace(entries_[index].name, index);
    }
}

auto CVarSnapshot::Find(std::string_view name) const -> const CVarSnapshotEntry* {
    const auto found = index_.find(name);
    if (found == index_.end()) {
        return nullptr;
    }
    return &entries_[found->second];
}

auto CVarSnapshot::Count() const noexcept -> std::size_t {
    return entries_.size();
}

auto CVarSnapshotStore::PublishFromRegistry(const CVarRegistry& registry) -> Result<void> {
    auto snapshot = registry.BuildSnapshot();
    if (snapshot.IsErr()) {
        return Result<void>::Err(snapshot.GetError(), std::string{snapshot.GetMessage()});
    }

    std::shared_ptr<const CVarSnapshot> sharedSnapshot =
        std::make_shared<CVarSnapshot>(std::move(snapshot).Unwrap());
    current_.store(std::move(sharedSnapshot), std::memory_order_release);
    return Result<void>::Ok();
}

auto CVarSnapshotStore::Acquire() const noexcept -> std::shared_ptr<const CVarSnapshot> {
    return current_.load(std::memory_order_acquire);
}

} // namespace duct::config
