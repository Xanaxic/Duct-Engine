#pragma once

#include "engine/rendering/rhi/rhi_handles.h"

#include <algorithm>
#include <cstdint>
#include <span>
#include <unordered_set>
#include <vector>

namespace duct::rhi::d3d12 {

// Storage belongs to a reusable recording slot; only the current epoch is visible to submission.
template <class Handle> class RecordedHandles {
  public:
    void Begin(std::uint32_t epoch) {
        handles_.clear();
        otherGenerations_.clear();
        if (epoch == 0)
            std::ranges::fill(marks_, Mark{});
    }

    void Track(Handle handle, std::uint32_t epoch) {
        if (handle.index >= marks_.size())
            marks_.resize(static_cast<std::size_t>(handle.index) + 1);
        auto& mark = marks_[handle.index];
        if (mark.epoch != epoch) {
            mark = {epoch, handle.generation};
        } else {
            // A reused index is a distinct handle. Keep both for submission-time validation.
            if (mark.generation == handle.generation ||
                !otherGenerations_.insert((std::uint64_t{handle.index} << 32) | handle.generation)
                     .second)
                return;
        }
        handles_.push_back(handle);
    }

    [[nodiscard]] auto Handles() const noexcept -> std::span<const Handle> { return handles_; }

  private:
    struct Mark {
        std::uint32_t epoch = 0;
        std::uint32_t generation = 0;
    };
    std::vector<Mark> marks_;
    std::vector<Handle> handles_;
    std::unordered_set<std::uint64_t> otherGenerations_;
};

struct CommandListUses {
    void Begin() {
        ++recordEpoch;
        bindGroups.Begin(recordEpoch);
        buffers.Begin(recordEpoch);
        textures.Begin(recordEpoch);
        accelerationStructures.Begin(recordEpoch);
        pipelineLayouts.Begin(recordEpoch);
        graphicsPipelines.Begin(recordEpoch);
        computePipelines.Begin(recordEpoch);
        if (recordEpoch == 0)
            ++recordEpoch;
    }

    std::uint32_t recordEpoch = 0;
    RecordedHandles<BindGroupHandle> bindGroups;
    RecordedHandles<BufferHandle> buffers;
    RecordedHandles<TextureHandle> textures;
    RecordedHandles<AccelerationStructureHandle> accelerationStructures;
    RecordedHandles<PipelineHandle> pipelineLayouts;
    RecordedHandles<PipelineHandle> graphicsPipelines;
    RecordedHandles<PipelineHandle> computePipelines;
};

} // namespace duct::rhi::d3d12
