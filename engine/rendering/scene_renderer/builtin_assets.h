#pragma once

#include "engine/core/identity/asset_id.h"

namespace duct::scene_renderer {

inline constexpr duct::core::AssetId kBrdfLutAssetId{0x7f3a9c204b6e4d51ULL, 0x9c2a8e1f0d6b5a40ULL};
inline constexpr const char* kBrdfLutVfsPath = "/engine/brdf_lut.ducttexture";
inline constexpr duct::core::AssetId kDefaultEnvironmentAssetId{0x5ea6b8f372d64c21ULL,
                                                                0x8f31685d28a745d0ULL};
inline constexpr const char* kDefaultEnvironmentVfsPath = "/engine/kiara_1_dawn.ductenv";

} // namespace duct::scene_renderer
