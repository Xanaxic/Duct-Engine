#pragma once

#include "engine/core/error/result.h"
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/render_runtime/render_view_request.h"
#include "engine/ui/editor_surfaces/editor_asset_browser_model.h"

#include <memory>
#include <span>
#include <string>

namespace duct::jobs {
class JobSystem;
}
namespace duct::shader {
class Library;
}
namespace duct::render_runtime {
class Instance;
}
namespace duct::resource {
class Registry;
class AssetRegistry;
} // namespace duct::resource
namespace duct::editor {

class ProductUiHost;
struct ProjectAssetSnapshot;

// Editor render-path owned. Workers retain requests/mailboxes only; GPU operations stay on owner.
class AssetThumbnails {
  public:
    AssetThumbnails();
    ~AssetThumbnails();
    [[nodiscard]] auto Initialize(rhi::Device& device, ProductUiHost& host, jobs::JobSystem& jobs,
                                  std::uint32_t frameSlots, const shader::Library& shaders,
                                  render_runtime::Instance& runtime) -> Result<void>;
    [[nodiscard]] auto Prepare(const std::shared_ptr<const ProjectAssetSnapshot>& project)
        -> Result<void>;
    [[nodiscard]] auto Lookup(std::string_view browserId) const -> asset_browser::Thumbnail;
    [[nodiscard]] auto ObserveVisible(std::span<const std::string> browserIds) -> Result<void>;
    [[nodiscard]] auto PreparePreview(resource::Registry& resources,
                                      resource::AssetRegistry& assets, render::FrameKind kind,
                                      rhi::ClearColor clear)
        -> Result<std::optional<render_runtime::ViewRequest>>;
    [[nodiscard]] auto BuildFrameGraph(frame_graph::Builder& builder,
                                       rhi::FrameResourceContext frame)
        -> Result<frame_graph::ResourceHandle>;
    void ConfirmSubmission();
    void AbortFrame();
    [[nodiscard]] auto RegisterUiTexture(ProductUiHost& host) -> Result<void>;
    [[nodiscard]] auto ShutdownAfterDrain(ProductUiHost& host, bool deviceLost) -> Result<void>;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace duct::editor
