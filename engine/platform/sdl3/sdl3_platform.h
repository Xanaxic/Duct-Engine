#pragma once

// SDL3 platform backend — implementation detail of duct::platform.
// This header is internal; public API consumers should use platform.h only.

namespace duct {
namespace platform {
namespace sdl3 {

[[nodiscard]] inline const char* Name() noexcept {
    return "SDL3";
}

} // namespace sdl3
} // namespace platform
} // namespace duct
