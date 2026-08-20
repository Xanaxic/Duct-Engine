#pragma once

#include "engine/core/error/result.h"

#include <string>
#include <string_view>

namespace duct::editor {

struct EditorPaneServiceProjectorInput {
    bool assetBrowserReady = false;
    std::string_view assetBrowserUnavailableReason{};
    bool outputLogReady = false;
    std::string_view outputLogUnavailableReason{};
};

class EditorPaneServiceProjection final {
  public:
    [[nodiscard]] static auto Project(const EditorPaneServiceProjectorInput& input)
        -> Result<EditorPaneServiceProjection>;

    [[nodiscard]] auto AssetBrowserReady() const noexcept -> bool { return assetBrowserReady_; }
    [[nodiscard]] auto AssetBrowserUnavailableReason() const noexcept -> std::string_view {
        return assetBrowserUnavailableReason_;
    }
    [[nodiscard]] auto OutputLogReady() const noexcept -> bool { return outputLogReady_; }
    [[nodiscard]] auto OutputLogUnavailableReason() const noexcept -> std::string_view {
        return outputLogUnavailableReason_;
    }

  private:
    bool assetBrowserReady_ = false;
    std::string assetBrowserUnavailableReason_{};
    bool outputLogReady_ = false;
    std::string outputLogUnavailableReason_{};
};

} // namespace duct::editor
