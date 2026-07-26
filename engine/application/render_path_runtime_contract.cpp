#include "render_path_runtime_contract.h"

#include <utility>

namespace duct::app {

RenderPathRuntimeContract::RenderPathRuntimeContract(
    std::unique_ptr<IRenderPath> path, RenderFrameServices services,
    ISupplementalPresentationPath* supplementalPresentation)
    : path_(std::move(path)), services_(std::move(services)),
      supplementalPresentation_(supplementalPresentation) {}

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

auto RenderPathRuntimeContract::SupplementalPresentation() noexcept
    -> ISupplementalPresentationPath* {
    return supplementalPresentation_;
}

auto RenderPathRuntimeContract::SupplementalPresentation() const noexcept
    -> const ISupplementalPresentationPath* {
    return supplementalPresentation_;
}

} // namespace duct::app
