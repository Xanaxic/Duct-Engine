#include "engine/ui/dgui/dgui_frame_stats.h"

#include "engine/core/error/error_code.h"

#include <imgui.h>

namespace duct::dgui {

auto CollectDguiFrameStats() -> Result<DguiFrameStats> {
    if (ImGui::GetCurrentContext() == nullptr) {
        return Result<DguiFrameStats>::Err(ErrorCode::InvalidData,
                                           "CollectDguiFrameStats: no current ImGui context",
                                           duct::ErrorSubsystem::Editor);
    }
    const ImDrawData* drawData = ImGui::GetDrawData();
    if (drawData == nullptr) {
        return Result<DguiFrameStats>::Err(ErrorCode::InvalidData,
                                           "CollectDguiFrameStats: no ImGui draw data",
                                           duct::ErrorSubsystem::Editor);
    }

    DguiFrameStats stats{
        .cmdLists = drawData->CmdListsCount,
        .drawCommands = 0,
        .totalVertices = drawData->TotalVtxCount,
        .totalIndices = drawData->TotalIdxCount,
        .textureSwitches = 0,
        .offscreenPasses = 0,
    };

    ImTextureID previousTexture = static_cast<ImTextureID>(0);
    bool hasPreviousTexture = false;
    for (int listIndex = 0; listIndex < drawData->CmdListsCount; ++listIndex) {
        const ImDrawList* list = drawData->CmdLists[listIndex];
        if (list == nullptr) {
            continue;
        }
        for (int cmdIndex = 0; cmdIndex < list->CmdBuffer.Size; ++cmdIndex) {
            const ImDrawCmd& cmd = list->CmdBuffer[cmdIndex];
            ++stats.drawCommands;
            const ImTextureID texture = cmd.GetTexID();
            if (texture == static_cast<ImTextureID>(0)) {
                continue;
            }
            if (!hasPreviousTexture || texture != previousTexture) {
                ++stats.textureSwitches;
                previousTexture = texture;
                hasPreviousTexture = true;
            }
        }
    }

    return Result<DguiFrameStats>::Ok(stats);
}

} // namespace duct::dgui
