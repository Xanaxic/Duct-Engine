#pragma once

#include "engine/core/error/result.h"

namespace duct::dgui {

struct FrameStats {
    int cmdLists = 0;
    int drawCommands = 0;
    int totalVertices = 0;
    int totalIndices = 0;
    int textureSwitches = 0;
    int offscreenPasses = 0;
};

[[nodiscard]] auto CollectFrameStats() -> Result<FrameStats>;

} // namespace duct::dgui
