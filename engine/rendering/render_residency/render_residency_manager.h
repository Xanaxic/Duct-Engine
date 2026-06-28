#pragma once

#include <cstdint>

namespace duct::render_residency {

struct RenderResidencyMetrics {
    std::uint32_t residentMeshCount = 0;
    std::uint32_t residentTextureCount = 0;
    std::uint32_t residentMaterialCount = 0;
    std::uint32_t residentEnvironmentCount = 0;
    std::uint64_t residentBytes = 0;
    std::uint64_t uploadBytes = 0;
    std::uint32_t failedRequests = 0;
    std::uint32_t evictionRequests = 0;
};

class RenderResidencyManager {
  public:
    [[nodiscard]] auto Metrics() const noexcept -> const RenderResidencyMetrics&;

  private:
    RenderResidencyMetrics metrics_{};
};

} // namespace duct::render_residency
