#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <span>
#include <utility>
#include <vector>

namespace duct::rhi {

enum class BarrierBatchKind : std::uint8_t {
    Image,
    Buffer,
};

struct BarrierBatchKey {
    BarrierBatchKind kind = BarrierBatchKind::Image;
    std::uintptr_t handle = 0;

    [[nodiscard]] auto operator==(const BarrierBatchKey&) const noexcept -> bool = default;
};

// One pipeline-barrier call does not order its barriers against each other. A repeated key
// closes the current segment so that resource's earlier barrier is submitted first. Image and
// buffer keys do not collide.
[[nodiscard]] inline auto BarrierBatchSegments(std::span<const BarrierBatchKey> keys)
    -> std::vector<std::pair<std::size_t, std::size_t>> {
    std::vector<std::pair<std::size_t, std::size_t>> segments;
    if (keys.empty()) {
        return segments;
    }

    std::vector<BarrierBatchKey> seen;
    seen.reserve(keys.size());
    std::size_t begin = 0;
    for (std::size_t index = 0; index < keys.size(); ++index) {
        if (std::find(seen.begin(), seen.end(), keys[index]) != seen.end()) {
            segments.emplace_back(begin, index);
            seen.clear();
            begin = index;
        }
        seen.push_back(keys[index]);
    }
    segments.emplace_back(begin, keys.size());
    return segments;
}

} // namespace duct::rhi
