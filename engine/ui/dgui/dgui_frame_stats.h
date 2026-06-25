#pragma once

#include "engine/core/error/result.h"

namespace duct::dgui {

struct DguiFrameStats {
    int cmdLists = 0;
    int drawCommands = 0;
    int totalVertices = 0;
    int totalIndices = 0;
    int textureSwitches = 0;
    int offscreenPasses = 0;
};

[[nodiscard]] auto CollectDguiFrameStats() -> Result<DguiFrameStats>;

} // namespace duct::dgui
