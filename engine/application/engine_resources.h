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

[[nodiscard]] auto InitializeEngineResources(resource::AssetRegistry& assetRegistry, io::VFS& vfs,
                                             const std::filesystem::path& engineResourceRoot)
    -> Result<void>;

} // namespace duct::app
