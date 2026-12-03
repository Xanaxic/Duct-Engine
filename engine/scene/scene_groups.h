#pragma once

#include "engine/core/identity/scene_entity_id.h"
#include "engine/core/identity/typed_guid.h"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace duct::scene {

struct SceneLayerIdTag;
using SceneLayerId = core::TypedGuid<SceneLayerIdTag>;
using SceneLayerIdHash = core::TypedGuidHash<SceneLayerIdTag>;

[[nodiscard]] inline auto GenerateSceneLayerIdV4() -> SceneLayerId {
    return SceneLayerId(core::GenerateGuidV4());
}

inline constexpr SceneLayerId kDefaultSceneLayerId{};

struct SelectionSetIdTag;
using SelectionSetId = core::TypedGuid<SelectionSetIdTag>;
using SelectionSetIdHash = core::TypedGuidHash<SelectionSetIdTag>;

[[nodiscard]] inline auto GenerateSelectionSetIdV4() -> SelectionSetId {
    return SelectionSetId(core::GenerateGuidV4());
}

struct SceneLayer {
    SceneLayerId id{};
    std::string name;
    std::array<std::uint8_t, 3> colorSrgb{0x80, 0x80, 0x80};
    bool hidden = false;
    bool locked = false;
};

inline constexpr std::array<std::array<std::uint8_t, 3>, 6> kDefaultLayerPaletteSrgb{{
    {0xA3, 0xCE, 0xC4},
    {0xD8, 0xBB, 0x7D},
    {0xBD, 0xB3, 0xE4},
    {0x9F, 0xAA, 0xD4},
    {0x80, 0xB9, 0xB6},
    {0xD9, 0x86, 0x83},
}};

struct SelectionSet {
    SelectionSetId id{};
    std::string name;
    std::vector<core::SceneEntityId> members;
};

} // namespace duct::scene
