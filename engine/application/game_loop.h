#pragma once

#include "engine/core/error/result.h"

namespace duct {
namespace app {

class Application;

/// Game loop driver. Called from Application::Run().
/// Separated into its own unit for testability and clarity.
namespace game_loop {

/// Execute the main loop until quit is requested.
/// Takes the Application's Impl reference directly.
/// Returns Ok on clean exit, Err on unrecoverable failure.
auto Run(Application& app) -> Result<void>;

} // namespace game_loop
} // namespace app
} // namespace duct
