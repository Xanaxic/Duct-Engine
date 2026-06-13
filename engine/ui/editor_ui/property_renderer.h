#pragma once

#include "engine/core/error/result.h"

namespace duct::core {
class TypeRegistry;
struct ComponentTypeDesc;
} // namespace duct::core

namespace duct::editor_ui {

/// Renders a component's properties as a read-only ImGui property grid.
///
/// This is a pure UI-semantic layer: it consumes only reflection data
/// (`core::ComponentTypeDesc` describing the layout, a `const void*` pointing at
/// a live instance, and a `core::TypeRegistry` used solely to resolve enum value
/// names). It deliberately does NOT depend on ECS or Scene — the caller
/// (editor framework / panels) is responsible for fetching the instance pointer
/// and passing a frame-local borrowed view. The pointer is read within this call
/// only and never stored.
///
/// Every property is drawn with disabled (read-only) widgets in v0. Unsupported
/// property types render an explicit "(unsupported type)" row rather than being
/// silently skipped, so missing renderer coverage is visible.
class PropertyRenderer {
  public:
    /// Draw all visible properties of `desc` for the instance at `instance`.
    /// `typeRegistry` resolves enum names for PropertyType::Enum fields.
    /// Must be called inside an active ImGui frame (between Begin/End of the
    /// hosting window). Returns Err only on a contract violation (null instance);
    /// individual unsupported/unreadable properties are shown inline, not failed.
    [[nodiscard]] auto DrawComponent(const core::ComponentTypeDesc& desc, const void* instance,
                                     const core::TypeRegistry& typeRegistry) -> Result<void>;
};

} // namespace duct::editor_ui
