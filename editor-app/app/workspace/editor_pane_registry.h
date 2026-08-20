#pragma once

#include "editor_pane_identity.h"
#include "editor_pane_provider.h"
#include "engine/core/error/result.h"

#include <cstddef>
#include <memory>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

namespace duct::editor {

struct EditorPaneRegistration {
    EditorPaneDescriptor descriptor{};
    std::unique_ptr<IEditorPaneProvider> provider{};
};

struct EditorPaneRegistryEntry {
    EditorPaneTypeId typeId{};
    EditorPaneDescriptor descriptor{};
    std::unique_ptr<IEditorPaneProvider> provider{};
};

struct EditorPaneResolvedRegistration {
    EditorPaneTypeId typeId{};
    const EditorPaneDescriptor* descriptor = nullptr;
    const IEditorPaneProvider* provider = nullptr;
};

class FrozenEditorPaneRegistry final {
  public:
    FrozenEditorPaneRegistry(const FrozenEditorPaneRegistry&) = delete;
    auto operator=(const FrozenEditorPaneRegistry&) -> FrozenEditorPaneRegistry& = delete;
    FrozenEditorPaneRegistry(FrozenEditorPaneRegistry&&) noexcept;
    auto operator=(FrozenEditorPaneRegistry&&) noexcept -> FrozenEditorPaneRegistry&;
    ~FrozenEditorPaneRegistry();

    [[nodiscard]] auto Resolve(const EditorPaneStableKey& key) const
        -> Result<EditorPaneResolvedRegistration>;
    [[nodiscard]] auto Resolve(EditorPaneTypeId typeId) const
        -> Result<EditorPaneResolvedRegistration>;
    [[nodiscard]] auto Entries() const noexcept -> std::span<const EditorPaneRegistryEntry> {
        return entries_;
    }
    [[nodiscard]] auto Size() const noexcept -> std::size_t { return entries_.size(); }

  private:
    friend class EditorPaneRegistry;
    explicit FrozenEditorPaneRegistry(std::vector<EditorPaneRegistryEntry> entries);

    std::vector<EditorPaneRegistryEntry> entries_{};
    std::unordered_map<std::string, std::size_t> byKey_{};
    std::unordered_map<std::uint64_t, std::size_t> byTypeId_{};
};

class EditorPaneRegistry final {
  public:
    EditorPaneRegistry() = default;
    EditorPaneRegistry(const EditorPaneRegistry&) = delete;
    auto operator=(const EditorPaneRegistry&) -> EditorPaneRegistry& = delete;
    EditorPaneRegistry(EditorPaneRegistry&&) noexcept = default;
    auto operator=(EditorPaneRegistry&&) noexcept -> EditorPaneRegistry& = default;

    [[nodiscard]] auto RegisterPane(EditorPaneRegistration registration) -> Result<void>;
    [[nodiscard]] auto Freeze() -> Result<FrozenEditorPaneRegistry>;

  private:
    std::vector<EditorPaneRegistration> pending_{};
    bool frozen_ = false;
};

[[nodiscard]] auto ResolveEditorPaneLayoutContract(const FrozenEditorPaneRegistry& registry,
                                                   const EditorPaneStableKey& key)
    -> Result<EditorPaneLayoutContract>;

} // namespace duct::editor
