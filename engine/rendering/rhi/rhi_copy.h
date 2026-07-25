#pragma once

#include "rhi_handles.h"
#include "rhi_resource_desc.h"

#include <cstdint>
#include <variant>

namespace duct::rhi {

struct BlockingBufferCopy {
    BufferHandle src;
    BufferHandle dst;
    std::uint64_t srcOffset = 0;
    std::uint64_t dstOffset = 0;
    std::uint64_t size = 0;
};

struct BlockingBufferToTextureCopy {
    BufferHandle src;
    TextureHandle dst;
    BufferTextureCopyRegion region;
};

using BlockingCopyCommand = std::variant<BlockingBufferCopy, BlockingBufferToTextureCopy>;

struct BlockingCopyBatchCompletion {
    std::uint64_t copyOperationCount = 0;
};

} // namespace duct::rhi
