#pragma once

#include "editor-app/app/product/interaction/editor_scene_lock_source.h"

#include "editor-app/app/product/editor_product_frame_snapshot.h"
#include "engine/core/error/result.h"
#include "engine/core/identity/scene_entity_id.h"
#include "engine/core/reflection/type_registry.h"
#include "engine/ui/editor_surfaces/editor_inspector_surface.h"

#include <compare>
#include <cstdint>
#include <functional>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace duct::editor_framework {
class ReflectionContext;
} // namespace duct::editor_framework

namespace duct::resource {
class AssetRegistry;
}

namespace duct::scene {
class World;
} // namespace duct::scene

namespace duct::editor {

struct LightingProbeState;
struct LightingVolumeState;
struct ProjectAssetSnapshot;

struct InspectorPropertyAddress {
    core::SceneEntityId entity{};
    std::uint64_t componentTypeHash = 0;
    std::string propertyName{};
    core::PropertyType propertyType = core::PropertyType::Unknown;
    std::size_t propertySize = 0;

    bool operator==(const InspectorPropertyAddress&) const = default;
};

enum class InspectorSectionPart {
    Component,
    Exposure,
    AmbientOcclusion,
    Bloom,
    Fog,
    Swell,
    Optics,
    Foam,
    OceanQuality
};

[[nodiscard]] constexpr bool IsInspectorSectionExpandedByDefault(InspectorSectionPart part) {
    return part != InspectorSectionPart::Swell && part != InspectorSectionPart::Optics &&
           part != InspectorSectionPart::Foam && part != InspectorSectionPart::OceanQuality;
}

struct InspectorSectionAddress {
    std::uint64_t componentTypeHash = 0;

    InspectorSectionPart part = InspectorSectionPart::Component;
    auto operator<=>(const InspectorSectionAddress&) const = default;
};

struct InspectorUiState {
    float scrollOffset = 0.0F;
    std::set<InspectorSectionAddress> sectionExpansionOverrides{};
    editor_widgets::ColorPickerState colorPicker{};
    inspector::RotationEditState rotationEdit{};
};

struct InspectorProjectorInput {
    const scene::World* sceneWorld = nullptr;
    const editor_framework::ReflectionContext* reflection = nullptr;
    ProductFrameView frame{};
    const InspectorUiState* uiState = nullptr;
    std::optional<UiKey> editingProperty{};
    bool readOnly = false;
    std::optional<SceneLockSource> lockSource{};
    bool layerEditable = true;
    std::function<LightingProbeState(core::SceneEntityId)> reflectionStatus;
    std::string lightingActivity;
    std::function<LightingVolumeState(core::SceneEntityId)> irradianceStatus;
    const ProjectAssetSnapshot* projectAssets = nullptr;
    const resource::AssetRegistry* assetRegistry = nullptr;
};

class InspectorProjection final {
  public:
    [[nodiscard]] static auto Project(const InspectorProjectorInput& input)
        -> Result<InspectorProjection>;

    InspectorProjection(const InspectorProjection&) = delete;
    auto operator=(const InspectorProjection&) -> InspectorProjection& = delete;
    InspectorProjection(InspectorProjection&& other) noexcept;
    auto operator=(InspectorProjection&& other) noexcept -> InspectorProjection&;

    [[nodiscard]] auto Model() const noexcept -> const inspector::Model&;
    [[nodiscard]] auto ResolveLayer(std::size_t index) const -> Result<scene::SceneLayerId>;
    [[nodiscard]] auto QuickProperties() const noexcept
        -> std::span<const inspector::QuickProperty>;
    [[nodiscard]] auto QuickPropertiesIcon() const noexcept
        -> std::optional<ui_theme::EditorIconRole> {
        return quickPropertiesIcon_;
    }
    [[nodiscard]] auto ResolveProperty(UiKey key) const -> Result<InspectorPropertyAddress>;
    [[nodiscard]] auto ResolveSection(UiKey key) const -> Result<InspectorSectionAddress>;
    [[nodiscard]] auto ResolveAction(UiKey key) const -> Result<core::SceneEntityId>;

  private:
    enum class StoredRowKind : std::uint8_t {
        Bool,
        Integer,
        Float,
        Float3,
        Color,
        Rotation,
        Enum,
        AssetChoice,
        Text,
        Action,
        Unsupported,
    };

    struct EnumOptionStorage {
        std::string label{};
        std::uint64_t rawValue = 0;
        std::string_view hint{};
    };

    struct AssetChoiceStorage {
        core::AssetId asset{};
        std::string label;
        bool disabled = false;
    };

    struct PropertyStorage {
        UiKey key{};
        UiKey quickKey{};
        std::string_view quickLabel{};
        std::string_view quickSuffix{};
        InspectorPropertyAddress address{};
        std::string label{};
        std::string typeLabel{};
        StoredRowKind kind = StoredRowKind::Unsupported;
        inspector::PropertyAccess access = inspector::PropertyAccess::ReadOnly;
        inspector::PropertyValue value{};
        std::optional<inspector::PropertyValue> defaultValue{};
        bool showMeter = false;
        std::optional<core::AssetId> defaultAsset{};
        bool editing = false;
        std::string textValue{};
        std::string quickReadout{};
        std::string secondaryText{};
        float step = 0.01F;
        bool rejectOutOfRangeText = false;
        std::optional<float> minimum{};
        std::optional<float> maximum{};
        int precision = 3;
        std::string_view hint{};
        editor_widgets::NumberUnit unit = editor_widgets::NumberUnit::None;
        bool warning = false;
        bool error = false;
        bool muted = false;
        bool fullWidth = false;
        float advance = 24.0F;
        std::string diagnostic;
        std::vector<EnumOptionStorage> enumOptions{};
        std::vector<inspector::EnumOptionModel> enumOptionViews{};
        inspector::EnumPresentation enumPresentation = inspector::EnumPresentation::Select;
        core::AssetId selectedAsset{};
        std::vector<AssetChoiceStorage> assetChoices;
        std::vector<inspector::AssetChoice> assetChoiceViews;
    };

    struct SectionStorage {
        UiKey key{};
        InspectorSectionAddress address{};
        std::string title{};
        bool expanded = true;
        bool quick = false;
        std::vector<PropertyStorage> properties{};
        std::vector<inspector::RowModel> rowViews{};
    };

    InspectorProjection() = default;
    void RebuildViews();

    std::string identityName_{};
    std::vector<scene::SceneLayer> layers_;
    std::vector<std::string> layerKeys_;
    std::vector<inspector::LayerOption> layerOptions_;
    std::optional<std::size_t> selectedLayer_{};
    bool layerEditable_ = false;
    std::string identityType_{};
    std::string identityStatus_{};
    bool identityLocked_ = false;
    ui_theme::EditorIconRole identityIcon_ = ui_theme::EditorIconRole::EditorObject;
    std::string emptyMessage_{};
    float scrollOffset_ = 0.0F;
    std::vector<SectionStorage> sections_{};
    std::vector<inspector::SectionModel> sectionViews_{};
    std::vector<inspector::QuickProperty> quickProperties_{};
    std::optional<ui_theme::EditorIconRole> quickPropertiesIcon_{};
    std::optional<UiKey> editingProperty_{};
    inspector::Model model_{};
};

[[nodiscard]] auto ValidateInspectorUiState(const InspectorUiState& state) -> Result<void>;

} // namespace duct::editor
