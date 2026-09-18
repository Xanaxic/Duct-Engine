#pragma once

#include "engine/rendering/shader_system/shader_types.h"

#include <filesystem>
#include <vector>

namespace duct::shader {

/// File name of the versioned shader package manifest expected in a package root.
inline constexpr const char* kPackageManifestName = "shader_packages.ductshader";

class Library final {
  public:
    [[nodiscard]] static auto LoadFromPackageRoot(const std::filesystem::path& packageRoot)
        -> Result<Library>;

    [[nodiscard]] auto FindVariant(const VariantKey& key, rhi::Backend backend) const
        -> Result<Package>;
    [[nodiscard]] auto FindVariantStage(const VariantKey& key, Stage stage,
                                        rhi::Backend backend) const -> Result<Package>;

    [[nodiscard]] auto Packages() const noexcept -> std::span<const Package> { return packages_; }

  private:
    std::filesystem::path packageRoot_;
    std::vector<Package> packages_;
};

} // namespace duct::shader
