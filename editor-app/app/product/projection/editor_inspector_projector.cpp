#include "editor-app/app/product/projection/editor_inspector_projector.h"

#include "engine/camera/camera_component.h"
#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/math/epsilon.h"
#include "engine/ecs/component_inspector_registry.h"
#include "engine/ecs/world.h"
#include "engine/scene/components/light.h"
#include "engine/scene/components/reflection_probe.h"
#include "engine/scene/components/transform.h"
#include "engine/scene/scene_world.h"
#include "engine/ui/editor_framework/editor_reflection_context.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <string_view>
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

} // namespace

auto ValidateInspectorUiState(const InspectorUiState& state) -> Result<void> {
    if (!std::isfinite(state.scrollOffset) || state.scrollOffset < 0.0F ||
        state.collapsedComponents.contains(0)) {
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
    projection.identityType_ = "Scene Entity";
    projection.identityIcon_ =
        input.sceneWorld->GetWorld().HasComponent<scene::DirectionalLight>(*selected)
            ? ui_theme::EditorIconRole::EditorLight
        : input.sceneWorld->GetWorld().HasComponent<scene::ReflectionProbe>(*selected)
            ? ui_theme::EditorIconRole::EditorReflectionProbe
            : ui_theme::EditorIconRole::EditorObject;
    projection.identityStatus_ =
        input.readOnly
            ? "Read only"
            : (input.sceneWorld->HasUnknownComponents(selectedId) ? "Has unknown components"
                                                                  : "Editable");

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
    for (const core::ComponentTypeDesc* componentType : componentTypes) {
        auto instance = input.reflection->Inspector().GetInstance(
            input.sceneWorld->GetWorld(), *selected, componentType->typeHash);
        if (instance.IsErr()) {
            return Result<InspectorProjection>::Err(std::move(instance).TakeError());
        }
        if (!instance.Unwrap().IsPresent()) {
            continue;
        }

        SectionStorage section{
            .key = UiKey{nextKey++},
            .address = {.componentTypeHash = componentType->typeHash},
            .title = HumanizeIdentifier(componentType->typeName),
            .expanded = !input.uiState->collapsedComponents.contains(componentType->typeHash),
        };
        if (componentType->typeHash == scene::ReflectionProbe::StaticTypeHash()) {
            const auto* probe =
                static_cast<const scene::ReflectionProbe*>(instance.Unwrap().instance);
            section.properties.push_back({.key = UiKey{nextKey++},
                                          .address = {.entity = selectedId},
                                          .label = "Reflection",
                                          .kind = StoredRowKind::Text,
                                          .access = inspector::PropertyAccess::ReadOnly,
                                          .textValue = input.reflectionStatus
                                                           ? input.reflectionStatus(selectedId)
                                                       : probe->reflection.IsNull() ? "Not baked"
                                                                                    : "Baked"});
        }
        if (componentType->typeHash == scene::ReflectionProbe::StaticTypeHash()) {
            auto& status = section.properties.front();
            status.warning = status.textValue.starts_with("Box size must be positive") ||
                             status.textValue.starts_with("Capture point outside box") ||
                             status.textValue.starts_with("Invalid value");
        }
        for (const core::PropertyInfo& property : componentType->properties) {
            if (!property.IsVisible()) {
                continue;
            }
            // bake-owned reference: association is written only by Bake Lighting.
            if (componentType->typeHash == scene::ReflectionProbe::StaticTypeHash() &&
                property.name == "reflection")
                continue;
            const bool directionalLight =
                componentType->typeHash == scene::DirectionalLight::StaticTypeHash();
            const bool shadowBias = directionalLight && property.name == "shadowDepthBias";
            const bool shadowNormal = directionalLight && property.name == "shadowNormalOffset";
            const bool shadowDistance = directionalLight && property.name == "shadowDistance";
            if ((shadowBias || shadowNormal || shadowDistance) &&
                !static_cast<const scene::DirectionalLight*>(instance.Unwrap().instance)
                     ->castsShadow)
                continue;
            PropertyStorage stored{
                .key = UiKey{nextKey++},
                .address = {.entity = selectedId,
                            .componentTypeHash = componentType->typeHash,
                            .propertyName = property.name,
                            .propertyType = property.type,
                            .propertySize = property.size},
                .label = HumanizeIdentifier(property.name),
                .typeLabel = std::string(PropertyTypeLabel(property.type)),
                .editing = input.editingProperty == UiKey{nextKey - 1},
            };
            if (shadowBias || shadowNormal) {
                stored.step = 0.05F;
                stored.precision = 2;
                stored.hint = "0–4 texels";
            }
            if (directionalLight && (shadowBias || shadowNormal || property.name == "intensity" ||
                                     property.name == "ambientStrength"))
                stored.minimum = 0.0F;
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
            switch (property.type) {
            case core::PropertyType::Bool: {
                DUCT_TRY_ASSIGN(const bool value,
                                ReadProperty<bool>(property, instance.Unwrap().instance));
                stored.kind = StoredRowKind::Bool;
                stored.value = value;
                stored.access = writable ? inspector::PropertyAccess::Editable
                                         : inspector::PropertyAccess::ReadOnly;
                break;
            }
            case core::PropertyType::Int32: {
                DUCT_TRY_ASSIGN(const std::int32_t value,
                                ReadProperty<std::int32_t>(property, instance.Unwrap().instance));
                stored.kind = StoredRowKind::Integer;
                stored.value = value;
                stored.access = writable ? inspector::PropertyAccess::Editable
                                         : inspector::PropertyAccess::ReadOnly;
                break;
            }
            case core::PropertyType::Float32: {
                DUCT_TRY_ASSIGN(const float value,
                                ReadProperty<float>(property, instance.Unwrap().instance));
                stored.kind = StoredRowKind::Float;
                stored.value = value;
                stored.access = writable ? inspector::PropertyAccess::Editable
                                         : inspector::PropertyAccess::ReadOnly;
                break;
            }
            case core::PropertyType::Float3: {
                DUCT_TRY_ASSIGN(const math::float3 value,
                                ReadProperty<math::float3>(property, instance.Unwrap().instance));
                stored.kind = directionalLight && property.name == "color" ? StoredRowKind::Color
                                                                           : StoredRowKind::Float3;
                stored.value = value;
                stored.access = writable ? inspector::PropertyAccess::Editable
                                         : inspector::PropertyAccess::ReadOnly;
                break;
            }
            case core::PropertyType::Quat: {
                DUCT_TRY_ASSIGN(const math::Quat value,
                                ReadProperty<math::Quat>(property, instance.Unwrap().instance));
                stored.kind = StoredRowKind::Rotation;
                stored.value = value;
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
                stored.access = writable ? inspector::PropertyAccess::Editable
                                         : inspector::PropertyAccess::ReadOnly;
                for (const core::EnumValueInfo& option : enumType.Unwrap().get().values) {
                    stored.enumOptions.push_back(
                        {.label = HumanizeIdentifier(option.name), .rawValue = option.rawValue});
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
            section.properties.push_back(std::move(stored));
        }
        if (componentType->typeHash == scene::DirectionalLight::StaticTypeHash()) {
            const auto castsShadow = std::ranges::find(
                section.properties, "castsShadow",
                [](const PropertyStorage& property) { return property.address.propertyName; });
            const auto shadow =
                std::ranges::find_if(section.properties, [](const PropertyStorage& property) {
                    const auto& name = property.address.propertyName;
                    return name == "shadowDepthBias" || name == "shadowNormalOffset" ||
                           name == "shadowDistance";
                });
            // Reflection follows memory offsets for persistence. Inspector groups the enable
            // control before its dependent fields without changing component layout or row keys.
            if (shadow != section.properties.end() && castsShadow != section.properties.end() &&
                shadow < castsShadow)
                std::rotate(shadow, castsShadow, castsShadow + 1);
        }
        if (!section.properties.empty()) {
            projection.sections_.push_back(std::move(section));
        }
    }

    projection.RebuildViews();
    DUCT_TRY(inspector::ValidateModel(projection.model_));
    return Result<InspectorProjection>::Ok(std::move(projection));
}

InspectorProjection::InspectorProjection(InspectorProjection&& other) noexcept
    : identityName_(std::move(other.identityName_)), identityType_(std::move(other.identityType_)),
      identityStatus_(std::move(other.identityStatus_)), identityIcon_(other.identityIcon_),
      emptyMessage_(std::move(other.emptyMessage_)), scrollOffset_(other.scrollOffset_),
      sections_(std::move(other.sections_)) {
    RebuildViews();
}

auto InspectorProjection::operator=(InspectorProjection&& other) noexcept -> InspectorProjection& {
    if (this == &other) {
        return *this;
    }
    identityName_ = std::move(other.identityName_);
    identityType_ = std::move(other.identityType_);
    identityStatus_ = std::move(other.identityStatus_);
    identityIcon_ = other.identityIcon_;
    emptyMessage_ = std::move(other.emptyMessage_);
    scrollOffset_ = other.scrollOffset_;
    sections_ = std::move(other.sections_);
    RebuildViews();
    return *this;
}

void InspectorProjection::RebuildViews() {
    sectionViews_.clear();
    sectionViews_.reserve(sections_.size());
    for (SectionStorage& section : sections_) {
        section.rowViews.clear();
        section.rowViews.reserve(section.properties.size());
        for (PropertyStorage& property : section.properties) {
            property.enumOptionViews.clear();
            property.enumOptionViews.reserve(property.enumOptions.size());
            for (const EnumOptionStorage& option : property.enumOptions) {
                property.enumOptionViews.push_back(
                    {.label = option.label, .rawValue = option.rawValue});
            }
            switch (property.kind) {
            case StoredRowKind::Bool:
                section.rowViews.emplace_back(inspector::BoolRowModel{
                    .key = property.key,
                    .label = property.label,
                    .checked = std::get<bool>(property.value),
                    .access = property.access,
                });
                break;
            case StoredRowKind::Integer:
                section.rowViews.emplace_back(inspector::IntegerRowModel{
                    .key = property.key,
                    .label = property.label,
                    .value = std::get<std::int32_t>(property.value),
                    .editing = property.editing,
                    .access = property.access,
                });
                break;
            case StoredRowKind::Float:
                section.rowViews.emplace_back(inspector::FloatRowModel{
                    .key = property.key,
                    .label = property.label,
                    .value = std::get<float>(property.value),
                    .step = property.step,
                    .minimum = property.minimum,
                    .precision = property.precision,
                    .hint = property.hint,
                    .unit = property.unit,
                    .editing = property.editing,
                    .access = property.access,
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
                });
                break;
            case StoredRowKind::Color:
                section.rowViews.emplace_back(
                    inspector::ColorRowModel{.key = property.key,
                                             .label = property.label,
                                             .value = std::get<math::float3>(property.value),
                                             .editing = property.editing,
                                             .access = property.access});
                break;
            case StoredRowKind::Rotation:
                section.rowViews.emplace_back(
                    inspector::RotationRowModel{.key = property.key,
                                                .label = property.label,
                                                .value = std::get<math::Quat>(property.value),
                                                .editing = property.editing,
                                                .access = property.access});
                break;
            case StoredRowKind::Enum:
                section.rowViews.emplace_back(inspector::EnumRowModel{
                    .key = property.key,
                    .label = property.label,
                    .options = property.enumOptionViews,
                    .rawValue = std::get<std::uint64_t>(property.value),
                    .access = property.access,
                });
                break;
            case StoredRowKind::Text:
                section.rowViews.emplace_back(inspector::TextRowModel{
                    .key = property.key,
                    .label = property.label,
                    .value = property.textValue,
                    .access = property.access,
                    .warning = property.warning,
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
        }
        const float bodySurfaceHeight = static_cast<float>(section.properties.size()) * 24.0F;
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
                     .locked = false},
        .sections = sectionViews_,
        .emptyMessage = emptyMessage_,
        .scrollOffset = scrollOffset_,
    };
}

auto InspectorProjection::Model() const noexcept -> const inspector::Model& {
    return model_;
}

auto InspectorProjection::ResolveProperty(UiKey key) const -> Result<InspectorPropertyAddress> {
    for (const SectionStorage& section : sections_) {
        const auto found =
            std::find_if(section.properties.begin(), section.properties.end(),
                         [key](const PropertyStorage& property) { return property.key == key; });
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

} // namespace duct::editor
