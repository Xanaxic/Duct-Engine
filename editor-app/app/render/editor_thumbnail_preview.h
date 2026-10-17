#pragma once

#include "engine/core/identity/artifact_id.h"
#include "engine/rendering/render_runtime/render_view_request.h"
#include "engine/resource/asset_manifest.h"
#include "engine/resource/resource_types/material_resource.h"
#include "engine/resource/resource_types/mesh_resource.h"
#include "engine/resource/resource_types/texture_resource.h"

#include <atomic>
#include <memory>
#include <string>
#include <variant>
#include <vector>

namespace duct::asset_database {
struct Catalog;
}
namespace duct::render_runtime {
class Instance;
}
namespace duct::resource {
class Registry;
class AssetRegistry;
} // namespace duct::resource

namespace duct::editor {

struct ThumbnailDependency {
    core::AssetId asset;
    core::ArtifactId artifact;
};

struct PreparedThumbnail {
    struct Resource {
        core::AssetId asset;
        std::string path;
        std::variant<resource::MeshResource, resource::MaterialResource, resource::TextureResource>
            value;
    };
    std::vector<Resource> resources;
    std::vector<ThumbnailDependency> dependencies;
    core::AssetId mesh;
    std::vector<core::AssetId> materials;
};

// Runs entirely on the worker's independent VFS/Registry. The returned values own their bytes.
[[nodiscard]] auto PrepareThumbnail(core::AssetId asset, const asset_database::Catalog& catalog,
                                    resource::Registry& resources, resource::AssetRegistry& assets,
                                    const std::atomic_bool& cancelled) -> Result<PreparedThumbnail>;

class ThumbnailPreview {
  public:
    ThumbnailPreview();
    ~ThumbnailPreview();
    [[nodiscard]] static auto OutputId() -> render::OutputId;
    [[nodiscard]] auto Initialize(render_runtime::Instance& runtime) -> Result<void>;
    [[nodiscard]] auto Adopt(PreparedThumbnail content, resource::Registry& resources)
        -> Result<void>;
    [[nodiscard]] auto Request(render::FrameKind kind, rhi::ClearColor clear) const
        -> render_runtime::ViewRequest;
    void Clear();
    [[nodiscard]] auto Shutdown(render_runtime::Instance& runtime) -> Result<void>;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace duct::editor
