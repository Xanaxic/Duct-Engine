#include "visibility_set.h"

namespace duct::scene_renderer {

void VisibilitySet::Clear() noexcept {
    entries_.clear();
    visibleCount_ = 0;
    culledCount_ = 0;
}

void VisibilitySet::Add(VisibilityEntry entry) {
    if (entry.classification == VisibilityClassification::Visible) {
        ++visibleCount_;
    } else if (entry.classification == VisibilityClassification::Culled) {
        ++culledCount_;
    }
    entries_.push_back(entry);
}

auto VisibilitySet::GetEntries() const noexcept -> std::span<const VisibilityEntry> {
    return entries_;
}

auto VisibilitySet::GetVisibleCount() const noexcept -> std::size_t {
    return visibleCount_;
}

auto VisibilitySet::GetCulledCount() const noexcept -> std::size_t {
    return culledCount_;
}

} // namespace duct::scene_renderer
