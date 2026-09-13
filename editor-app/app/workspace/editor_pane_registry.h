#pragma once

#include "editor_pane_identity.h"
#include "editor_pane_provider.h"
#include "editor_workspace_size.h"
#include "engine/core/error/result.h"
#include "engine/ui/ui_theme/ui_theme_tokens.h"

#include <cstddef>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

namespace duct::editor {

struct PaneDescriptor {
    PaneStableKey stableKey;
    std::string title;
    ui_theme::EditorIconRole icon = ui_theme::EditorIconRole::EditorPanel;
    PaneCategory category = PaneCategory::Panel;
    PaneCapabilities capabilities = PaneCapabilities::None;
    workspace::SizeContract sizeContract;
    std::unique_ptr<IPaneProvider> provider;
};

class FrozenPaneRegistry final {
  public:
    FrozenPaneRegistry(const FrozenPaneRegistry&) = delete;
    auto operator=(const FrozenPaneRegistry&) -> FrozenPaneRegistry& = delete;
    FrozenPaneRegistry(FrozenPaneRegistry&&) noexcept = default;
    auto operator=(FrozenPaneRegistry&&) noexcept -> FrozenPaneRegistry& = default;

    [[nodiscard]] auto Find(const PaneStableKey& stableKey) const
        -> Result<std::reference_wrapper<const PaneDescriptor>>;
    [[nodiscard]] auto Descriptors() const noexcept -> std::span<const PaneDescriptor> {
        return descriptors_;
    }

  private:
    friend class PaneRegistry;
    explicit FrozenPaneRegistry(std::vector<PaneDescriptor> descriptors);

    std::vector<PaneDescriptor> descriptors_;
    std::unordered_map<std::string, std::size_t> descriptorIndexByKey_;
};

class PaneRegistry final {
  public:
    PaneRegistry() = default;
    PaneRegistry(const PaneRegistry&) = delete;
    auto operator=(const PaneRegistry&) -> PaneRegistry& = delete;
    PaneRegistry(PaneRegistry&&) noexcept = default;
    auto operator=(PaneRegistry&&) noexcept -> PaneRegistry& = default;

    [[nodiscard]] auto RegisterPane(PaneDescriptor descriptor) -> Result<void>;
    [[nodiscard]] auto Freeze() -> Result<FrozenPaneRegistry>;

  private:
    std::vector<PaneDescriptor> descriptors_;
    bool frozen_ = false;
};

} // namespace duct::editor
