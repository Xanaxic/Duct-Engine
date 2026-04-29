#pragma once

#include "engine/core/error/result.h"

#include <cstdint>
#include <memory>
#include <utility>

namespace duct {
namespace platform {

class Platform;

class Window {
public:
    Window() noexcept;
    Window(Window&& other) noexcept;
    auto operator=(Window&& other) noexcept -> Window&;
    ~Window();

    Window(const Window&) = delete;
    auto operator=(const Window&) -> Window& = delete;

    auto GetLogicalSize() const -> Result<std::pair<std::uint32_t, std::uint32_t>>;
    auto GetFramebufferSize() const -> Result<std::pair<std::uint32_t, std::uint32_t>>;
    bool IsMinimized() const noexcept;

    // Return the native window handle (SDL_Window*) for Vulkan surface creation.
    // This is an opaque pointer — cast to SDL_Window* when using SDL3.
    [[nodiscard]] auto GetNativeHandle() const -> Result<void*>;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;

    friend class Platform;
    explicit Window(std::unique_ptr<Impl> impl);
};

} // namespace platform
} // namespace duct
