#pragma once

#include "engine/core/error/result.h"
#include "engine/core/identity/entity_handle.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <span>

namespace duct::core {
struct PropertyInfo;
} // namespace duct::core

namespace duct::scene {
class SceneWorld;
} // namespace duct::scene

namespace duct::editor {

/// Apply one reflected-property edit to a live component instance.
///
/// This is the single writeback policy used by InspectorPanel and its tests:
///   1. write via PropertyInfo::SetRawValue, preserving ReadOnly/accessor rules
///   2. if the edited component is Transform, mark the scene transform dirty
/// Any failure is returned to the caller; there is no hidden fallback path.
[[nodiscard]] auto WriteReflectedProperty(const core::PropertyInfo& prop, void* instance,
                                          const void* newValue, scene::SceneWorld& sceneWorld,
                                          ecs::EntityHandle entity, std::uint64_t componentTypeHash)
    -> Result<void>;

/// Write `bytes` to `path`, creating missing parent directories.
///
/// Error contract:
///   - parent directory creation fails -> Err(InvalidPath)
///   - file cannot be opened           -> Err(InvalidPath)
///   - write/flush/close fails         -> Err(Unknown)
[[nodiscard]] auto WriteBinaryFile(const std::filesystem::path& path,
                                   std::span<const std::byte> bytes) -> Result<void>;

} // namespace duct::editor
