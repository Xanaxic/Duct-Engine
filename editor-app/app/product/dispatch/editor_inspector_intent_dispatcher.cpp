#include "editor-app/app/product/dispatch/editor_inspector_intent_dispatcher.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/math/epsilon.h"
#include "engine/scene/scene_world.h"
#include "engine/ui/editor_documents/scene_command_context.h"
#include "engine/ui/editor_documents/set_trivial_reflected_property_command.h"
#include "engine/ui/editor_framework/edit_context.h"
#include "engine/ui/editor_framework/editor_reflection_context.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string_view>
#include <utility>

namespace duct::editor {

namespace {

[[nodiscard]] auto ResolveProperty(const EditorInspectorPropertyAddress& address,
                                   const editor_framework::EditorReflectionContext& reflection)
    -> Result<core::PropertyInfo> {
    auto component = reflection.Types().GetComponentType(address.componentTypeHash);
    if (component.IsErr()) {
        return Result<core::PropertyInfo>::Err(std::move(component).TakeError());
    }
    const auto& properties = component.Unwrap().get().properties;
    const auto found = std::find_if(properties.begin(), properties.end(),
                                    [&address](const core::PropertyInfo& property) {
                                        return property.name == address.propertyName;
                                    });
    if (found == properties.end() || found->type != address.propertyType ||
        found->size != address.propertySize) {
        return Result<core::PropertyInfo>::Err(
            ErrorCode::InvalidData,
            "Inspector property address no longer matches the reflection contract",
            ErrorSubsystem::Editor);
    }
    if (!found->CanWrite()) {
        return Result<core::PropertyInfo>::Err(
            ErrorCode::InvalidData, "Inspector property is read-only", ErrorSubsystem::Editor);
    }
    return Result<core::PropertyInfo>::Ok(*found);
}

[[nodiscard]] auto ValidateNewValue(const core::PropertyInfo& property,
                                    const EditorInspectorPropertyValue& value,
                                    const editor_framework::EditorReflectionContext& reflection)
    -> Result<const void*> {
    switch (property.type) {
    case core::PropertyType::Bool:
        if (const auto* typed = std::get_if<bool>(&value)) {
            return Result<const void*>::Ok(typed);
        }
        break;
    case core::PropertyType::Int32:
        if (const auto* typed = std::get_if<std::int32_t>(&value)) {
            return Result<const void*>::Ok(typed);
        }
        break;
    case core::PropertyType::Float32:
        if (const auto* typed = std::get_if<float>(&value);
            typed != nullptr && std::isfinite(*typed)) {
            return Result<const void*>::Ok(typed);
        }
        break;
    case core::PropertyType::Float3:
        if (const auto* typed = std::get_if<math::float3>(&value);
            typed != nullptr && math::IsFinite(*typed)) {
            return Result<const void*>::Ok(typed);
        }
        break;
    case core::PropertyType::Enum:
        if (const auto* typed = std::get_if<std::uint64_t>(&value)) {
            auto enumType = reflection.Types().GetEnumType(property.enumHash);
            if (enumType.IsErr()) {
                return Result<const void*>::Err(std::move(enumType).TakeError());
            }
            const std::uint64_t canonical = core::CanonicalizeEnumRawValue(*typed, property.size);
            if (canonical != *typed || enumType.Unwrap().get().GetName(canonical).IsErr()) {
                return Result<const void*>::Err(ErrorCode::InvalidData,
                                                "Inspector enum value is not registered",
                                                ErrorSubsystem::Editor);
            }
            return Result<const void*>::Ok(typed);
        }
        break;
    default:
        return Result<const void*>::Err(
            ErrorCode::InvalidData,
            "Inspector property type has no undoable product writeback path",
            ErrorSubsystem::Editor);
    }
    return Result<const void*>::Err(ErrorCode::InvalidData,
                                    "Inspector property value type does not match reflection",
                                    ErrorSubsystem::Editor);
}

} // namespace

auto EditorInspectorIntentDispatcher::Dispatch(
    EditorInspectorUiState& state, const EditorInspectorProjection& projection,
    std::span<const EditorInspectorIntent> intents, scene::SceneWorld& sceneWorld,
    const editor_framework::EditorReflectionContext& reflection,
    editor_framework::EditContext& editContext) -> Result<void> {
    EditorInspectorUiState next = state;
    const bool editWasActive = activeEdit_.has_value();
    for (const EditorInspectorIntent& intent : intents) {
        auto dispatched =
            DispatchOne(next, projection, intent, sceneWorld, reflection, editContext);
        if (dispatched.IsErr()) {
            if (!editWasActive && activeEdit_.has_value()) {
                editor_documents::SceneCommandContext commandContext(sceneWorld);
                auto cancelled = editContext.commandStack.CancelMergeGesture(activeEdit_->mergeKey,
                                                                             commandContext);
                activeEdit_.reset();
                next.activeProperty.reset();
                if (cancelled.IsErr()) {
                    return Result<void>::Err(std::move(cancelled).TakeError());
                }
            }
            return dispatched;
        }
    }
    DUCT_TRY(ValidateEditorInspectorUiState(next));
    state = std::move(next);
    return Result<void>::Ok();
}

auto EditorInspectorIntentDispatcher::IsEditing() const noexcept -> bool {
    return activeEdit_.has_value();
}

auto EditorInspectorIntentDispatcher::DispatchOne(
    EditorInspectorUiState& state, const EditorInspectorProjection& projection,
    const EditorInspectorIntent& intent, scene::SceneWorld& sceneWorld,
    const editor_framework::EditorReflectionContext& reflection,
    editor_framework::EditContext& editContext) -> Result<void> {
    if (const auto* expanded = std::get_if<EditorSetInspectorSectionExpandedIntent>(&intent)) {
        DUCT_TRY_ASSIGN(const EditorInspectorSectionAddress address,
                        projection.ResolveSection(expanded->key));
        if (expanded->expanded) {
            state.collapsedComponents.erase(address.componentTypeHash);
        } else {
            state.collapsedComponents.insert(address.componentTypeHash);
        }
        return Result<void>::Ok();
    }
    if (const auto* scroll = std::get_if<EditorSetInspectorScrollIntent>(&intent)) {
        if (!std::isfinite(scroll->offset) || scroll->offset < 0.0F) {
            return Result<void>::Err(ErrorCode::InvalidData, "Inspector scroll intent is invalid",
                                     ErrorSubsystem::Editor);
        }
        state.scrollOffset = scroll->offset;
        return Result<void>::Ok();
    }

    const auto* edit = std::get_if<EditorEditInspectorPropertyIntent>(&intent);
    if (edit == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData, "Unknown Inspector intent",
                                 ErrorSubsystem::Editor);
    }

    editor_documents::SceneCommandContext commandContext(sceneWorld);
    switch (edit->phase) {
    case EditorPropertyEditPhase::Begin: {
        if (activeEdit_.has_value() || editContext.commandStack.IsMergeGestureActive()) {
            return Result<void>::Err(ErrorCode::InvalidState,
                                     "Inspector property edit is already active",
                                     ErrorSubsystem::Editor);
        }
        DUCT_TRY_ASSIGN(const EditorInspectorPropertyAddress address,
                        projection.ResolveProperty(edit->key));
        DUCT_TRY_ASSIGN(const core::PropertyInfo property, ResolveProperty(address, reflection));
        (void)property;
        const auto mergeKey = NextMergeKey();
        DUCT_TRY(editContext.commandStack.BeginMergeGesture(mergeKey));
        activeEdit_ = ActiveEdit{.key = edit->key, .address = address, .mergeKey = mergeKey};
        state.activeProperty = edit->key;
        return Result<void>::Ok();
    }
    case EditorPropertyEditPhase::Update: {
        if (!activeEdit_.has_value() || activeEdit_->key != edit->key) {
            return Result<void>::Err(ErrorCode::InvalidState,
                                     "Inspector property update does not match the active edit",
                                     ErrorSubsystem::Editor);
        }
        DUCT_TRY_ASSIGN(const EditorInspectorPropertyAddress projectedAddress,
                        projection.ResolveProperty(edit->key));
        if (projectedAddress != activeEdit_->address) {
            return Result<void>::Err(ErrorCode::InvalidState,
                                     "Inspector property address changed during an active edit",
                                     ErrorSubsystem::Editor);
        }
        DUCT_TRY_ASSIGN(core::PropertyInfo property,
                        ResolveProperty(activeEdit_->address, reflection));
        DUCT_TRY_ASSIGN(const void* newValue, ValidateNewValue(property, edit->value, reflection));
        auto command = editor_documents::SetTrivialReflectedPropertyCommand::Create(
            sceneWorld, reflection.Editors(), activeEdit_->address.entity,
            activeEdit_->address.componentTypeHash, std::move(property), newValue);
        if (command.IsErr()) {
            return Result<void>::Err(std::move(command).TakeError());
        }
        return editContext.commandStack.Execute(std::move(command).Unwrap(), commandContext,
                                                activeEdit_->mergeKey);
    }
    case EditorPropertyEditPhase::Commit:
        if (!activeEdit_.has_value() || activeEdit_->key != edit->key) {
            return Result<void>::Err(ErrorCode::InvalidState,
                                     "Inspector commit does not match the active edit",
                                     ErrorSubsystem::Editor);
        }
        DUCT_TRY(editContext.commandStack.CommitMergeGesture(activeEdit_->mergeKey));
        activeEdit_.reset();
        state.activeProperty.reset();
        return Result<void>::Ok();
    case EditorPropertyEditPhase::Cancel:
        if (!activeEdit_.has_value() || activeEdit_->key != edit->key) {
            return Result<void>::Err(ErrorCode::InvalidState,
                                     "Inspector cancel does not match the active edit",
                                     ErrorSubsystem::Editor);
        }
        DUCT_TRY(
            editContext.commandStack.CancelMergeGesture(activeEdit_->mergeKey, commandContext));
        activeEdit_.reset();
        state.activeProperty.reset();
        return Result<void>::Ok();
    }
    return Result<void>::Err(ErrorCode::InvalidData, "Inspector edit phase is invalid",
                             ErrorSubsystem::Editor);
}

auto EditorInspectorIntentDispatcher::NextMergeKey() noexcept
    -> editor_framework::EditorCommandMergeKey {
    if (nextGestureId_ == 0) {
        nextGestureId_ = 1;
    }
    return {.gestureId = nextGestureId_++};
}

} // namespace duct::editor
