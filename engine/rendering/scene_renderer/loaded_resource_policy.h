#pragma once

#include "engine/core/error/error_code.h"

namespace duct::scene_renderer {

// Classify resource-resolution failures: ResourceNotFound / ResourceNotLoaded means
// the resource is registered but not yet ready — skip the entity, not an error.
// All other codes (unregistered asset, ResourceTypeMismatch, data corruption, etc.)
// are hard failures that must be surfaced.
// Mirrors the private helper that was in scene_renderer.cpp; shared here so
// CullingSystem and SceneRenderer stay in sync on the classification rules.
[[nodiscard]] inline auto IsOptionalResourceMissing(duct::ErrorCode code) noexcept -> bool {
    return code == duct::ErrorCode::ResourceNotFound ||
           code == duct::ErrorCode::ResourceNotLoaded;
}

} // namespace duct::scene_renderer
