#pragma once

#include "engine/core/error/result.h"
#include "engine/core/reflection/type_registry.h"
#include "engine/ecs/component_editor_registry.h"
#include "engine/ecs/component_inspector_registry.h"

namespace duct::editor_framework {

/// Owns the editor's reflection state for Inspector display and writeback:
/// a core::TypeRegistry (component + enum metadata), an
/// ecs::ComponentInspectorRegistry (type-erased read-only accessors), and an
/// ecs::ComponentEditorRegistry (type-erased mutable accessors).
///
/// This is the single long-lived owner created once at editor startup — NOT a
/// global/static singleton, and never rebuilt per frame. Construction registers
/// the components the preview scene actually uses (Transform, CameraComponent).
/// Panels borrow the registries by reference; component instance views fetched
/// through them are frame-local and must not be stored across frames.
///
/// Create() performs all registration and returns an error if any component's
/// reflection or accessor registration fails, so a partially-initialised context
/// never escapes.
class EditorReflectionContext {
  public:
    [[nodiscard]] static auto Create() -> Result<EditorReflectionContext>;

    EditorReflectionContext(const EditorReflectionContext&) = delete;
    auto operator=(const EditorReflectionContext&) -> EditorReflectionContext& = delete;
    EditorReflectionContext(EditorReflectionContext&&) noexcept = default;
    auto operator=(EditorReflectionContext&&) noexcept -> EditorReflectionContext& = default;
    ~EditorReflectionContext() = default;

    [[nodiscard]] auto Types() noexcept -> core::TypeRegistry& { return typeRegistry_; }
    [[nodiscard]] auto Types() const noexcept -> const core::TypeRegistry& { return typeRegistry_; }

    [[nodiscard]] auto Inspector() noexcept -> ecs::ComponentInspectorRegistry& {
        return inspectorRegistry_;
    }
    [[nodiscard]] auto Inspector() const noexcept -> const ecs::ComponentInspectorRegistry& {
        return inspectorRegistry_;
    }

    [[nodiscard]] auto Editors() noexcept -> ecs::ComponentEditorRegistry& {
        return editorRegistry_;
    }
    [[nodiscard]] auto Editors() const noexcept -> const ecs::ComponentEditorRegistry& {
        return editorRegistry_;
    }

  private:
    EditorReflectionContext() = default;

    /// Register every component the editor displays. Called once by Create().
    [[nodiscard]] auto RegisterBuiltinComponents() -> Result<void>;

    core::TypeRegistry typeRegistry_{};
    ecs::ComponentInspectorRegistry inspectorRegistry_{};
    ecs::ComponentEditorRegistry editorRegistry_{};
};

} // namespace duct::editor_framework
