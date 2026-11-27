#pragma once

#include "engine/rendering/render_core/render_ids.h"
#include "shaders/src/common/irradiance_volume_constants.inc"
#include <cstdint>

namespace duct::render {

inline constexpr std::uint32_t kReflectionProbeSlots = 8;
inline constexpr std::uint32_t kIrradianceVolumeSlots = DUCT_IRRADIANCE_VOLUME_SLOTS;

inline constexpr float kIrradianceNormalBiasScale = 0.02F;
inline constexpr float kIrradianceNormalBiasMaxMeters = 0.02F;
inline constexpr float kIrradianceViewBiasMeters = 0.0F;

// Query shader ABI. Diffuse and specular producers are reported independently.
enum class IndirectLightingSource : std::uint32_t {
    None = 0,
    GlobalEnvironment = 1,
    LocalReflection = 2,
    GlobalAndLocalReflection = 3,
};

struct ReflectionProbeViewDiagnostics {
    OutputId outputId;
    std::uint32_t candidateCount = 0;
    std::uint32_t selectedCount = 0;
    std::uint32_t limit = kReflectionProbeSlots;
    IndirectLightingSource specularSources = IndirectLightingSource::None;
};

// Per-view shader ABI; independent of Scene authoring and the selected environment.
enum class IndirectLightingView : std::uint32_t {
    Normal = 0,
    IndirectOff = 1,
    IndirectOnly = 2,
    AOOnly = 3,
};

} // namespace duct::render
