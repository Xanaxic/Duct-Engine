#pragma once

#include "engine/application/engine_context.h"
#include "engine/application/engine_resources.h"
#include "engine/core/error/result.h"
#include "engine/core/io/vfs.h"
#include "engine/resource/asset_registry.h"
#include "engine/resource/resource_registry.h"

#ifndef DUCT_ENGINE_RESOURCE_DIR
#define DUCT_ENGINE_RESOURCE_DIR "resources/engine"
#endif

namespace duct::editor::test_support {

struct EditorBoxResourceHarness {
    io::VFS vfs{};
    resource::ResourceRegistry resources{vfs};
    resource::AssetRegistry assets{};

    [[nodiscard]] auto Initialize() -> Result<void> {
        return app::MountEngineResourcesAndRegisterBuiltinAssets(assets, vfs,
                                                                 DUCT_ENGINE_RESOURCE_DIR);
    }

    void Bind(app::EngineContext& engine) noexcept {
        engine.vfs = &vfs;
        engine.assetRegistry = &assets;
        engine.resourceRegistry = &resources;
    }
};

} // namespace duct::editor::test_support
