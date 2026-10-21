#pragma once

#include "engine/rendering/render_assets/environment/environment_convolution.h"

#include <filesystem>
#include <string>

namespace duct::asset_importer {
struct EnvironmentImportReport {
    std::string encoderProfile;
    double hdrReadSeconds = 0;
    double convolutionSeconds = 0;
    double encodeSeconds = 0;
    std::size_t bytes = 0;
};
// Standalone HDR import; no project registration. The CLI uses the kiara parameters; small
// inputs can use the same pipeline with smaller convolution extents.
[[nodiscard]] auto
ImportEnvironment(const std::filesystem::path& input, const std::filesystem::path& output,
                  const render_assets::EnvironmentConvolutionParameters& parameters = {})
    -> Result<EnvironmentImportReport>;
} // namespace duct::asset_importer
