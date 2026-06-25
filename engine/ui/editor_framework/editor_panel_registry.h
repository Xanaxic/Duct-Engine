#pragma once

// Editor panel registry — process-local registration of editor panels by
// stable string name + interned handle.
//
// Identity model (spec §2): panels are process-local, compile-time-known
// registrations that NEVER persist to disk. The stable string name
// (e.g. "duct.viewport") is the contract; the EditorPanelId handle is a
// lightweight interned value derived from the name, valid only in this
// process. Persistent identity (asset / scene entity) uses core::AssetId /
// core::SceneEntityId — never these handles.
//
// Lifetime contract: Register copies stableName / displayTitle into
// registry-owned storage. The registry MUST NOT retain string_views from the
// caller (they would dangle after the panel is destroyed).

#include "engine/core/error/result.h"

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace duct::editor_framework {

struct EditorPanelContext;

/// Process-local interned handle. Derived from the stable name; valid only in
/// this process. Not serialized.
struct EditorPanelId {
    std::uint64_t value = 0;
    [[nodiscard]] auto IsValid() const noexcept -> bool { return value != 0; }
    bool operator==(const EditorPanelId&) const = default;
};

enum class EditorDockSlot {
    Center,
    Left,
    Right,
    Bottom,
    Floating,
};

struct EditorPanelDesc {
    std::string_view stableName;   // "duct.viewport" — stable contract
    std::string_view displayTitle; // "Viewport" — may change with locale/version
    EditorDockSlot defaultDockSlot = EditorDockSlot::Center;
    bool openByDefault = true;
};

/// Panel interface. Implementations own their desc (the string_views in desc
/// must point at panel-owned static/long-lived storage).
class IEditorPanel {
  public:
    virtual ~IEditorPanel() = default;
    [[nodiscard]] virtual auto Desc() const noexcept -> const EditorPanelDesc& = 0;
    virtual auto Draw(EditorPanelContext& ctx) -> Result<void> = 0;
};

/// Generic panel for registered surfaces whose concrete implementation is not
/// present yet. Replacements keep the same stable name; duplicate stable names
/// still return Err.
class PlannedStubPanel final : public IEditorPanel {
  public:
    PlannedStubPanel(EditorPanelDesc desc, std::string_view futureOwnerTarget,
                     std::string_view futureDependencies = {});

    [[nodiscard]] auto Desc() const noexcept -> const EditorPanelDesc& override;
    auto Draw(EditorPanelContext& ctx) -> Result<void> override;

  private:
    std::string stableName_;
    std::string displayTitle_;
    std::string futureOwnerTarget_;
    std::string futureDependencies_;
    EditorPanelDesc desc_{};
};

class EditorPanelRegistry {
  public:
    EditorPanelRegistry(); // defined in .cpp (Impl incomplete here)
    ~EditorPanelRegistry();

    EditorPanelRegistry(const EditorPanelRegistry&) = delete;
    auto operator=(const EditorPanelRegistry&) -> EditorPanelRegistry& = delete;
    EditorPanelRegistry(EditorPanelRegistry&&) noexcept; // defined in .cpp (Impl incomplete here)
    auto operator=(EditorPanelRegistry&&) noexcept -> EditorPanelRegistry&; // defined in .cpp

    /// Register a panel. Returns the interned handle. Duplicate stableName
    /// returns Err — no silent overwrite. The registry copies stableName /
    /// displayTitle into its own storage; it does not retain the caller's
    /// string_views.
    [[nodiscard]] auto Register(std::unique_ptr<IEditorPanel> panel) -> Result<EditorPanelId>;

    /// Resolve a stable name to its interned handle. Unknown name returns Err.
    [[nodiscard]] auto Find(std::string_view stableName) const -> Result<EditorPanelId>;

    /// Look up a panel by handle. Invalid handle returns nullptr.
    [[nodiscard]] auto Get(EditorPanelId id) const noexcept -> IEditorPanel*;

    /// Return the registry-owned descriptor for a stable name. Unknown name
    /// returns Err.
    [[nodiscard]] auto FindDesc(std::string_view stableName) const
        -> Result<const EditorPanelDesc*>;

    /// Return registered panel descriptors in draw/registration order. The
    /// string_views in each descriptor point at registry-owned storage and
    /// remain valid until the registry is mutated or destroyed.
    [[nodiscard]] auto Descriptors() const -> std::vector<EditorPanelDesc>;

    /// Return the ImGui label contract used by panels and DockBuilder:
    /// "Title###stableName".
    [[nodiscard]] auto StableLabel(std::string_view stableName) const -> Result<std::string>;

    /// Draw all registered panels that are currently open, in registration
    /// order. Each panel uses its stable ImGui label ("Title###stableName").
    [[nodiscard]] auto DrawAll(EditorPanelContext& ctx) -> Result<void>;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace duct::editor_framework
