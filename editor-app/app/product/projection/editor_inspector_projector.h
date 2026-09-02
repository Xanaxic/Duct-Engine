#pragma once

#include "editor-app/app/product/editor_product_frame_snapshot.h"
#include "engine/core/error/result.h"
#include "engine/core/identity/scene_entity_id.h"
#include "engine/core/reflection/type_registry.h"
#include "engine/ui/editor_surfaces/editor_inspector_surface.h"

#include <cstdint>
#include <optional>
#include <string>
#include <unordered_set>
#include <vector>

namespace duct::editor_framework {
class EditorReflectionContext;
} // namespace duct::editor_framework

namespace duct::scene {
class SceneWorld;
} // namespace duct::scene

namespace duct::editor {

struct EditorInspectorPropertyAddress {
    core::SceneEntityId entity{};
    std::uint64_t componentTypeHash = 0;
    std::string propertyName{};
    core::PropertyType propertyType = core::PropertyType::Unknown;
    std::size_t propertySize = 0;

    bool operator==(const EditorInspectorPropertyAddress&) const = default;
};

struct EditorInspectorSectionAddress {
    std::uint64_t componentTypeHash = 0;

    bool operator==(const EditorInspectorSectionAddress&) const = default;
};

struct EditorInspectorUiState {
    float scrollOffset = 0.0F;
    std::unordered_set<std::uint64_t> collapsedComponents{};
};

struct EditorInspectorProjectorInput {
    const scene::SceneWorld* sceneWorld = nullptr;
    const editor_framework::EditorReflectionContext* reflection = nullptr;
    EditorProductFrameView frame{};
    const EditorInspectorUiState* uiState = nullptr;
    std::optional<EditorUiKey> editingProperty{};
};

class EditorInspectorProjection final {
  public:
    [[nodiscard]] static auto Project(const EditorInspectorProjectorInput& input)
        -> Result<EditorInspectorProjection>;

    EditorInspectorProjection(const EditorInspectorProjection&) = delete;
    auto operator=(const EditorInspectorProjection&) -> EditorInspectorProjection& = delete;
    EditorInspectorProjection(EditorInspectorProjection&& other) noexcept;
    auto operator=(EditorInspectorProjection&& other) noexcept -> EditorInspectorProjection&;

    [[nodiscard]] auto Model() const noexcept -> const EditorInspectorModel&;
    [[nodiscard]] auto ResolveProperty(EditorUiKey key) const
        -> Result<EditorInspectorPropertyAddress>;
    [[nodiscard]] auto ResolveSection(EditorUiKey key) const
        -> Result<EditorInspectorSectionAddress>;

  private:
    enum class StoredRowKind : std::uint8_t {
        Bool,
        Integer,
        Float,
        Float3,
        Enum,
        Text,
        Unsupported,
    };

    struct EnumOptionStorage {
        std::string label{};
        std::uint64_t rawValue = 0;
    };

    struct PropertyStorage {
        EditorUiKey key{};
        EditorInspectorPropertyAddress address{};
        std::string label{};
        std::string typeLabel{};
        StoredRowKind kind = StoredRowKind::Unsupported;
        EditorInspectorPropertyAccess access = EditorInspectorPropertyAccess::ReadOnly;
        EditorInspectorPropertyValue value{};
        bool editing = false;
        std::string textValue{};
        std::vector<EnumOptionStorage> enumOptions{};
        std::vector<EditorInspectorEnumOptionModel> enumOptionViews{};
    };

    struct SectionStorage {
        EditorUiKey key{};
        EditorInspectorSectionAddress address{};
        std::string title{};
        bool expanded = true;
        std::vector<PropertyStorage> properties{};
        std::vector<EditorInspectorRowModel> rowViews{};
    };

    EditorInspectorProjection() = default;
    void RebuildViews();

    std::string identityName_{};
    std::string identityType_{};
    std::string identityStatus_{};
    std::string emptyMessage_{};
    float scrollOffset_ = 0.0F;
    std::vector<SectionStorage> sections_{};
    std::vector<EditorInspectorSectionModel> sectionViews_{};
    EditorInspectorModel model_{};
};

[[nodiscard]] auto ValidateEditorInspectorUiState(const EditorInspectorUiState& state)
    -> Result<void>;

} // namespace duct::editor
