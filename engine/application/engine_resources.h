#pragma once

// engine/application/engine_resources.h
//
// Application-owned engine resource bootstrap helpers. These are declared so
// Application tests exercise the same resolve/mount/register path that runtime
// startup uses, instead of copying a partial VFS setup in the test.

#include "engine/application/application.h"
#include "engine/core/config/engine_config.h"
#include "engine/core/error/result.h"

#include <filesystem>
#include <string>

namespace duct::io {
class VFS;
} // namespace duct::io

namespace duct::resource {
class AssetRegistry;
} // namespace duct::resource

namespace duct::app {

[[nodiscard]] auto ResolveEngineResourceRoot(const ApplicationDesc& desc,
                                             const config::EngineConfig& config,
                                             const std::filesystem::path& configPath)
    -> Result<std::filesystem::path>;

/// Resolve the shader package root passed to render-path creation as validated UTF-8 text.
/// Empty `[rendering] shader_dir` uses the compile-time DUCT_SHADER_DIR root. A non-empty value
/// is resolved relative to configPath, matching `[resources] engine_resource_dir`, and must
/// contain the shader_packages.ductshader manifest; a missing manifest returns `InvalidPath`
/// with a migration hint before any render path tries to load the package.
[[nodiscard]] auto ResolveShaderDirectory(const config::EngineConfig& config,
                                          const std::filesystem::path& configPath)
    -> Result<std::string>;

[[nodiscard]] auto InitializeEngineResources(resource::AssetRegistry& assetRegistry, io::VFS& vfs,
                                             const std::filesystem::path& engineResourceRoot)
    -> Result<void>;

} // namespace duct::app
