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

/// Persistent document identity derived from a stable source (AssetId or
/// project-relative source path), not from a randomly-generated runtime GUID.
///
/// Full definition (including core::AssetId member and operator==) is supplied
/// by PR 6c.  This placeholder exists so that IEditorCommandContext and
/// IEditorDocument can be forward-declared / defined today without pulling in
/// the full document-identity contract.
struct EditorDocumentId;

} // namespace duct::editor_framework
