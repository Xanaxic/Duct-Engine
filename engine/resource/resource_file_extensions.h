#pragma once

#include <string_view>

namespace duct::resource {

inline constexpr std::string_view kMeshFileExtension = ".ductmesh";
inline constexpr std::string_view kMaterialFileExtension = ".ductmat";
inline constexpr std::string_view kTextureFileExtension = ".ducttex";
inline constexpr std::string_view kEnvironmentFileExtension = ".ductenv";
inline constexpr std::string_view kIrradianceVolumeFileExtension = ".ductirradiance";
inline constexpr std::string_view kLightmapFileExtension = ".ductlightmap";
inline constexpr std::string_view kReflectionProbeFileExtension = ".ductreflection";

} // namespace duct::resource
