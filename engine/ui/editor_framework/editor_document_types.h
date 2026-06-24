#pragma once

#include <cstdint>

namespace duct::editor_framework {

/// Document types that the editor platform can host.
///
/// Each type owns its command boundary: a SceneDocument mutation is applied
/// through SceneCommandContext, a MaterialDocument through its own context, etc.
enum class EditorDocumentType {
    Scene,
    Material,
    Blueprint,
    Prefab,
    Animation,
    Graph,
    Timeline,
};

} // namespace duct::editor_framework
