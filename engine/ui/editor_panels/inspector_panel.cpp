#include "engine/ui/editor_panels/inspector_panel.h"

#include "engine/core/error/error_code.h"
#include "engine/core/math/vec3.h"
#include "engine/ecs/component_inspector_registry.h"
#include "engine/scene/scene_world.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/dgui/dgui_frame.h"
#include "engine/ui/editor_documents/scene_command_context.h"
#include "engine/ui/editor_documents/set_trivial_reflected_property_command.h"
#include "engine/ui/editor_framework/edit_context.h"
#include "engine/ui/editor_framework/editor_reflection_context.h"
#include "engine/ui/editor_framework/editor_services.h"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <optional>
#include <sstream>
#include <string>
#include <type_traits>
#include <utility>

namespace duct::editor {

namespace {

constexpr editor_framework::EditorPanelDesc kInspectorPanelDesc{
    .stableName = "duct.inspector",
    .displayTitle = "Inspector",
    .defaultDockSlot = editor_framework::EditorDockSlot::Right,
    .openByDefault = true,
};

void SanitizeSelection(editor_framework::EditorSelection& selection,
                       const scene::SceneWorld& sceneWorld) {
    selection.selected.erase(std::remove_if(selection.selected.begin(), selection.selected.end(),
                                            [&](ecs::EntityHandle entity) {
                                                return !sceneWorld.GetSceneId(entity).has_value();
                                            }),
                             selection.selected.end());

    if (selection.primary.has_value() && !sceneWorld.GetSceneId(*selection.primary).has_value()) {
        selection.primary = selection.selected.empty()
                                ? std::optional<ecs::EntityHandle>{}
                                : std::optional<ecs::EntityHandle>{selection.selected.front()};
    }
}

template <typename T>
[[nodiscard]] auto FormatScalarProperty(const core::PropertyInfo& property, const void* instance)
    -> Result<std::string> {
    auto value = property.GetValue<T>(instance);
    if (value.IsErr()) {
        return Result<std::string>::Err(value.GetError(), std::string(value.GetMessage()));
    }
    if constexpr (std::is_same_v<T, bool>) {
        return Result<std::string>::Ok(value.Unwrap() ? "true" : "false");
    } else {
        return Result<std::string>::Ok(std::to_string(value.Unwrap()));
    }
}

[[nodiscard]] auto FormatFloat3Property(const core::PropertyInfo& property, const void* instance)
    -> Result<std::string> {
    auto value = property.GetValue<math::float3>(instance);
    if (value.IsErr()) {
        return Result<std::string>::Err(value.GetError(), std::string(value.GetMessage()));
    }
    const auto vector = value.Unwrap();
    std::ostringstream out;
    out << vector.x << ", " << vector.y << ", " << vector.z;
    return Result<std::string>::Ok(out.str());
}

[[nodiscard]] auto FormatEnumProperty(const core::TypeRegistry& types,
                                      const core::PropertyInfo& property, const void* instance)
    -> Result<std::string> {
    std::uint64_t rawValue = 0;
    auto copied = property.CopyValue(instance, &rawValue);
    if (copied.IsErr()) {
        return Result<std::string>::Err(copied.GetError(), std::string(copied.GetMessage()));
    }
    auto enumType = types.GetEnumType(property.enumHash);
    if (enumType.IsErr()) {
        return Result<std::string>::Err(enumType.GetError(), std::string(enumType.GetMessage()));
    }
    const std::uint64_t raw = core::CanonicalizeEnumRawValue(rawValue, property.size);
    auto name = enumType.Unwrap().get().GetName(raw);
    if (name.IsErr()) {
        return Result<std::string>::Err(name.GetError(), std::string(name.GetMessage()));
    }
    return Result<std::string>::Ok(std::string{name.Unwrap()});
}

[[nodiscard]] auto FormatPropertyValue(const core::TypeRegistry& types,
                                       const core::PropertyInfo& property, const void* instance)
    -> Result<std::string> {
    switch (property.type) {
    case core::PropertyType::Bool:
        return FormatScalarProperty<bool>(property, instance);
    case core::PropertyType::Int32:
        return FormatScalarProperty<std::int32_t>(property, instance);
    case core::PropertyType::Float32:
        return FormatScalarProperty<float>(property, instance);
    case core::PropertyType::Float3:
        return FormatFloat3Property(property, instance);
    case core::PropertyType::Enum:
        return FormatEnumProperty(types, property, instance);
    default:
        return Result<std::string>::Ok("(read-only unsupported type)");
    }
}

[[nodiscard]] auto InspectorPropertyStableId(core::SceneEntityId sceneId,
                                             std::uint64_t componentTypeHash,
                                             const core::PropertyInfo& property) -> std::string {
    return "inspector." + core::FormatGuid(sceneId) + "." + std::to_string(componentTypeHash) +
           "." + property.name;
}

template <typename T>
[[nodiscard]] auto ExecuteInspectorEdit(editor_framework::EditContext& context,
                                        const editor_framework::EditorReflectionContext& reflection,
                                        core::SceneEntityId sceneId,
                                        std::uint64_t componentTypeHash,
                                        const core::PropertyInfo& property, const T& value,
                                        editor_framework::EditorCommandMergeKey mergeKey = {})
    -> Result<void> {
    auto command = editor_documents::SetTrivialReflectedPropertyCommand::Create(
        *context.sceneWorld, reflection.Editors(), sceneId, componentTypeHash, property, &value);
    if (command.IsErr()) {
        return Result<void>::Err(command.GetError(), std::string(command.GetMessage()));
    }
    editor_documents::SceneCommandContext commandContext(*context.sceneWorld);
    return context.commandStack.Execute(std::move(command).Unwrap(), commandContext, mergeKey);
}

template <typename T, typename DrawFn>
[[nodiscard]] auto DrawEditableProperty(editor_framework::EditContext& context,
                                        const editor_framework::EditorReflectionContext& reflection,
                                        core::SceneEntityId sceneId,
                                        std::uint64_t componentTypeHash,
                                        const core::PropertyInfo& property, const void* instance,
                                        const std::string& stableId, DrawFn&& draw)
    -> Result<void> {
    auto value = property.GetValue<T>(instance);
    if (value.IsErr()) {
        return Result<void>::Err(value.GetError(), std::string(value.GetMessage()));
    }
    auto drawn = draw(value.Unwrap());
    if (drawn.IsErr()) {
        return Result<void>::Err(drawn.GetError(), std::string(drawn.GetMessage()));
    }
    auto edit = drawn.Unwrap();
    if (!edit.interaction.edited) {
        return Result<void>::Ok();
    }

    editor_framework::EditorCommandMergeKey mergeKey{};
    if (edit.interaction.active && (property.type == core::PropertyType::Float32 ||
                                    property.type == core::PropertyType::Float3)) {
        mergeKey.gestureId = dgui::HashStableId(stableId);
    }
    return ExecuteInspectorEdit(context, reflection, sceneId, componentTypeHash, property,
                                edit.value, mergeKey);
}

template <typename T>
[[nodiscard]] auto
ExecuteInspectorEnumEdit(editor_framework::EditContext& context,
                         const editor_framework::EditorReflectionContext& reflection,
                         core::SceneEntityId sceneId, std::uint64_t componentTypeHash,
                         const core::PropertyInfo& property, std::uint64_t rawValue)
    -> Result<void> {
    static_assert(sizeof(T) <= sizeof(rawValue));
    T value{};
    const std::uint64_t canonical = core::CanonicalizeEnumRawValue(rawValue, sizeof(T));
    std::memcpy(&value, &canonical, sizeof(value));
    return ExecuteInspectorEdit(context, reflection, sceneId, componentTypeHash, property, value);
}

[[nodiscard]] auto DrawEditableEnumProperty(
    const dgui::DguiContext& dguiContext, editor_framework::EditContext& context,
    const editor_framework::EditorReflectionContext& reflection, core::SceneEntityId sceneId,
    const core::ComponentTypeDesc& component, const core::PropertyInfo& property,
    const void* instance, const std::string& stableId) -> Result<void> {
    std::uint64_t currentRaw = 0;
    auto copied = property.CopyValue(instance, &currentRaw);
    if (copied.IsErr()) {
        return Result<void>::Err(copied.GetError(), std::string(copied.GetMessage()));
    }
    const std::uint64_t canonicalCurrent =
        core::CanonicalizeEnumRawValue(currentRaw, property.size);
    auto enumType = reflection.Types().GetEnumType(property.enumHash);
    if (enumType.IsErr()) {
        return Result<void>::Err(enumType.GetError(), std::string(enumType.GetMessage()));
    }

    auto label = dgui::SeparatorText(dguiContext, property.name);
    if (label.IsErr()) {
        return label;
    }
    for (const auto& option : enumType.Unwrap().get().values) {
        const std::string optionId = stableId + ".enum." + std::to_string(option.rawValue);
        auto selected =
            dgui::SelectOption(dguiContext, dgui::DguiSelectOptionDesc{
                                                .id = dgui::DguiId{.value = optionId},
                                                .label = option.name,
                                                .selected = option.rawValue == canonicalCurrent,
                                            });
        if (selected.IsErr()) {
            return Result<void>::Err(selected.GetError(), std::string(selected.GetMessage()));
        }
        if (!selected.Unwrap().interaction.pressed) {
            continue;
        }

        switch (property.size) {
        case sizeof(std::uint8_t):
            return ExecuteInspectorEnumEdit<std::uint8_t>(
                context, reflection, sceneId, component.typeHash, property, option.rawValue);
        case sizeof(std::uint16_t):
            return ExecuteInspectorEnumEdit<std::uint16_t>(
                context, reflection, sceneId, component.typeHash, property, option.rawValue);
        case sizeof(std::uint32_t):
            return ExecuteInspectorEnumEdit<std::uint32_t>(
                context, reflection, sceneId, component.typeHash, property, option.rawValue);
        case sizeof(std::uint64_t):
            return ExecuteInspectorEnumEdit<std::uint64_t>(
                context, reflection, sceneId, component.typeHash, property, option.rawValue);
        default:
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "InspectorPanel enum property has unsupported storage size");
        }
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto
DrawInspectorProperty(const dgui::DguiContext& dguiContext, editor_framework::EditContext& context,
                      const editor_framework::EditorReflectionContext& reflection,
                      core::SceneEntityId sceneId, const core::ComponentTypeDesc& component,
                      const core::PropertyInfo& property, const void* instance) -> Result<void> {
    const std::string stableId = InspectorPropertyStableId(sceneId, component.typeHash, property);
    if (!property.CanWrite()) {
        auto formatted = FormatPropertyValue(reflection.Types(), property, instance);
        if (formatted.IsErr()) {
            return Result<void>::Err(formatted.GetError(), std::string(formatted.GetMessage()));
        }
        return dgui::LabelValue(dguiContext, property.name, formatted.Unwrap());
    }

    switch (property.type) {
    case core::PropertyType::Enum:
        return DrawEditableEnumProperty(dguiContext, context, reflection, sceneId, component,
                                        property, instance, stableId);
    case core::PropertyType::Bool:
        return DrawEditableProperty<bool>(
            context, reflection, sceneId, component.typeHash, property, instance, stableId,
            [&](bool value) {
                return dgui::BoolEdit(dguiContext, dgui::DguiBoolEditDesc{
                                                       .id = dgui::DguiId{.value = stableId},
                                                       .label = property.name,
                                                       .value = value,
                                                   });
            });
    case core::PropertyType::Int32:
        return DrawEditableProperty<std::int32_t>(
            context, reflection, sceneId, component.typeHash, property, instance, stableId,
            [&](std::int32_t value) {
                return dgui::Int32Edit(dguiContext, dgui::DguiInt32EditDesc{
                                                        .id = dgui::DguiId{.value = stableId},
                                                        .label = property.name,
                                                        .value = value,
                                                    });
            });
    case core::PropertyType::Float32:
        return DrawEditableProperty<float>(
            context, reflection, sceneId, component.typeHash, property, instance, stableId,
            [&](float value) {
                return dgui::FloatEdit(dguiContext, dgui::DguiFloatEditDesc{
                                                        .id = dgui::DguiId{.value = stableId},
                                                        .label = property.name,
                                                        .value = value,
                                                    });
            });
    case core::PropertyType::Float3:
        return DrawEditableProperty<math::float3>(
            context, reflection, sceneId, component.typeHash, property, instance, stableId,
            [&](math::float3 value) {
                return dgui::Float3Edit(dguiContext, dgui::DguiFloat3EditDesc{
                                                         .id = dgui::DguiId{.value = stableId},
                                                         .label = property.name,
                                                         .value = value,
                                                     });
            });
    default: {
        auto formatted = FormatPropertyValue(reflection.Types(), property, instance);
        if (formatted.IsErr()) {
            return Result<void>::Err(formatted.GetError(), std::string(formatted.GetMessage()));
        }
        return dgui::LabelValue(dguiContext, property.name, formatted.Unwrap());
    }
    }
}

[[nodiscard]] auto DrawInspectorProperties(
    const dgui::DguiContext& dguiContext, editor_framework::EditContext& context,
    const editor_framework::EditorReflectionContext& reflection) -> Result<void> {
    if (!context.selection.HasSelection()) {
        return dgui::TextDisabled(dguiContext, "No entity selected.");
    }

    const ecs::EntityHandle entity = context.selection.primary.value();
    const auto& sceneWorld = *context.sceneWorld;
    const auto selectedSceneId = sceneWorld.GetSceneId(entity);
    if (!selectedSceneId.has_value()) {
        return Result<void>::Err(ErrorCode::EntityNotFound,
                                 "InspectorPanel: selected entity has no SceneId");
    }

    const std::string entityName = sceneWorld.GetName(entity).empty()
                                       ? "Entity " + std::to_string(entity.index)
                                       : sceneWorld.GetName(entity);
    auto entityHeading = dgui::SeparatorText(dguiContext, "Entity");
    if (entityHeading.IsErr()) {
        return Result<void>::Err(entityHeading.GetError(), std::string(entityHeading.GetMessage()));
    }
    auto entityNameRow = dgui::LabelValue(dguiContext, "Name", entityName);
    if (entityNameRow.IsErr()) {
        return Result<void>::Err(entityNameRow.GetError(), std::string(entityNameRow.GetMessage()));
    }
    auto entityIdRow =
        dgui::LabelValue(dguiContext, "Scene ID", core::FormatGuid(selectedSceneId.value()));
    if (entityIdRow.IsErr()) {
        return Result<void>::Err(entityIdRow.GetError(), std::string(entityIdRow.GetMessage()));
    }

    const auto& world = sceneWorld.GetWorld();
    const auto& typeRegistry = reflection.Types();
    const auto& inspector = reflection.Inspector();
    Result<void> drawResult = Result<void>::Ok();
    bool hasComponents = false;

    typeRegistry.ForEachComponent([&](const core::ComponentTypeDesc& desc) {
        if (drawResult.IsErr()) {
            return;
        }
        auto view = inspector.GetInstance(world, entity, desc.typeHash);
        if (view.IsErr()) {
            drawResult = Result<void>::Err(view.GetError(),
                                           "InspectorPanel: " + std::string(view.GetMessage()));
            return;
        }
        const auto componentView = view.Unwrap();
        if (!componentView.IsPresent()) {
            return;
        }
        hasComponents = true;
        auto heading = dgui::SeparatorText(dguiContext, desc.typeName);
        if (heading.IsErr()) {
            drawResult = heading;
            return;
        }
        const void* instance = componentView.instance;
        for (const auto& property : desc.properties) {
            if (!property.IsVisible()) {
                continue;
            }
            auto row = DrawInspectorProperty(dguiContext, context, reflection,
                                             selectedSceneId.value(), desc, property, instance);
            if (row.IsErr()) {
                drawResult =
                    Result<void>::Err(row.GetError(), "InspectorPanel property '" + property.name +
                                                          "': " + std::string(row.GetMessage()));
                return;
            }
        }
    });
    if (drawResult.IsOk() && !hasComponents) {
        return dgui::TextDisabled(dguiContext, "Selected entity has no inspectable components.");
    }
    return drawResult;
}

} // namespace

auto InspectorPanel::Desc() const noexcept -> const editor_framework::EditorPanelDesc& {
    return kInspectorPanelDesc;
}

auto InspectorPanel::Draw(editor_framework::EditorPanelContext& ctx) -> Result<void> {
    if (ctx.services == nullptr || ctx.services->editContext == nullptr ||
        ctx.services->reflection == nullptr || ctx.services->dguiFrame == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "InspectorPanel::Draw: editor services are required");
    }
    if (ctx.services->editContext->sceneWorld == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "InspectorPanel::Draw: EditContext has no SceneWorld");
    }
    SanitizeSelection(ctx.services->editContext->selection, *ctx.services->editContext->sceneWorld);

    auto windowResult = dgui::DguiWindowScope::Begin(
        *ctx.services->dguiFrame,
        dgui::DguiWindowDesc{.stableId = kInspectorPanelDesc.stableName.data(),
                             .title = kInspectorPanelDesc.displayTitle.data(),
                             .open = ctx.panelOpen});
    if (windowResult.IsErr()) {
        return Result<void>::Err(windowResult.GetError(), std::string(windowResult.GetMessage()));
    }
    auto window = std::move(windowResult).Unwrap();
    if (window.IsVisible()) {
        auto drawn = DrawInspectorProperties(ctx.services->dguiFrame->Context(),
                                             *ctx.services->editContext, *ctx.services->reflection);
        if (drawn.IsErr()) {
            return drawn;
        }
    }
    return window.End();
}

} // namespace duct::editor
