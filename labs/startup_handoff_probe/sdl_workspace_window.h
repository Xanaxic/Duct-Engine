#pragma once

#include "engine/core/error/result.h"

#include "probe_options.h"
#include "win32_probe_support.h"

#include <SDL3/SDL.h>

#include <Windows.h>

#include <chrono>
#include <cstdint>

namespace duct::startup_handoff_probe {

class SdlRuntime final {
  public:
    static auto Create() -> Result<SdlRuntime>;

    SdlRuntime(SdlRuntime&& other) noexcept;
    auto operator=(SdlRuntime&& other) noexcept -> SdlRuntime&;
    ~SdlRuntime();

    SdlRuntime(const SdlRuntime&) = delete;
    auto operator=(const SdlRuntime&) -> SdlRuntime& = delete;

    [[nodiscard]] auto ObserveFor(std::chrono::milliseconds duration) -> Result<void>;

  private:
    explicit SdlRuntime(bool initialized) noexcept;
    bool initialized_ = false;
};

class SdlWorkspaceWindow final {
  public:
    static auto Create(ProbeMode mode) -> Result<SdlWorkspaceWindow>;

    SdlWorkspaceWindow(SdlWorkspaceWindow&& other) noexcept;
    auto operator=(SdlWorkspaceWindow&& other) noexcept -> SdlWorkspaceWindow&;
    ~SdlWorkspaceWindow();

    SdlWorkspaceWindow(const SdlWorkspaceWindow&) = delete;
    auto operator=(const SdlWorkspaceWindow&) -> SdlWorkspaceWindow& = delete;

    [[nodiscard]] auto ShowNoActivate() -> Result<void>;
    [[nodiscard]] auto Activate() -> Result<void>;
    [[nodiscard]] auto LogicalExtent() const -> Result<PixelExtent>;
    [[nodiscard]] auto PixelExtentValue() const -> Result<PixelExtent>;
    [[nodiscard]] auto NativeHandle() const -> Result<HWND>;
    [[nodiscard]] bool IsHidden() const noexcept;

    [[nodiscard]] auto Get() const noexcept -> SDL_Window* { return window_; }

  private:
    explicit SdlWorkspaceWindow(SDL_Window* window) noexcept;
    SDL_Window* window_ = nullptr;
};

} // namespace duct::startup_handoff_probe
