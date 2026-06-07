#pragma once

#include "engine/core/identity/typed_guid.h"

namespace duct::core {

// SceneEntityId is the stable, persistent identity of an entity within a scene
// asset. It survives loads, editor sessions, and saves, and is the only entity
// identity allowed to cross the disk/editor boundary (scene files, prefab
// overrides, save deltas, cross-entity references). It is distinct from the
// runtime `duct::ecs::EntityHandle`, which is valid only within one loaded
// World lifetime and must never be serialized as persistent identity.
//
// A random v4 GUID is correct here because it is persisted once and reused
// thereafter (Wave 2 / S2 identity allowlist), not derived from path, content,
// or record order. SceneEntityId is a strong type and cannot be interchanged
// with AssetId, ArtifactId, or a raw Guid.
struct SceneEntityIdTag;
using SceneEntityId = TypedGuid<SceneEntityIdTag>;
using SceneEntityIdHash = TypedGuidHash<SceneEntityIdTag>;

[[nodiscard]] inline auto GenerateSceneEntityIdV4() -> SceneEntityId {
    return SceneEntityId(GenerateGuidV4());
}

} // namespace duct::core
