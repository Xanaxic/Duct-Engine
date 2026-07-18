#include "render_path_runtime_contract.h"

#include <utility>

namespace duct::app {

RenderPathRuntimeContract::RenderPathRuntimeContract(std::unique_ptr<IRenderPath> path,
                                                     RenderFrameServices services)
    : path_(std::move(path)), services_(std::move(services)) {}

auto RenderPathRuntimeContract::Path() noexcept -> IRenderPath& {
    return *path_;
}

auto RenderPathRuntimeContract::Path() const noexcept -> const IRenderPath& {
    return *path_;
}

auto RenderPathRuntimeContract::Services() noexcept -> RenderFrameServices& {
    return services_;
}

auto RenderPathRuntimeContract::Services() const noexcept -> const RenderFrameServices& {
    return services_;
}

} // namespace duct::app
