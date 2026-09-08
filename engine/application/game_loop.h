#pragma once

#include "engine/core/error/result.h"

namespace duct::app {

class Application;

/// Game loop driver. Called from Application::Run().
namespace game_loop {

/// Execute the main loop until quit is requested.
/// Returns Ok on clean exit, Err on unrecoverable failure.
auto Run(Application& app) -> Result<void>;

} // namespace game_loop
} // namespace duct::app
