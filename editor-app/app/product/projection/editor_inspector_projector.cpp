#include "editor-app/app/product/projection/editor_inspector_projector.h"
#include "editor-app/app/product/editor_lighting_bake.h"
#include "editor-app/app/product/editor_project_assets.h"
#include "editor-app/app/product/projection/editor_entity_identity.h"
#include "engine/resource/asset_registry.h"
#include "engine/resource/resource_types/environment_resource.h"

#include "engine/camera/camera_component.h"
#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/math/epsilon.h"
#include "engine/ecs/component_inspector_registry.h"
#include "engine/ecs/world.h"
#include "engine/scene/components/environment.h"
#include "engine/scene/components/irradiance_volume.h"
#include "engine/scene/components/light.h"
#include "engine/scene/components/mesh_renderer.h"
#include "engine/scene/components/ocean.h"
#include "engine/scene/components/reflection_probe.h"
#include "engine/scene/components/transform.h"
#include "engine/scene/scene_world.h"
#include "engine/ui/editor_documents/create_entity_command.h"
#include "engine/ui/editor_framework/editor_reflection_context.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <limits>
#include <string_view>
#include <type_traits>
#include <utility>

namespace duct::editor {

namespace {

[[nodiscard]] auto HumanizeIdentifier(std::string_view value) -> std::string {
    const std::size_t namespaceEnd = value.rfind("::");
    if (namespaceEnd != std::string_view::npos) {
        value.remove_prefix(namespaceEnd + 2);
    }
    std::string result;
    result.reserve(value.size() + 4);
    for (std::size_t index = 0; index < value.size(); ++index) {
        const unsigned char current = static_cast<unsigned char>(value[index]);
        const bool upper = std::isupper(current) != 0;
        const bool previousLower =
            index > 0 && std::islower(static_cast<unsigned char>(value[index - 1])) != 0;
        if (index > 0 && upper && previousLower) {
            result.push_back(' ');
        }
        if (index == 0) {
            result.push_back(static_cast<char>(std::toupper(current)));
        } else {
            result.push_back(static_cast<char>(current));
        }
    }
    return result;
}

[[nodiscard]] auto SunStatus(const scene::World& scene) -> std::string {
    const auto& world = scene.GetWorld();
    ecs::EntityHandle entity{};
    const scene::DirectionalLight* sun = nullptr;
    std::uint32_t count = 0;
    world.ForEachEntityWith<const scene::DirectionalLight>([&](auto e, const auto& light) {
        entity = e;
        sun = &light;
        ++count;
    });
    if (count > 1)
        return "Multiple Directional Lights · keep one";
    if (count == 0)
        return "Default (60° · add Directional Light)";
    const auto* local = world.TryGetComponent<scene::Transform>(entity);
    if (!local || !scene::HasFiniteDirectionalLightFields(*sun))
        return "Default (60° · check Directional Light)";
    auto rotation = local->rotation;
    // Read authored transforms, including an edit not yet flushed to LocalToWorld.
    for (auto parent = scene.GetParent(entity); parent; parent = scene.GetParent(*parent)) {
        if (const auto* transform = world.TryGetComponent<scene::Transform>(*parent))
            rotation = transform->rotation * rotation;
    }
    auto direction = math::TryNormalize(rotation.RotateVector({0.0F, 0.0F, -1.0F}));
    if (direction.IsErr())
        return "Default (60° · check Directional Light)";
    const float degrees =
        std::asin(std::clamp(direction.Unwrap().y, -1.0F, 1.0F)) * (180.0F / math::kPi);
    std::array<char, 16> number{};
    const auto end = std::to_chars(number.data(), number.data() + number.size(), degrees,
                                   std::chars_format::fixed, 1)
                         .ptr;
    return "Directional Light (" + std::string(number.data(), end) + "°)";
}

[[nodiscard]] auto PropertyTypeLabel(core::PropertyType type) noexcept -> std::string_view {
    using PT = core::PropertyType;
    switch (type) {
    case PT::Bool:
        return "Boolean";
    case PT::Int8:
    case PT::Int16:
    case PT::Int32:
    case PT::Int64:
        return "Integer";
    case PT::Uint8:
    case PT::Uint16:
    case PT::Uint32:
    case PT::Uint64:
        return "Unsigned Integer";
    case PT::Float32:
        return "Float";
    case PT::Float64:
        return "Double";
    case PT::String:
        return "Text";
    case PT::Float2:
        return "Float2";
    case PT::Float3:
        return "Float3";
    case PT::Float4:
        return "Float4";
    case PT::Double2:
        return "Double2";
    case PT::Double3:
        return "Double3";
    case PT::Double4:
        return "Double4";
    case PT::Quat:
        return "Quaternion";
    case PT::EntityHandle:
        return "Runtime Entity";
    case PT::ResourceHandle:
        return "Runtime Resource";
    case PT::AssetId:
        return "Asset";
    case PT::SceneEntityId:
        return "Scene Entity";
    case PT::Enum:
        return "Enum";
    case PT::Array:
        return "Asset List";
    case PT::Unknown:
        return "Unsupported";
    }
    return "Unsupported";
}

[[nodiscard]] auto ReadEnumRawValue(const core::PropertyInfo& property, const void* instance)
    -> Result<std::uint64_t> {
    if (core::EnumRawValueMask(property.size) == 0) {
        return Result<std::uint64_t>::Err(ErrorCode::InvalidData,
                                          "Inspector enum has an invalid underlying size",
                                          ErrorSubsystem::Editor);
    }
    std::uint64_t raw = 0;
    DUCT_TRY(property.CopyValue(instance, &raw));
    return Result<std::uint64_t>::Ok(core::CanonicalizeEnumRawValue(raw, property.size));
}

template <typename T>
[[nodiscard]] auto ReadProperty(const core::PropertyInfo& property, const void* instance)
    -> Result<T> {
    auto value = property.GetValue<T>(instance);
    if (value.IsErr()) {
        return Result<T>::Err(std::move(value).TakeError());
    }
    return value;
}

struct QuickField {
    std::string_view name;
    std::string_view label{};
    std::string_view suffix{};
};

struct QuickGroup {
    std::uint64_t component;
    std::optional<ui_theme::EditorIconRole> icon;
    std::span<const QuickField> fields;
    bool light = false;
};

[[nodiscard]] auto FindQuickGroup(std::uint64_t component) -> const QuickGroup* {
    using Role = ui_theme::EditorIconRole;
    static constexpr QuickField directional[]{{"color"}, {"intensity", "Int"}};
    static constexpr QuickField point[]{
        {"enabled"}, {"color"}, {"intensity", "Int", " cd"}, {"range", "Rng"}};
    static constexpr QuickField spot[]{
        {"enabled"}, {"color"}, {"intensity", "Int", " cd"}, {"outerHalfAngle", "Outer"}};
    static constexpr QuickField rectangle[]{
        {"enabled"}, {"color"}, {"luminance", "Lum", " cd/m²"}, {"width", "W"}, {"height", "H"}};
    static constexpr QuickField mesh[]{{"visible", "Render"}};
    static constexpr QuickField reflection[]{{"priority", "Pri"}, {"blendDistance", "Blend"}};
    static constexpr QuickField irradiance[]{{"spacing", "Spacing"}};
    static const auto rectangleIcon = []() -> std::optional<Role> {
        const auto& roles = ui_theme::kEditorIconRoles;
        const auto role =
            std::ranges::find(roles, "EditorAreaLight", &ui_theme::EditorIconRoleInfo::stableName);
        if (role == roles.end())
            return std::nullopt;
        return role->role;
    }();
    static const QuickGroup groups[]{
        {scene::DirectionalLight::StaticTypeHash(), Role::EditorLight, directional, true},
        {scene::PointLight::StaticTypeHash(), Role::EditorPointLight, point, true},
        {scene::SpotLight::StaticTypeHash(), Role::EditorSpotLight, spot, true},
        {scene::RectangleLight::StaticTypeHash(), rectangleIcon, rectangle, true},
        {scene::MeshRenderer::StaticTypeHash(), Role::EditorMesh, mesh},
        {scene::ReflectionProbe::StaticTypeHash(), Role::EditorReflectionProbe, reflection},
        {scene::IrradianceVolume::StaticTypeHash(), Role::EditorIrradianceVolume, irradiance},
    };
    const auto found = std::ranges::find(groups, component, &QuickGroup::component);
    return found == std::end(groups) ? nullptr : found;
}

} // namespace

auto ValidateInspectorUiState(const InspectorUiState& state) -> Result<void> {
    if (!std::isfinite(state.scrollOffset) || state.scrollOffset < 0.0F ||
        (!state.sectionExpansionOverrides.empty() &&
         state.sectionExpansionOverrides.begin()->componentTypeHash == 0)) {
        return Result<void>::Err(ErrorCode::InvalidData, "Product Inspector UI state is invalid",
                                 ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

auto InspectorProjection::Project(const InspectorProjectorInput& input)
    -> Result<InspectorProjection> {
    if (input.sceneWorld == nullptr || input.reflection == nullptr || input.uiState == nullptr ||
        input.frame.frameSerial == 0) {
        return Result<InspectorProjection>::Err(
            ErrorCode::InvalidData,
            "Inspector projection requires a live scene, reflection context, frame, and UI state",
            ErrorSubsystem::Editor);
    }
    DUCT_TRY(ValidateInspectorUiState(*input.uiState));
    if (input.editingProperty.has_value() && !input.editingProperty->IsValid()) {
        return Result<InspectorProjection>::Err(ErrorCode::InvalidData,
                                                "Inspector editing property key is invalid",
                                                ErrorSubsystem::Editor);
    }

    InspectorProjection projection;
    projection.editingProperty_ = input.editingProperty;
    projection.scrollOffset_ = input.uiState->scrollOffset;
    if (!input.frame.primarySelection.has_value()) {
        projection.emptyMessage_ = "Select an object to inspect";
        projection.RebuildViews();
        DUCT_TRY(inspector::ValidateModel(projection.model_));
        return Result<InspectorProjection>::Ok(std::move(projection));
    }

    const core::SceneEntityId selectedId = *input.frame.primarySelection;
    const auto selected = input.sceneWorld->FindBySceneId(selectedId);
    if (!selected.has_value()) {
        if (input.readOnly) {
            projection.emptyMessage_ = "Selected object is no longer present";
            projection.RebuildViews();
            DUCT_TRY(inspector::ValidateModel(projection.model_));
            return Result<InspectorProjection>::Ok(std::move(projection));
        }
        return Result<InspectorProjection>::Err(
            ErrorCode::EntityNotFound,
            "Inspector primary selection no longer resolves in the active scene",
            ErrorSubsystem::Editor);
    }

    projection.identityName_ = input.sceneWorld->GetName(*selected);
    if (projection.identityName_.empty()) {
        projection.identityName_ = FallbackEntityLabel(selectedId);
    }
    const auto selection = input.frame.selectedEntities;
    projection.identityType_ =
        selection.size() > 1 ? std::to_string(selection.size()) + " objects" : "Scene Entity";
    projection.layerEditable_ = input.layerEditable;
    const auto layers = input.sceneWorld->GetLayers();
    projection.layers_.assign(layers.begin(), layers.end());
    const auto selectedLayer = input.sceneWorld->GetEntityLayer(selectedId);
    const bool mixed = std::ranges::any_of(
        selection, [&](auto id) { return input.sceneWorld->GetEntityLayer(id) != selectedLayer; });
    if (!mixed) {
        const auto layer = std::ranges::find(layers, selectedLayer, &scene::SceneLayer::id);
        if (layer != layers.end())
            projection.selectedLayer_ = static_cast<std::size_t>(layer - layers.begin());
    }
    projection.identityIcon_ =
        hierarchy::IconForKind(EntityIdentityKind(input.sceneWorld->GetWorld(), *selected));
    projection.identityStatus_ =
        input.readOnly
            ? "Read only"
            : (input.sceneWorld->HasUnknownComponents(selectedId) ? "Has unknown components"
                                                                  : "Editable");

    if (input.lockSource) {
        projection.identityLocked_ = true;
        projection.identityStatus_ = "Locked";
        if (const auto* layerId = std::get_if<scene::SceneLayerId>(&*input.lockSource)) {
            if (const auto* layer = input.sceneWorld->FindLayer(*layerId))
                projection.identityStatus_ = "Layer: " + layer->name;
        } else if (const auto id = std::get<core::SceneEntityId>(*input.lockSource);
                   id != selectedId) {
            if (const auto handle = input.sceneWorld->FindBySceneId(id)) {
                const auto name = input.sceneWorld->GetName(*handle);
                projection.identityStatus_ = name.empty() ? FallbackEntityLabel(id) : name;
            }
        }
    }

    std::vector<const core::ComponentTypeDesc*> componentTypes;
    input.reflection->Types().ForEachComponent(
        [&componentTypes](const core::ComponentTypeDesc& desc) {
            componentTypes.push_back(&desc);
        });
    std::sort(componentTypes.begin(), componentTypes.end(),
              [](const core::ComponentTypeDesc* left, const core::ComponentTypeDesc* right) {
                  return left->typeName < right->typeName;
              });

    std::uint64_t nextKey = 1000;
    std::optional<PropertyStorage> mobility;
    for (const core::ComponentTypeDesc* componentType : componentTypes) {
        auto instance = input.reflection->Inspector().GetInstance(
            input.sceneWorld->GetWorld(), *selected, componentType->typeHash);
        if (instance.IsErr()) {
            return Result<InspectorProjection>::Err(std::move(instance).TakeError());
        }
        if (!instance.Unwrap().IsPresent()) {
            continue;
        }

        const void* defaults =
            input.reflection->Inspector().GetDefaultInstance(componentType->typeHash);
        SectionStorage section{
            .key = UiKey{nextKey++},
            .address = {.componentTypeHash = componentType->typeHash},
            .title = HumanizeIdentifier(componentType->typeName),
            .expanded =
                !input.uiState->sectionExpansionOverrides.contains({componentType->typeHash}),
        };
        const bool point = componentType->typeHash == scene::PointLight::StaticTypeHash();
        const bool spot = componentType->typeHash == scene::SpotLight::StaticTypeHash();
        const bool rectangle = componentType->typeHash == scene::RectangleLight::StaticTypeHash();
        const bool localLight = point || spot || rectangle;
        const auto* rectangleLight =
            rectangle ? static_cast<const scene::RectangleLight*>(instance.Unwrap().instance)
                      : nullptr;
        const auto* spotLight =
            spot ? static_cast<const scene::SpotLight*>(instance.Unwrap().instance) : nullptr;
        const auto* pointLight =
            point ? static_cast<const scene::PointLight*>(instance.Unwrap().instance) : nullptr;
        const bool localShadowsEnabled = (pointLight && pointLight->castsShadow) ||
                                         (spotLight && spotLight->castsShadow) ||
                                         (rectangleLight && rectangleLight->castsShadow);
        if (componentType->typeHash == scene::ReflectionProbe::StaticTypeHash()) {
            const auto* probe =
                static_cast<const scene::ReflectionProbe*>(instance.Unwrap().instance);
            const auto state =
                input.reflectionStatus
                    ? input.reflectionStatus(selectedId)
                    : LightingProbeState{.validity = probe->reflection.IsNull()
                                                         ? LightingProbeValidity::NotBaked
                                                         : LightingProbeValidity::Baked};
            section.properties.push_back(
                {.key = UiKey{nextKey++},
                 .address = {.entity = selectedId},
                 .label = "Reflection",
                 .kind = StoredRowKind::Text,
                 .access = inspector::PropertyAccess::ReadOnly,
                 .textValue = FormatLightingProbeState(state, input.lightingActivity),
                 .warning = state.invalid != scene::ReflectionProbeInvalidReason::None});
        }
        LightingVolumeState volumeState;
        if (componentType->typeHash == scene::IrradianceVolume::StaticTypeHash()) {
            const auto& volume =
                *static_cast<const scene::IrradianceVolume*>(instance.Unwrap().instance);
            volumeState =
                input.irradianceStatus
                    ? input.irradianceStatus(selectedId)
                    : LightingVolumeState{.validity = volume.irradiance.IsNull()
                                                          ? LightingProbeValidity::NotBaked
                                                          : LightingProbeValidity::Baked};
            section.properties.push_back({.key = UiKey{nextKey++},
                                          .address = {.entity = selectedId},
                                          .label = "Irradiance",
                                          .kind = StoredRowKind::Text,
                                          .textValue = FormatLightingProbeState(
                                              {volumeState.validity}, volumeState.activity)});
        }
        const auto* environment =
            componentType->typeHash == scene::EnvironmentComponent::StaticTypeHash()
                ? static_cast<const scene::EnvironmentComponent*>(instance.Unwrap().instance)
                : nullptr;
        const auto* ocean =
            componentType->typeHash == scene::OceanComponent::StaticTypeHash()
                ? static_cast<const scene::OceanComponent*>(instance.Unwrap().instance)
                : nullptr;
        for (const core::PropertyInfo& property : componentType->properties) {
            if (!property.IsVisible()) {
                continue;
            }
            // bake-owned reference: association is written only by Bake Lighting.
            if (componentType->typeHash == scene::ReflectionProbe::StaticTypeHash() &&
                property.name == "reflection")
                continue;
            if (componentType->typeHash == scene::IrradianceVolume::StaticTypeHash() &&
                property.name == "irradiance")
                continue;
            const bool directionalLight =
                componentType->typeHash == scene::DirectionalLight::StaticTypeHash();
            const bool shadowBias = directionalLight && property.name == "shadowDepthBias";
            const bool shadowNormal = directionalLight && property.name == "shadowNormalOffset";
            const bool shadowDistance = directionalLight && property.name == "shadowDistance";
            const bool angularDiameter = directionalLight && property.name == "angularDiameter";
            const bool localShadowBias = localLight && (property.name == "shadowDepthBias" ||
                                                        property.name == "shadowNormalOffset");
            const bool contactLength = directionalLight && property.name == "contactShadowLength";
            const bool sourceRadius = (pointLight || spotLight) && property.name == "sourceRadius";
            if ((localShadowBias || sourceRadius) && !localShadowsEnabled) {
                ++nextKey; // Keep other property keys stable when toggling shadows.
                continue;
            }
            if ((shadowBias || shadowNormal || shadowDistance || angularDiameter ||
                 contactLength) &&
                !static_cast<const scene::DirectionalLight*>(instance.Unwrap().instance)
                     ->castsShadow) {
                ++nextKey; // Hidden shadow settings keep their property identities.
                continue;
            }
            if (environment) {
                const auto name = property.name;
                const bool physical = environment->skyMode == scene::SkyMode::Physical;
                const bool volumetricSettings =
                    name.starts_with("fogVolumetric") && name != "fogVolumetric";
                if ((name.starts_with("fog") && name != "fogEnabled" && !environment->fogEnabled) ||
                    (volumetricSettings && !environment->fogVolumetric) ||
                    (name == "environment" && physical) ||
                    (name.starts_with("sky") && name != "skyMode" && !physical)) {
                    ++nextKey;
                    continue;
                }
                const bool manualOnly = property.name == "manualEV";
                const bool autoOnly = property.name == "minEV" || property.name == "maxEV" ||
                                      property.name == "lowPercent" ||
                                      property.name == "highPercent" ||
                                      property.name == "speedUp" || property.name == "speedDown";
                const bool aoOnly = property.name == "aoRadius" || property.name == "aoIntensity";
                const bool bloomOnly =
                    property.name == "bloomIntensity" || property.name == "bloomThreshold" ||
                    property.name == "bloomSoftKnee" || property.name == "bloomFilterRadius";
                if ((aoOnly && !environment->aoEnabled) ||
                    (bloomOnly && !environment->bloomEnabled) ||
                    (manualOnly && environment->exposureMode != scene::ExposureMode::Manual) ||
                    (autoOnly && environment->exposureMode != scene::ExposureMode::Auto)) {
                    ++nextKey; // Keep visible property identities stable across mode changes.
                    continue;
                }
            }
            PropertyStorage stored{
                .key = UiKey{nextKey++},
                .address = {.entity = selectedId,
                            .componentTypeHash = componentType->typeHash,
                            .propertyName = property.name,
                            .propertyType = property.type,
                            .propertySize = property.size},
                .label = componentType->typeHash == scene::IrradianceVolume::StaticTypeHash() &&
                                 property.name == "spacing"
                             ? "Probe Spacing"
                             : HumanizeIdentifier(property.name),
                .typeLabel = std::string(PropertyTypeLabel(property.type)),
                .editing = input.editingProperty == UiKey{nextKey - 1},
            };
            if (environment && property.name == "isActive") {
                stored.label = "Active";
            } else if (environment && property.name.starts_with("sky")) {
                if (property.name == "skyMode") {
                    stored.label = "Sky Mode";
                } else if (property.name == "skyGroundAlbedo") {
                    stored.label = "Ground Albedo";
                    stored.minimum = 0.0F;
                    stored.maximum = scene::kSkyGroundAlbedoMax;
                } else if (property.name == "skyShowSunDisk") {
                    stored.label = "Sun Disk";
                } else if (property.name == "skyAerialPerspective") {
                    stored.label = "Aerial Perspective";
                } else {
                    stored.label = HumanizeIdentifier(property.name.substr(3));
                    stored.minimum = 0.0F;
                    stored.maximum = property.name == "skyIntensity" ? scene::kSkyIntensityMax
                                     : property.name == "skyHaze"    ? scene::kSkyHazeMax
                                                                     : scene::kSkyOzoneMax;
                    stored.step = 0.05F;
                    stored.precision = 2;
                }
            } else if (environment && property.name.starts_with("fog")) {
                const auto name = property.name;
                stored.label = HumanizeIdentifier(name.substr(3));
                stored.minimum = 0.0F;
                stored.maximum = 1.0F;
                stored.step = 0.05F;
                stored.precision = 2;
                if (name == "fogDensity" || name == "fogHeightFalloff") {
                    stored.step = 0.001F;
                    stored.precision = name == "fogDensity" ? 4 : 3;
                } else if (name == "fogHeight" || name == "fogStartDistance") {
                    stored.minimum =
                        name == "fogHeight" ? -std::numeric_limits<float>::max() : 0.0F;
                    stored.maximum = std::numeric_limits<float>::max();
                    stored.unit = editor_widgets::NumberUnit::Metres;
                    stored.hint = "m";
                    stored.step = 0.1F;
                } else if (name == "fogSunInscattering") {
                    stored.maximum = 4.0F;
                } else if (name == "fogVolumetricDistance") {
                    stored.label = "View Distance";
                    stored.minimum = 8.0F;
                    stored.maximum = 256.0F;
                    stored.unit = editor_widgets::NumberUnit::Metres;
                    stored.step = 1.0F;
                } else if (name == "fogVolumetricAnisotropy") {
                    stored.label = "Anisotropy";
                    stored.minimum = -0.9F;
                    stored.maximum = 0.9F;
                } else if (name == "fogVolumetricExtinctionScale") {
                    stored.label = "Extinction Scale";
                    stored.maximum = 8.0F;
                }
            } else if (environment && property.name == "aoEnabled") {
                stored.label = "Enabled";
            } else if (environment &&
                       (property.name == "aoRadius" || property.name == "aoIntensity")) {
                const bool radius = property.name == "aoRadius";
                stored.label = radius ? "Radius" : "Intensity";
                stored.minimum = radius ? scene::kAORadiusMin : 0.0F;
                stored.maximum = radius ? scene::kAORadiusMax : 1.0F;
                stored.step = 0.05F;
                stored.precision = 2;
                if (radius) {
                    stored.unit = editor_widgets::NumberUnit::Metres;
                    stored.hint = "m";
                }
            } else if (environment && property.name == "bloomEnabled") {
                stored.label = "Enabled";
            } else if (environment && property.name.starts_with("bloom")) {
                stored.step = 0.05F;
                stored.precision = 2;
                stored.minimum = 0.0F;
                if (property.name == "bloomIntensity") {
                    stored.label = "Intensity";
                    stored.maximum = scene::kBloomIntensityMax;
                    stored.step = 0.01F;
                } else if (property.name == "bloomThreshold") {
                    stored.label = "Threshold";
                    stored.maximum = scene::kBloomThresholdMax;
                    stored.step = 0.1F;
                } else if (property.name == "bloomSoftKnee") {
                    stored.label = "Soft Knee";
                    stored.maximum = 1.0F;
                } else {
                    stored.label = "Filter Radius";
                    stored.minimum = scene::kBloomRadiusMin;
                    stored.maximum = scene::kBloomRadiusMax;
                }
            } else if (environment && property.type == core::PropertyType::Float32) {
                const auto inDomain = [](float value, float minimum, float maximum) {
                    return std::isfinite(value) && value >= minimum && value <= maximum;
                };
                const auto name = property.name;
                constexpr float evLimit = scene::kExposureEVLimit;
                stored.step = 0.1F;
                stored.precision = 2;
                if (name == "lowPercent" || name == "highPercent") {
                    constexpr float gap = 0.01F;
                    const bool low = name == "lowPercent";
                    stored.minimum = !low && inDomain(environment->lowPercent, 0.0F, 100.0F)
                                         ? std::min(100.0F, environment->lowPercent + gap)
                                         : 0.0F;
                    stored.maximum = low && inDomain(environment->highPercent, 0.0F, 100.0F)
                                         ? std::max(0.0F, environment->highPercent - gap)
                                         : 100.0F;
                    stored.step = 0.5F;
                    stored.hint = "%";
                } else if (name == "speedUp" || name == "speedDown") {
                    stored.minimum = scene::kExposureSpeedMin;
                    stored.maximum = scene::kExposureSpeedMax;
                    stored.hint = "1/s";
                } else {
                    const float limit =
                        name == "compensationEV" ? scene::kExposureCompensationLimit : evLimit;
                    stored.minimum = name == "maxEV" && inDomain(environment->minEV, -limit, limit)
                                         ? environment->minEV
                                         : -limit;
                    stored.maximum = name == "minEV" && inDomain(environment->maxEV, -limit, limit)
                                         ? environment->maxEV
                                         : limit;
                    stored.hint = "EV";
                    if (name == "compensationEV")
                        stored.label = "Compensation";
                }
            }
            if ((directionalLight || localLight) && property.name == "volumetricScattering") {
                stored.minimum = 0.0F;
                stored.maximum = scene::kVolumetricScatteringMax;
                stored.step = 0.05F;
                stored.precision = 2;
            }
            if (localLight && property.name == "baked")
                stored.label = "Bake Direct Light";
            if (localShadowBias) {
                stored.rejectOutOfRangeText = true;
                stored.minimum = scene::kLocalLightShadowBiasMin;
                stored.maximum = scene::kLocalLightShadowBiasMax;
                stored.step = 0.05F;
                stored.precision = 2;
            }
            if (directionalLight && property.name == "lightShaftIntensity") {
                stored.label = "Light Shafts";
                stored.minimum = 0.0F;
                stored.maximum = 1.0F;
                stored.step = 0.01F;
                stored.precision = 2;
                stored.rejectOutOfRangeText = true;
            }
            if (contactLength || sourceRadius) {
                stored.label = contactLength ? "Contact Length" : "Source Radius";
                stored.rejectOutOfRangeText = true;
                stored.minimum = 0.0F;
                stored.maximum = contactLength ? scene::kContactShadowLengthMax
                                               : scene::kLocalLightSourceRadiusMax;
                stored.step = 0.01F;
                stored.precision = 2;
                stored.unit = editor_widgets::NumberUnit::Metres;
            }
            if (shadowBias || shadowNormal) {
                stored.step = 0.05F;
                stored.precision = 2;
                stored.hint = "0–4 texels";
            }
            if (rectangle && property.name == "luminance") {
                stored.minimum = 0.0F;
                stored.step = 0.10F;
                stored.precision = 2;
                stored.unit = editor_widgets::NumberUnit::CandelaPerSquareMetre;
                stored.hint = "cd/m²";
            } else if (localLight && property.name == "intensity") {
                constexpr float dragBudget = editor_documents::kDefaultLocalLightCandela * 0.01F;
                stored.minimum = 0.0F;
                stored.step = dragBudget >= 1.0F ? 1.0F : dragBudget >= 0.1F ? 0.1F : 0.01F;
                stored.precision = stored.step == 0.01F ? 2 : 1;
                stored.hint = "cd";
            } else if (localLight && property.name == "range") {
                stored.minimum = scene::kLocalLightMinimumRange;
                stored.unit = editor_widgets::NumberUnit::Metres;
                stored.precision = 3;
            } else if (rectangle && (property.name == "width" || property.name == "height")) {
                stored.minimum = scene::kRectangleLightMinimumDimension;
                stored.unit = editor_widgets::NumberUnit::Metres;
                stored.precision = 3;
            } else if (spotLight &&
                       (property.name == "innerHalfAngle" || property.name == "outerHalfAngle")) {
                const float lo = scene::kSpotMinimumOuterHalfAngle;
                const float hi = scene::kSpotMaximumHalfAngle;
                const auto inDomain = [hi](float value, float minimum) {
                    return std::isfinite(value) && value >= minimum && value <= hi;
                };
                const bool inner = property.name == "innerHalfAngle";
                stored.unit = editor_widgets::NumberUnit::Radians;
                stored.precision = 1;
                stored.minimum = inner ? 0.0F
                                       : (inDomain(spotLight->innerHalfAngle, 0.0F)
                                              ? std::max(lo, spotLight->innerHalfAngle)
                                              : lo);
                stored.maximum = inner && inDomain(spotLight->outerHalfAngle, lo)
                                     ? spotLight->outerHalfAngle
                                     : hi;
            }
            if (directionalLight && (shadowBias || shadowNormal || property.name == "intensity" ||
                                     property.name == "ambientStrength"))
                stored.minimum = 0.0F;
            if (angularDiameter) {
                stored.label = "Angular Diameter";
                stored.unit = editor_widgets::NumberUnit::Radians;
                stored.precision = 2;
                stored.minimum = scene::kDirectionalLightAngularDiameterMin;
                stored.maximum = scene::kDirectionalLightAngularDiameterMax;
                stored.rejectOutOfRangeText = true;
            }
            if (shadowDistance) {
                stored.step = 1.0F;
                stored.precision = 2;
                stored.minimum = 0.01F;
                stored.hint = "m";
            }
            if (componentType->typeHash == scene::ReflectionProbe::StaticTypeHash() &&
                property.name == "blendDistance") {
                stored.minimum = 0.0F;
                stored.hint = "m";
            }
            if ((componentType->typeHash == scene::Transform::StaticTypeHash() &&
                 property.name == "position") ||
                (componentType->typeHash == scene::ReflectionProbe::StaticTypeHash() &&
                 property.name == "captureOffset") ||
                shadowDistance ||
                (componentType->typeHash == scene::ReflectionProbe::StaticTypeHash() &&
                 property.name == "blendDistance")) {
                stored.unit = editor_widgets::NumberUnit::Metres;
                stored.precision = 3;
            }
            if (componentType->typeHash == scene::IrradianceVolume::StaticTypeHash() &&
                property.name == "spacing") {
                stored.minimum = resource::kIrradianceSpacingMin;
                stored.maximum = resource::kIrradianceSpacingMax;
                stored.unit = editor_widgets::NumberUnit::Metres;
            }
            if (componentType->typeHash == camera::CameraComponent::StaticTypeHash()) {
                if (property.name == "fovY") {
                    stored.unit = editor_widgets::NumberUnit::Radians;
                    stored.precision = 1;
                } else if (property.name == "nearPlane" || property.name == "farPlane" ||
                           property.name == "orthoSize") {
                    stored.unit = editor_widgets::NumberUnit::Metres;
                }
            }
            const bool writable = property.CanWrite() && !input.readOnly;
            const auto setDefault = [&]<typename T>(T value) -> Result<void> {
                if (!writable || !defaults)
                    return Result<void>::Ok();
                DUCT_TRY_ASSIGN(const T baseline, ReadProperty<T>(property, defaults));
                constexpr auto close = [](float a, float b) { return std::abs(a - b) <= 1e-5F; };
                bool equal;
                if constexpr (std::is_same_v<T, float>) {
                    equal = close(value, baseline);
                } else if constexpr (std::is_same_v<T, math::float3>) {
                    equal = close(value.x, baseline.x) && close(value.y, baseline.y) &&
                            close(value.z, baseline.z);
                } else if constexpr (std::is_same_v<T, math::Quat>) {
                    const float sign = (value.x * baseline.x + value.y * baseline.y +
                                        value.z * baseline.z + value.w * baseline.w) < 0.0F
                                           ? -1.0F
                                           : 1.0F;
                    equal = close(value.x, sign * baseline.x) &&
                            close(value.y, sign * baseline.y) &&
                            close(value.z, sign * baseline.z) && close(value.w, sign * baseline.w);
                } else {
                    equal = value == baseline;
                }
                if (!equal)
                    stored.defaultValue = baseline;
                return Result<void>::Ok();
            };
            switch (property.type) {
            case core::PropertyType::Bool: {
                DUCT_TRY_ASSIGN(const bool value,
                                ReadProperty<bool>(property, instance.Unwrap().instance));
                stored.kind = StoredRowKind::Bool;
                stored.value = value;
                DUCT_TRY(setDefault(value));
                stored.access = writable ? inspector::PropertyAccess::Editable
                                         : inspector::PropertyAccess::ReadOnly;
                break;
            }
            case core::PropertyType::Int32: {
                DUCT_TRY_ASSIGN(const std::int32_t value,
                                ReadProperty<std::int32_t>(property, instance.Unwrap().instance));
                stored.kind = StoredRowKind::Integer;
                stored.value = value;
                DUCT_TRY(setDefault(value));
                stored.access = writable ? inspector::PropertyAccess::Editable
                                         : inspector::PropertyAccess::ReadOnly;
                break;
            }
            case core::PropertyType::Float32: {
                DUCT_TRY_ASSIGN(const float value,
                                ReadProperty<float>(property, instance.Unwrap().instance));
                stored.kind = StoredRowKind::Float;
                stored.value = value;
                DUCT_TRY(setDefault(value));
                const auto name = property.name;
                const bool environmentMeter =
                    environment &&
                    (name == "skyIntensity" || name == "skyHaze" || name == "skyOzone" ||
                     name == "fogMaxOpacity" || name == "fogSunInscattering" ||
                     name == "fogVolumetricAnisotropy" || name == "aoRadius" ||
                     name == "aoIntensity" || name.starts_with("bloom"));
                const bool lightMeter =
                    (directionalLight || localLight) &&
                    (name == "lightShaftIntensity" || name == "contactShadowLength" ||
                     name == "sourceRadius" || name == "volumetricScattering");
                if (ocean) {
                    const auto fields = scene::OceanScalarFields();
                    if (const auto field =
                            std::ranges::find(fields, name, &scene::OceanScalarField::name);
                        field != fields.end()) {
                        stored.label = field->label;
                        stored.minimum = field->minimum;
                        stored.maximum = field->maximum;
                        stored.precision = name.ends_with("Deg") ? 1 : 2;
                        stored.rejectOutOfRangeText = true;
                        if (name.ends_with("Deg"))
                            stored.unit = editor_widgets::NumberUnit::Degrees;
                        if (name == "swellWavelength" || name == "waterDepth" ||
                            name == "scatteringReach")
                            stored.unit = editor_widgets::NumberUnit::Metres;
                        if (name == "repeatTime")
                            stored.unit = editor_widgets::NumberUnit::Seconds;
                        stored.showMeter = true;
                    }
                } else {
                    stored.showMeter =
                        stored.minimum && stored.maximum && (environmentMeter || lightMeter);
                }
                stored.access = writable ? inspector::PropertyAccess::Editable
                                         : inspector::PropertyAccess::ReadOnly;
                break;
            }
            case core::PropertyType::Float3: {
                DUCT_TRY_ASSIGN(const math::float3 value,
                                ReadProperty<math::float3>(property, instance.Unwrap().instance));
                stored.kind = ((directionalLight || localLight) && property.name == "color") ||
                                      (environment && (property.name == "fogColor" ||
                                                       property.name == "skyGroundAlbedo")) ||
                                      (ocean && property.name.ends_with("Color"))
                                  ? StoredRowKind::Color
                                  : StoredRowKind::Float3;
                stored.value = value;
                DUCT_TRY(setDefault(value));
                stored.access = writable ? inspector::PropertyAccess::Editable
                                         : inspector::PropertyAccess::ReadOnly;
                break;
            }
            case core::PropertyType::Quat: {
                DUCT_TRY_ASSIGN(const math::Quat value,
                                ReadProperty<math::Quat>(property, instance.Unwrap().instance));
                stored.kind = StoredRowKind::Rotation;
                stored.value = value;
                DUCT_TRY(setDefault(value));
                stored.access = writable ? inspector::PropertyAccess::Editable
                                         : inspector::PropertyAccess::ReadOnly;
                break;
            }
            case core::PropertyType::Enum: {
                DUCT_TRY_ASSIGN(const std::uint64_t value,
                                ReadEnumRawValue(property, instance.Unwrap().instance));
                auto enumType = input.reflection->Types().GetEnumType(property.enumHash);
                if (enumType.IsErr()) {
                    return Result<InspectorProjection>::Err(std::move(enumType).TakeError());
                }
                stored.kind = StoredRowKind::Enum;
                stored.value = value;
                if (writable && defaults) {
                    DUCT_TRY_ASSIGN(const auto baseline, ReadEnumRawValue(property, defaults));
                    if (baseline != value)
                        stored.defaultValue = baseline;
                }
                stored.access = writable ? inspector::PropertyAccess::Editable
                                         : inspector::PropertyAccess::ReadOnly;
                for (const core::EnumValueInfo& option : enumType.Unwrap().get().values) {
                    auto label = HumanizeIdentifier(option.name);
                    if (property.name == "skyMode" &&
                        option.rawValue == core::MakeEnumRawValue(scene::SkyMode::Hdri)) {
                        label = "HDRI";
                    } else if (ocean && property.name == "quality") {
                        const auto resolution = scene::OceanResolution(
                            static_cast<scene::OceanQuality>(option.rawValue));
                        label += " (" + std::to_string(resolution) + ")";
                    } else if (ocean && property.name == "debugView" && option.name == "Lod") {
                        label = "LOD";
                    }
                    stored.enumOptions.push_back(
                        {.label = std::move(label), .rawValue = option.rawValue});
                }
                break;
            }
            case core::PropertyType::AssetId: {
                if (!environment || property.name != "environment") {
                    stored.kind = StoredRowKind::Unsupported;
                    break;
                }
                stored.kind = StoredRowKind::AssetChoice;
                stored.access = writable && input.projectAssets && input.assetRegistry
                                    ? inspector::PropertyAccess::Editable
                                    : inspector::PropertyAccess::ReadOnly;
                stored.selectedAsset = environment->environment.assetId;
                if (stored.access == inspector::PropertyAccess::Editable && defaults) {
                    const auto baseline = static_cast<const scene::EnvironmentComponent*>(defaults)
                                              ->environment.assetId;
                    if (baseline != stored.selectedAsset)
                        stored.defaultAsset = baseline;
                }
                stored.assetChoices.push_back({{}, "None"});
                if (input.projectAssets && input.assetRegistry) {
                    for (const auto& asset : input.projectAssets->catalog.assets) {
                        if (!asset.assetId || !asset.artifact ||
                            asset.artifact->kind != resource::asset_kind_ids::kEnvironmentMap ||
                            asset.identity != asset_database::AssetIdentityState::Valid ||
                            asset.presence != asset_database::AssetSourcePresence::Present ||
                            asset.artifactState != asset_database::AssetArtifactState::Recorded)
                            continue;
                        auto type = input.assetRegistry->GetRegisteredTypeHash(*asset.assetId);
                        if (type.IsOk() &&
                            type.Unwrap() ==
                                resource::Traits<resource::EnvironmentResource>::GetTypeHash()) {
                            stored.assetChoices.push_back({*asset.assetId, asset.sourcePath});
                        }
                    }
                }
                if (std::ranges::find(stored.assetChoices, stored.selectedAsset,
                                      &AssetChoiceStorage::asset) == stored.assetChoices.end()) {
                    stored.assetChoices.push_back({stored.selectedAsset, "Missing HDRI", true});
                }
                break;
            }
            case core::PropertyType::String: {
                DUCT_TRY_ASSIGN(std::string value,
                                ReadProperty<std::string>(property, instance.Unwrap().instance));
                stored.kind = StoredRowKind::Text;
                stored.textValue = value.empty() ? "—" : std::move(value);
                stored.access = inspector::PropertyAccess::ReadOnly;
                break;
            }
            default:
                stored.kind = StoredRowKind::Unsupported;
                stored.access = inspector::PropertyAccess::ReadOnly;
                break;
            }
            if (stored.enumOptions.size() >= 2 && stored.enumOptions.size() <= 3 &&
                std::ranges::all_of(stored.enumOptions,
                                    [](const auto& option) { return option.label.size() <= 10; })) {
                stored.enumPresentation = inspector::EnumPresentation::Segments;
            }
            if (environment && property.name == "exposureMode")
                stored.label = "Mode";
            if (componentType->typeHash == scene::MeshRenderer::StaticTypeHash() &&
                property.name == "mobility") {
                for (auto& option : stored.enumOptions) {
                    option.hint =
                        option.rawValue == core::MakeEnumRawValue(scene::MeshMobility::Static)
                            ? "Uses lightmaps; can still move in editor."
                            : "Does not use surface lightmaps.";
                }
                std::ranges::stable_partition(stored.enumOptions, [](const auto& option) {
                    return option.rawValue == core::MakeEnumRawValue(scene::MeshMobility::Static);
                });
                mobility.emplace(std::move(stored));
            } else {
                section.properties.push_back(std::move(stored));
            }
        }
        if (environment) {
            const auto propertyName = [](const PropertyStorage& row) {
                return row.address.propertyName;
            };
            const auto manual = std::ranges::find(section.properties, "manualEV", propertyName);
            const auto compensation =
                std::ranges::find(section.properties, "compensationEV", propertyName);
            // Reflection order defines keys, not the presentation order.
            if (manual != section.properties.end() && compensation != section.properties.end())
                std::rotate(manual, compensation, compensation + 1);
            section.title = "Environment";
            const auto peer = [&](InspectorSectionPart part, const char* title) {
                InspectorSectionAddress address{componentType->typeHash, part};
                return SectionStorage{
                    .address = address,
                    .title = title,
                    .expanded = !input.uiState->sectionExpansionOverrides.contains(address)};
            };
            auto fog = peer(InspectorSectionPart::Fog, "Fog");
            auto exposure = peer(InspectorSectionPart::Exposure, "Exposure");
            auto ao = peer(InspectorSectionPart::AmbientOcclusion, "Ambient Occlusion");
            auto bloom = peer(InspectorSectionPart::Bloom, "Bloom");
            auto properties = std::exchange(section.properties, {});
            for (auto& row : properties) {
                const auto& name = row.address.propertyName;
                auto& owner = name == "environment" || name == "isActive" || name.starts_with("sky")
                                  ? section
                              : name.starts_with("fog")   ? fog
                              : name.starts_with("ao")    ? ao
                              : name.starts_with("bloom") ? bloom
                                                          : exposure;
                owner.properties.push_back(std::move(row));
            }
            // Keep the source selector ahead of the HDRI asset without reassigning row keys.
            if (environment->skyMode != scene::SkyMode::Physical && section.properties.size() == 3)
                std::rotate(section.properties.begin(), section.properties.begin() + 1,
                            section.properties.end());
            const UiKey sunKey{nextKey++};
            if (environment->skyMode == scene::SkyMode::Physical)
                section.properties.push_back({.key = sunKey,
                                              .address = {.entity = selectedId},
                                              .label = "Sun",
                                              .kind = StoredRowKind::Text,
                                              .textValue = SunStatus(*input.sceneWorld)});
            const auto warn = [&](SectionStorage& owner, const char* message) {
                const UiKey key{nextKey++};
                if (*message != '\0')
                    owner.properties.push_back({.key = key,
                                                .address = {.entity = selectedId},
                                                .kind = StoredRowKind::Text,
                                                .textValue = message,
                                                .warning = true,
                                                .fullWidth = true});
            };
            const bool unassigned =
                environment->skyMode == scene::SkyMode::Hdri && environment->environment.IsNull();
            warn(section, unassigned ? "No HDRI assigned" : "");
            if (unassigned)
                section.properties.back().muted = true;
            std::size_t activeEnvironments = 0;
            input.sceneWorld->GetWorld().ForEachEntityWith<const scene::EnvironmentComponent>(
                [&](auto, const auto& value) { activeEnvironments += value.isActive; });
            warn(section, activeEnvironments > 1
                              ? "Multiple active Environments. Keep only one Active."
                              : "");
            warn(section, scene::PhysicalSkyIssueMessage(
                              scene::ValidatePhysicalSkyFields(environment->PhysicalSky())));
            warn(fog, scene::FogIssueMessage(scene::ValidateFogFields(environment->PhysicalSky())));
            warn(exposure, scene::ExposureIssueMessage(
                               scene::ValidateExposureFields(environment->Exposure())));
            warn(ao, scene::AmbientOcclusionIssueMessage(
                         scene::ValidateAmbientOcclusionFields(environment->AmbientOcclusion())));
            warn(bloom, scene::BloomIssueMessage(scene::ValidateBloomFields(environment->Bloom())));
            for (auto* card : {&section, &fog, &exposure, &ao, &bloom})
                projection.sections_.push_back(std::move(*card));
            continue;
        }
        if (ocean) {
            section.title = "Ocean";
            const auto peer = [&](InspectorSectionPart part, const char* title) {
                const InspectorSectionAddress address{componentType->typeHash, part};
                return SectionStorage{
                    .address = address,
                    .title = title,
                    .expanded = input.uiState->sectionExpansionOverrides.contains(address)};
            };
            auto swell = peer(InspectorSectionPart::Swell, "Swell & Spectrum");
            auto optics = peer(InspectorSectionPart::Optics, "Optics");
            auto foam = peer(InspectorSectionPart::Foam, "Foam");
            auto quality = peer(InspectorSectionPart::OceanQuality, "Simulation & LOD");
            auto properties = std::exchange(section.properties, {});
            for (auto& row : properties) {
                const auto name = std::string_view(row.address.propertyName);
                if (name == "isActive")
                    row.label = "Active";
                else if (name == "foamEnabled")
                    row.label = "Generate Foam";
                else if (name == "waterScatterColor")
                    row.label = "Scatter Color";
                else if (name == "debugView")
                    row.label = "Shading Debug";
                auto& parent = name.starts_with("swell") || name == "spreadBlend" ||
                                       name == "shortWaveFade" || name == "waterDepth"
                                   ? swell
                               : name.starts_with("foam") || name == "langmuirStrength" ||
                                       name == "spindriftStrength" || name == "contactFoamWidth"
                                   ? foam
                               : name == "quality" || name == "timeScale" || name == "repeatTime" ||
                                       name == "seed" || name == "fadeDistanceScale" ||
                                       name == "lodDistanceFactor" || name == "lodAltitudeBlend" ||
                                       name == "debugView"
                                   ? quality
                               : name == "isActive" || name == "preset" || name == "seaState" ||
                                       name == "windDirectionDeg" || name == "choppiness" ||
                                       name == "waveScale" || name == "normalStrength"
                                   ? section
                                   : optics;
                parent.properties.push_back(std::move(row));
            }
            std::size_t activeCount = 0;
            input.sceneWorld->GetWorld().ForEachEntityWith<const scene::OceanComponent>(
                [&](auto, const auto& value) { activeCount += value.isActive; });
            const UiKey warningKey{nextKey++};
            const auto warning =
                activeCount > 1 ? std::string_view{"Multiple active Oceans. Keep only one Active."}
                                : scene::OceanIssueMessage(scene::ValidateOceanFields(*ocean));
            if (!warning.empty()) {
                section.properties.push_back({.key = warningKey,
                                              .kind = StoredRowKind::Text,
                                              .textValue = std::string(warning),
                                              .warning = true,
                                              .fullWidth = true});
            }
            for (auto* card : {&section, &swell, &optics, &foam, &quality})
                projection.sections_.push_back(std::move(*card));
            continue;
        }
        if (localLight) {
            const auto enabled = std::ranges::find(
                section.properties, "enabled",
                [](const PropertyStorage& property) { return property.address.propertyName; });
            if (enabled != section.properties.end())
                std::rotate(section.properties.begin(), enabled, enabled + 1);
            const UiKey warningKey{nextKey++}; // Keep the following field identities stable.
            const auto issue = rectangleLight ? scene::ValidateLocalLightFields(*rectangleLight)
                               : spotLight    ? scene::ValidateLocalLightFields(*spotLight)
                                              : scene::ValidateLocalLightFields(*pointLight);
            if (issue != scene::LocalLightFieldIssue::None) {
                section.properties.push_back(
                    {.key = warningKey,
                     .address = {.entity = selectedId},
                     .kind = StoredRowKind::Text,
                     .textValue = rectangle
                                      ? "Light not rendered. Check Color, Luminance, Width, Height "
                                        "and Range."
                                      : "Light not rendered. Check Intensity, Range and angles.",
                     .warning = true,
                     .fullWidth = true});
            }
        }
        if (componentType->typeHash == scene::DirectionalLight::StaticTypeHash()) {
            const auto castsShadow = std::ranges::find(
                section.properties, "castsShadow",
                [](const PropertyStorage& property) { return property.address.propertyName; });
            const auto shadow =
                std::ranges::find_if(section.properties, [](const PropertyStorage& property) {
                    const auto& name = property.address.propertyName;
                    return name == "shadowDepthBias" || name == "shadowNormalOffset" ||
                           name == "shadowDistance" || name == "angularDiameter" ||
                           name == "contactShadowLength";
                });
            // Reflection follows memory offsets for persistence. Inspector groups the enable
            // control before its dependent fields without changing component layout or row keys.
            if (shadow != section.properties.end() && castsShadow != section.properties.end() &&
                shadow < castsShadow)
                std::rotate(shadow, castsShadow, castsShadow + 1);
        }
        if (componentType->typeHash == scene::DirectionalLight::StaticTypeHash() || pointLight ||
            spotLight) {
            const auto name = [](const PropertyStorage& property) {
                return property.address.propertyName;
            };
            const auto length = std::ranges::find(
                section.properties, localLight ? "sourceRadius" : "contactShadowLength", name);
            const auto scattering =
                std::ranges::find(section.properties, "volumetricScattering", name);
            if (length != section.properties.end() && scattering < length)
                std::rotate(scattering, length, length + 1);
        }
        if (componentType->typeHash == scene::IrradianceVolume::StaticTypeHash()) {
            const auto& volume =
                *static_cast<const scene::IrradianceVolume*>(instance.Unwrap().instance);
            const auto* transform =
                input.sceneWorld->GetWorld().TryGetComponent<scene::LocalToWorld>(*selected);
            auto grid = transform ? scene::ComputeIrradianceGrid(volume, *transform)
                                  : Result<resource::IrradianceGrid>::Err(ErrorCode::InvalidState,
                                                                          "Missing world transform",
                                                                          ErrorSubsystem::Editor);
            std::string count, dimensions, reason, estimate;
            if (grid.IsOk()) {
                const auto& layout = grid.Unwrap();
                const auto& counts = layout.counts;
                const auto total = layout.ProbeCount();
                count = FormatLightingCount(total);
                estimate = count + " probes";
                if (total > resource::kIrradianceProbeLimit) {
                    count += " · Limit " + FormatLightingCount(resource::kIrradianceProbeLimit);
                    reason = "Increase Probe Spacing or reduce the volume size";
                } else {
                    dimensions = FormatLightingCount(counts[0]) + " × " +
                                 FormatLightingCount(counts[1]) + " × " +
                                 FormatLightingCount(counts[2]);
                }
            } else {
                count = "—";
                estimate = "— probes";
                reason = grid.GetError().Message();
            }
            section.properties.push_back({.key = UiKey{nextKey++},
                                          .address = {.entity = selectedId},
                                          .label = "Probes",
                                          .kind = StoredRowKind::Text,
                                          .textValue = std::move(count),
                                          .quickReadout = std::move(estimate),
                                          .secondaryText = std::move(dimensions),
                                          .error = !reason.empty(),
                                          .diagnostic = reason});
            std::string invalid = "—", percentage;
            if (volumeState.probeCount != 0) {
                invalid = FormatLightingCount(volumeState.invalidProbes);
                if (volumeState.invalidProbes != 0) {
                    std::array<char, 16> buffer{};
                    const auto end =
                        std::to_chars(buffer.data(), buffer.data() + buffer.size(),
                                      100.0 * volumeState.invalidProbes / volumeState.probeCount,
                                      std::chars_format::fixed, 1)
                            .ptr;
                    percentage.assign(buffer.data(), end);
                    percentage += '%';
                }
            }
            section.properties.push_back({.key = UiKey{nextKey++},
                                          .address = {.entity = selectedId},
                                          .label = "Invalid Probes",
                                          .kind = StoredRowKind::Text,
                                          .textValue = std::move(invalid),
                                          .secondaryText = std::move(percentage),
                                          .muted = volumeState.probeCount == 0});
            section.properties.push_back({.key = UiKey{nextKey++},
                                          .address = {.entity = selectedId},
                                          .label = "Bounds",
                                          .kind = StoredRowKind::Action,
                                          .access = input.readOnly
                                                        ? inspector::PropertyAccess::ReadOnly
                                                        : inspector::PropertyAccess::Editable,
                                          .textValue = "Fit to Scene"});
            // Conditional feedback must not renumber the following editable Transform rows:
            // changing their keys loses the active property owner and cancels its preview.
            const UiKey rotationWarningKey{nextKey++};
            const auto* authored =
                input.sceneWorld->GetWorld().TryGetComponent<scene::Transform>(*selected);
            if (authored) {
                math::float3 degrees;
                math::ToEuler(authored->rotation, degrees.x, degrees.y, degrees.z);
                degrees *= 180.0F / math::kPi;
                constexpr float kRotationWarningDegrees = 1e-4F;
                if (std::abs(degrees.x) > kRotationWarningDegrees ||
                    std::abs(degrees.y) > kRotationWarningDegrees ||
                    std::abs(degrees.z) > kRotationWarningDegrees)
                    section.properties.push_back(
                        {.key = rotationWarningKey,
                         .address = {.entity = selectedId},
                         .label = "Rotation",
                         .kind = StoredRowKind::Text,
                         .textValue = "Rotation ignored. The volume is always axis-aligned.",
                         .warning = true,
                         .fullWidth = true});
            }
        }
        if (!section.properties.empty()) {
            projection.sections_.push_back(std::move(section));
        }
    }

    if (mobility) {
        const auto transform = std::ranges::find_if(projection.sections_, [](const auto& section) {
            return section.address.componentTypeHash == scene::Transform::StaticTypeHash();
        });
        if (transform == projection.sections_.end())
            return Result<InspectorProjection>::Err(ErrorCode::ComponentRequired,
                                                    "Mesh Inspector requires a Transform section",
                                                    ErrorSubsystem::Editor);
        transform->properties.push_back(std::move(*mobility));
    }

    if (!input.readOnly && input.frame.selectedEntities.size() == 1) {
        SectionStorage* selectedSection = nullptr;
        const QuickGroup* selectedGroup = nullptr;
        bool ambiguous = false;
        for (auto& section : projection.sections_) {
            const auto* group = FindQuickGroup(section.address.componentTypeHash);
            if (group == nullptr)
                continue;
            if (selectedGroup == nullptr || (group->light && !selectedGroup->light)) {
                selectedGroup = group;
                selectedSection = &section;
                ambiguous = false;
            } else if (group->light == selectedGroup->light) {
                ambiguous = true;
            }
        }
        if (selectedGroup != nullptr && !ambiguous) {
            projection.quickPropertiesIcon_ = selectedGroup->icon;
            for (auto& property : selectedSection->properties) {
                const auto field = std::ranges::find(
                    selectedGroup->fields, property.address.propertyName, &QuickField::name);
                if (property.access == inspector::PropertyAccess::Editable &&
                    field != selectedGroup->fields.end()) {
                    property.quickKey = UiKey{nextKey++};
                    property.quickLabel = field->label;
                    property.quickSuffix = field->suffix;
                    selectedSection->quick = true;
                }
            }
        }
    }
    // Allocate presentation-only header keys after all reflected property keys.
    for (auto& card : projection.sections_)
        if (!card.key.IsValid())
            card.key = UiKey{nextKey++};
    projection.RebuildViews();
    DUCT_TRY(inspector::ValidateModel(projection.model_));
    return Result<InspectorProjection>::Ok(std::move(projection));
}

InspectorProjection::InspectorProjection(InspectorProjection&& other) noexcept
    : identityName_(std::move(other.identityName_)), layers_(std::move(other.layers_)),
      selectedLayer_(other.selectedLayer_), layerEditable_(other.layerEditable_),
      identityType_(std::move(other.identityType_)),
      identityStatus_(std::move(other.identityStatus_)), identityLocked_(other.identityLocked_),
      identityIcon_(other.identityIcon_), emptyMessage_(std::move(other.emptyMessage_)),
      scrollOffset_(other.scrollOffset_), sections_(std::move(other.sections_)),
      quickPropertiesIcon_(other.quickPropertiesIcon_), editingProperty_(other.editingProperty_) {
    RebuildViews();
}

auto InspectorProjection::operator=(InspectorProjection&& other) noexcept -> InspectorProjection& {
    if (this == &other) {
        return *this;
    }
    identityName_ = std::move(other.identityName_);
    layers_ = std::move(other.layers_);
    selectedLayer_ = other.selectedLayer_;
    layerEditable_ = other.layerEditable_;
    identityType_ = std::move(other.identityType_);
    identityStatus_ = std::move(other.identityStatus_);
    identityLocked_ = other.identityLocked_;
    identityIcon_ = other.identityIcon_;
    emptyMessage_ = std::move(other.emptyMessage_);
    scrollOffset_ = other.scrollOffset_;
    sections_ = std::move(other.sections_);
    quickPropertiesIcon_ = other.quickPropertiesIcon_;
    editingProperty_ = other.editingProperty_;
    RebuildViews();
    return *this;
}

void InspectorProjection::RebuildViews() {
    layerKeys_.clear();
    layerOptions_.clear();
    layerKeys_.reserve(layers_.size());
    layerOptions_.reserve(layers_.size());
    for (const auto& layer : layers_) {
        layerKeys_.push_back(core::FormatGuid(layer.id));
        layerOptions_.push_back(
            {.id = layerKeys_.back(), .name = layer.name, .colorSrgb = layer.colorSrgb});
    }
    sectionViews_.clear();
    quickProperties_.clear();
    sectionViews_.reserve(sections_.size());
    for (SectionStorage& section : sections_) {
        section.rowViews.clear();
        section.rowViews.reserve(section.properties.size());
        for (PropertyStorage& property : section.properties) {
            property.enumOptionViews.clear();
            property.enumOptionViews.reserve(property.enumOptions.size());
            for (const EnumOptionStorage& option : property.enumOptions) {
                property.enumOptionViews.push_back(
                    {.label = option.label, .rawValue = option.rawValue, .hint = option.hint});
            }
            switch (property.kind) {
            case StoredRowKind::Bool:
                section.rowViews.emplace_back(inspector::BoolRowModel{
                    .key = property.key,
                    .label = property.label,
                    .checked = std::get<bool>(property.value),
                    .access = property.access,
                    .defaultValue = property.defaultValue,
                });
                break;
            case StoredRowKind::Integer:
                section.rowViews.emplace_back(inspector::IntegerRowModel{
                    .key = property.key,
                    .label = property.label,
                    .value = std::get<std::int32_t>(property.value),
                    .editing = property.editing,
                    .access = property.access,
                    .defaultValue = property.defaultValue,
                });
                break;
            case StoredRowKind::Float:
                section.rowViews.emplace_back(inspector::FloatRowModel{
                    .key = property.key,
                    .label = property.label,
                    .value = std::get<float>(property.value),
                    .step = property.step,
                    .minimum = property.minimum,
                    .maximum = property.maximum,
                    .precision = property.precision,
                    .hint = property.hint,
                    .unit = property.unit,
                    .editing = property.editing,
                    .access = property.access,
                    .rejectOutOfRangeText = property.rejectOutOfRangeText,
                    .defaultValue = property.defaultValue,
                    .showMeter = property.showMeter,
                });
                break;
            case StoredRowKind::Float3:
                section.rowViews.emplace_back(inspector::Float3RowModel{
                    .key = property.key,
                    .label = property.label,
                    .value = std::get<math::float3>(property.value),
                    .step = property.step,
                    .unit = property.unit,
                    .editing = property.editing,
                    .access = property.access,
                    .defaultValue = property.defaultValue,
                });
                break;
            case StoredRowKind::Color:
                section.rowViews.emplace_back(
                    inspector::ColorRowModel{.key = property.key,
                                             .label = property.label,
                                             .value = std::get<math::float3>(property.value),
                                             .editing = property.editing,
                                             .access = property.access,
                                             .defaultValue = property.defaultValue});
                break;
            case StoredRowKind::Rotation:
                section.rowViews.emplace_back(
                    inspector::RotationRowModel{.key = property.key,
                                                .label = property.label,
                                                .value = std::get<math::Quat>(property.value),
                                                .editing = property.editing,
                                                .access = property.access,
                                                .defaultValue = property.defaultValue});
                break;
            case StoredRowKind::Enum:
                section.rowViews.emplace_back(inspector::EnumRowModel{
                    .key = property.key,
                    .label = property.label,
                    .options = property.enumOptionViews,
                    .rawValue = std::get<std::uint64_t>(property.value),
                    .access = property.access,
                    .presentation = property.enumPresentation,
                    .defaultValue = property.defaultValue,
                });
                break;
            case StoredRowKind::AssetChoice:
                property.assetChoiceViews.clear();
                property.assetChoiceViews.reserve(property.assetChoices.size());
                for (const auto& choice : property.assetChoices)
                    property.assetChoiceViews.push_back(
                        {choice.asset, choice.label, choice.disabled});
                section.rowViews.emplace_back(inspector::AssetChoiceRowModel{
                    property.key, property.label, property.assetChoiceViews, property.selectedAsset,
                    property.access, property.defaultAsset});
                break;
            case StoredRowKind::Action:
                section.rowViews.emplace_back(inspector::ActionRowModel{
                    .key = property.key,
                    .label = property.label,
                    .buttonLabel = property.textValue,
                    .enabled = property.access == inspector::PropertyAccess::Editable});
                break;
            case StoredRowKind::Text:
                section.rowViews.emplace_back(inspector::TextRowModel{
                    .key = property.key,
                    .label = property.label,
                    .value = property.textValue,
                    .advance = property.advance,
                    .access = property.access,
                    .warning = property.warning,
                    .error = property.error,
                    .fullWidth = property.fullWidth,
                    .diagnostic = property.diagnostic,
                    .secondaryText = property.secondaryText,
                    .muted = property.muted,
                });
                break;
            case StoredRowKind::Unsupported:
                section.rowViews.emplace_back(inspector::UnsupportedRowModel{
                    .key = property.key,
                    .label = property.label,
                    .typeLabel = property.typeLabel,
                });
                break;
            }
            if (property.quickKey.IsValid()) {
                std::visit(
                    [&](auto row) {
                        using Row = decltype(row);
                        if constexpr (std::is_same_v<Row, inspector::BoolRowModel> ||
                                      std::is_same_v<Row, inspector::IntegerRowModel> ||
                                      std::is_same_v<Row, inspector::FloatRowModel> ||
                                      std::is_same_v<Row, inspector::ColorRowModel>) {
                            row.key = property.quickKey;
                            if constexpr (!std::is_same_v<Row, inspector::BoolRowModel>) {
                                row.editing = editingProperty_ == row.key;
                            }
                            quickProperties_.push_back({.name = property.address.propertyName,
                                                        .shortLabel = property.quickLabel,
                                                        .displaySuffix = property.quickSuffix,
                                                        .row = row});
                        }
                    },
                    section.rowViews.back());
            }
            if (section.quick && !property.quickReadout.empty()) {
                auto readout = std::get<inspector::TextRowModel>(section.rowViews.back());
                readout.key = {};
                readout.value = property.quickReadout;
                readout.secondaryText = {};
                if (!readout.error) {
                    readout.diagnostic = "Estimate from current spacing and bounds";
                }
                quickProperties_.push_back({.row = readout});
            }
        }
        float bodySurfaceHeight = 0;
        for (const auto& property : section.properties)
            if (!property.fullWidth)
                bodySurfaceHeight += property.advance;
        sectionViews_.push_back({.key = section.key,
                                 .title = section.title,
                                 .expanded = section.expanded,
                                 .bodySurfaceHeight = bodySurfaceHeight,
                                 .rows = section.rowViews});
    }

    model_ = {
        .identity = {.name = identityName_,
                     .typeLabel = identityType_,
                     .status = identityStatus_,
                     .icon = identityIcon_,
                     .locked = identityLocked_,
                     .layers = layerOptions_,
                     .selectedLayer = selectedLayer_,
                     .layerEditable = layerEditable_},
        .sections = sectionViews_,
        .emptyMessage = emptyMessage_,
        .scrollOffset = scrollOffset_,
    };
}

auto InspectorProjection::ResolveLayer(std::size_t index) const -> Result<scene::SceneLayerId> {
    if (index >= layers_.size())
        return Result<scene::SceneLayerId>::Err(
            ErrorCode::InvalidData, "Inspector layer is invalid", ErrorSubsystem::Editor);
    return Result<scene::SceneLayerId>::Ok(layers_[index].id);
}

auto InspectorProjection::Model() const noexcept -> const inspector::Model& {
    return model_;
}

auto InspectorProjection::QuickProperties() const noexcept
    -> std::span<const inspector::QuickProperty> {
    return quickProperties_;
}

auto InspectorProjection::ResolveProperty(UiKey key) const -> Result<InspectorPropertyAddress> {
    for (const SectionStorage& section : sections_) {
        const auto found = std::find_if(section.properties.begin(), section.properties.end(),
                                        [key](const PropertyStorage& property) {
                                            return property.key == key ||
                                                   (key.IsValid() && property.quickKey == key);
                                        });
        if (found != section.properties.end()) {
            return Result<InspectorPropertyAddress>::Ok(found->address);
        }
    }
    return Result<InspectorPropertyAddress>::Err(
        ErrorCode::InvalidData, "Inspector property intent references an unknown UI key",
        ErrorSubsystem::Editor);
}

auto InspectorProjection::ResolveSection(UiKey key) const -> Result<InspectorSectionAddress> {
    const auto found =
        std::find_if(sections_.begin(), sections_.end(),
                     [key](const SectionStorage& section) { return section.key == key; });
    if (found == sections_.end()) {
        return Result<InspectorSectionAddress>::Err(
            ErrorCode::InvalidData, "Inspector section intent references an unknown UI key",
            ErrorSubsystem::Editor);
    }
    return Result<InspectorSectionAddress>::Ok(found->address);
}

auto InspectorProjection::ResolveAction(UiKey key) const -> Result<core::SceneEntityId> {
    for (const auto& section : sections_)
        for (const auto& property : section.properties)
            if (property.key == key && property.kind == StoredRowKind::Action)
                return Result<core::SceneEntityId>::Ok(property.address.entity);
    return Result<core::SceneEntityId>::Err(ErrorCode::InvalidData, "Unknown Inspector action",
                                            ErrorSubsystem::Editor);
}

} // namespace duct::editor
