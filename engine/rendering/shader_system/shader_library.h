#pragma once

#include "engine/rendering/shader_system/shader_types.h"

#include <filesystem>
#include <vector>

namespace duct::shader {

class ShaderLibrary final {
  public:
    [[nodiscard]] static auto LoadFromPackageRoot(const std::filesystem::path& packageRoot)
        -> Result<ShaderLibrary>;

    [[nodiscard]] auto FindVariant(const ShaderVariantKey& key, rhi::Backend backend) const
        -> Result<ShaderPackage>;
    [[nodiscard]] auto FindVariantStage(const ShaderVariantKey& key, ShaderStage stage,
                                        rhi::Backend backend) const -> Result<ShaderPackage>;

    [[nodiscard]] auto Packages() const noexcept -> std::span<const ShaderPackage> {
        return packages_;
    }

  private:
    std::filesystem::path packageRoot_;
    std::vector<ShaderPackage> packages_;
};

} // namespace duct::shader
