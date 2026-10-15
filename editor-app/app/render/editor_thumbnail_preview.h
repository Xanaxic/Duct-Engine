#pragma once

#include "engine/core/identity/artifact_id.h"
#include "engine/rendering/render_runtime/render_view_request.h"
#include "engine/resource/asset_manifest.h"

#include <memory>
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

class ThumbnailPreview {
  public:
    ThumbnailPreview();
    ~ThumbnailPreview();
    [[nodiscard]] static auto OutputId() -> render::OutputId;
    [[nodiscard]] auto Initialize(render_runtime::Instance& runtime) -> Result<void>;
    [[nodiscard]] auto Prepare(core::AssetId asset, const asset_database::Catalog& catalog,
                               resource::Registry& resources, resource::AssetRegistry& assets,
                               std::uint64_t& loadPeakNs)
        -> Result<std::vector<ThumbnailDependency>>;
    [[nodiscard]] auto Request(render::FrameKind kind, rhi::ClearColor clear) const
        -> render_runtime::ViewRequest;
    void Clear();
    [[nodiscard]] auto Shutdown(render_runtime::Instance& runtime) -> Result<void>;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace duct::editor
