#pragma once

#include "engine/core/identity/asset_id.h"

namespace duct::scene_renderer {

inline constexpr duct::core::AssetId kBrdfLutAssetId{0x7f3a9c204b6e4d51ULL, 0x9c2a8e1f0d6b5a40ULL};
inline constexpr const char* kBrdfLutVfsPath = "/engine/brdf_lut.ducttex";
inline constexpr duct::core::AssetId kDefaultEnvironmentAssetId{0x5ea6b8f372d64c21ULL,
                                                                0x8f31685d28a745d0ULL};
inline constexpr const char* kDefaultEnvironmentVfsPath = "/engine/kiara_1_dawn.ductenv";
inline constexpr duct::core::AssetId kPreviewMeshAssetId{0x9fb4416c2a4c4c2eULL,
                                                         0xaa3b8d3c6dc54a01ULL};
inline constexpr const char* kPreviewMeshVfsPath = "/engine/scene_preview.ductmesh";
inline constexpr duct::core::AssetId kPreviewTextureAssetId{0x2cf17d451cf54bc5ULL,
                                                            0x957ae9db58b54a7fULL};
inline constexpr const char* kPreviewTextureVfsPath = "/engine/scene_preview_0.ducttex";
inline constexpr duct::core::AssetId kPreviewMaterialAssetId{0x40647834f84f4516ULL,
                                                             0xb0d2b8d6fef14a29ULL};
inline constexpr const char* kPreviewMaterialVfsPath = "/engine/scene_preview_0.ductmat";
inline constexpr duct::core::AssetId kEditorBoxMeshAssetId{0x3c8a1e72b6d04f19ULL,
                                                           0x91f4c7a05e2b486dULL};
inline constexpr const char* kEditorBoxMeshVfsPath = "/engine/editor_box.ductmesh";
inline constexpr duct::core::AssetId kPreviewSphereMeshAssetId{0x8540661e3db04566ULL,
                                                               0xa583343eb76bd991ULL};
inline constexpr const char* kPreviewSphereMeshVfsPath = "/engine/preview_sphere.ductmesh";
inline constexpr duct::core::AssetId kEditorBoxMaterialAssetId{0x8d21f9a04c7e4316ULL,
                                                               0xb6e35d18a0479c2fULL};
inline constexpr const char* kEditorBoxMaterialVfsPath = "/engine/editor_box.ductmat";

} // namespace duct::scene_renderer
