#pragma once

#include "engine/rendering/render_core/render_ids.h"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace duct::render {

struct MaterialColorCommands {
    std::uint32_t materialGroupBinds = 0;
    std::uint32_t selectorVbBinds = 0;
    std::uint32_t colorDraws = 0;
};

enum class MaterialColorPass : std::uint8_t { OpaqueAndMask, Transparent };

struct MaterialColorView {
    OutputId outputId;
    MaterialColorPass pass{};
    MaterialColorCommands commands;
};

struct MaterialColorFrame {
    FrameSerial serial;
    std::vector<MaterialColorView> views;
};

struct MaterialBindingCounts {
    std::size_t activeMaterialRows = 0;
    std::size_t activeMaterialTextureSlots = 0;
    std::size_t activeBaseSamplerPairs = 0;
    std::size_t livePerMaterialUbos = 0;
    std::size_t livePerMaterialBindGroups = 0;
};

} // namespace duct::render
