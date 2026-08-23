#pragma once

#include "editor_pane_identity.h"
#include "editor_pane_provider.h"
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

struct EditorPaneDescriptor {
    EditorPaneStableKey stableKey;
    std::string title;
    ui_theme::EditorIconRole icon = ui_theme::EditorIconRole::EditorPanel;
    EditorPaneCategory category = EditorPaneCategory::Panel;
    EditorPaneCapabilities capabilities = EditorPaneCapabilities::None;
    EditorWorkspaceSizeContract sizeContract;
    std::unique_ptr<IEditorPaneProvider> provider;
};

class FrozenEditorPaneRegistry final {
  public:
    FrozenEditorPaneRegistry(const FrozenEditorPaneRegistry&) = delete;
    auto operator=(const FrozenEditorPaneRegistry&) -> FrozenEditorPaneRegistry& = delete;
    FrozenEditorPaneRegistry(FrozenEditorPaneRegistry&&) noexcept = default;
    auto operator=(FrozenEditorPaneRegistry&&) noexcept -> FrozenEditorPaneRegistry& = default;

    [[nodiscard]] auto Find(const EditorPaneStableKey& stableKey) const
        -> Result<std::reference_wrapper<const EditorPaneDescriptor>>;
    [[nodiscard]] auto Descriptors() const noexcept -> std::span<const EditorPaneDescriptor> {
        return descriptors_;
    }

  private:
    friend class EditorPaneRegistry;
    explicit FrozenEditorPaneRegistry(std::vector<EditorPaneDescriptor> descriptors);

    std::vector<EditorPaneDescriptor> descriptors_;
    std::unordered_map<std::string, std::size_t> descriptorIndexByKey_;
};

class EditorPaneRegistry final {
  public:
    EditorPaneRegistry() = default;
    EditorPaneRegistry(const EditorPaneRegistry&) = delete;
    auto operator=(const EditorPaneRegistry&) -> EditorPaneRegistry& = delete;
    EditorPaneRegistry(EditorPaneRegistry&&) noexcept = default;
    auto operator=(EditorPaneRegistry&&) noexcept -> EditorPaneRegistry& = default;

    [[nodiscard]] auto RegisterPane(EditorPaneDescriptor descriptor) -> Result<void>;
    [[nodiscard]] auto Freeze() -> Result<FrozenEditorPaneRegistry>;

  private:
    std::vector<EditorPaneDescriptor> descriptors_;
    bool frozen_ = false;
};

} // namespace duct::editor
