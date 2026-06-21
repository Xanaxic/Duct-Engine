#pragma once

// engine/application/create_render_path.h
//
// Exposes the built-in render-path factory function and the factory dispatch
// function for testing purposes.
//
// This header is intentionally NOT under engine/application/internal/ so that
// unit tests can include it without violating the "internal headers are
// owner-only" boundary rule.
//
// Non-application production code must NOT call CreateRenderPath or
// ResolveRenderPath directly. Application owns this dispatch path; tests may
// include this header.

#include "engine/application/application.h"
#include "engine/application/engine_context.h"
#include "engine/application/render_path.h"
#include "engine/core/error/result.h"

#include <memory>
#include <string>
#include <string_view>

namespace duct::app {

/// Built-in config-driven render-path factory.
///
///   "clear"         → Ok(nullptr)       explicit clear-only path
///   "triangle"      → Ok(ptr)
///   "textured_quad" → Ok(ptr)
///   "scene"         → Ok(ptr)
///   <unknown>       → Err(InvalidData)  no silent fallback
///
/// Context pointer fields may be null for modes that do not create a render
/// path object ("clear") or that return an error ("unknown").
[[nodiscard]] auto CreateRenderPath(std::string_view mode, EngineContext& context,
                                    const std::string& shaderDir)
    -> Result<std::unique_ptr<IRenderPath>>;

/// Resource policy for built-in render modes.
///
/// This mirrors CreateRenderPath's mode table but answers only whether the mode
/// needs Application to mount /engine and register engine-owned built-in assets
/// before render-path creation.
[[nodiscard]] auto BuiltInRenderPathRequiresEngineResources(std::string_view mode)
    -> Result<bool>;

/// Factory dispatch — the decision logic extracted from Application::Create.
///
/// Encapsulates the two-branch dispatch:
///   - If factory is non-empty: invoke it; Ok(nullptr) from the factory is
///     treated as an explicit configuration error (InvalidData), not a
///     silent clear-only fallback.
///   - If factory is empty: delegate to CreateRenderPath(builtinMode, ctx,
///     shaderDir).
///
/// This function is the single source of truth for the factory dispatch
/// contract so that both Application::Create and unit tests exercise the
/// same code path.
[[nodiscard]] auto ResolveRenderPath(const RenderPathFactory& factory,
                                     std::string_view builtinMode, EngineContext& ctx,
                                     const std::string& shaderDir)
    -> Result<std::unique_ptr<IRenderPath>>;

} // namespace duct::app
