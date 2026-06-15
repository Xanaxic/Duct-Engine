#pragma once

#include "engine/core/error/result.h"

#include <functional>

namespace duct::core {
class TypeRegistry;
struct ComponentTypeDesc;
struct PropertyInfo;
} // namespace duct::core

namespace duct::editor_ui {

/// Callback fired by the writeable DrawComponent overload when a property's
/// widget reports a real edit. The renderer owns only the UI buffer; the caller
/// owns the storage write and any semantic side effects.
using PropertyWriteCallback =
    std::function<Result<void>(const core::PropertyInfo& prop, const void* newValue)>;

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
/// The read-only overload draws disabled widgets; the writeable overload draws
/// editable widgets and reports changes through PropertyWriteCallback.
/// Unsupported property types render an explicit "(unsupported type)" row
/// rather than being silently skipped, so missing renderer coverage is visible.
class PropertyRenderer {
  public:
    /// Draw all visible properties of `desc` for the instance at `instance`.
    /// `typeRegistry` resolves enum names for PropertyType::Enum fields.
    /// Must be called inside an active ImGui frame (between Begin/End of the
    /// hosting window). Returns Err only on a contract violation (null instance);
    /// individual unsupported/unreadable properties are shown inline, not failed.
    [[nodiscard]] auto DrawComponent(const core::ComponentTypeDesc& desc, const void* instance,
                                     const core::TypeRegistry& typeRegistry) -> Result<void>;

    /// Draw all visible writable properties as editable widgets. Properties
    /// where PropertyInfo::CanWrite() is false are rendered through the
    /// read-only path. When an editable widget reports a changed value,
    /// `onWrite` is called with a pointer to a `prop.size` byte buffer
    /// containing the new value. Any callback Err is propagated.
    [[nodiscard]] auto DrawComponent(const core::ComponentTypeDesc& desc, void* instance,
                                     const core::TypeRegistry& typeRegistry,
                                     const PropertyWriteCallback& onWrite) -> Result<void>;
};

} // namespace duct::editor_ui
