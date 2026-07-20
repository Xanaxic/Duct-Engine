#pragma once

#include "engine/core/error/result.h"

#include <Windows.h>

#include <filesystem>
#include <memory>
#include <string_view>

namespace duct::startup_handoff_probe {

class Win32SplashWindow final {
  public:
    static auto Create(const std::filesystem::path& backgroundPath, std::wstring_view status)
        -> Result<Win32SplashWindow>;

    Win32SplashWindow(Win32SplashWindow&&) noexcept;
    auto operator=(Win32SplashWindow&&) noexcept -> Win32SplashWindow&;
    ~Win32SplashWindow();

    Win32SplashWindow(const Win32SplashWindow&) = delete;
    auto operator=(const Win32SplashWindow&) -> Win32SplashWindow& = delete;

    [[nodiscard]] auto UpdateStatus(std::wstring_view status) -> Result<void>;
    [[nodiscard]] auto Close() -> Result<void>;
    [[nodiscard]] auto NativeHandle() const noexcept -> HWND;
    [[nodiscard]] auto WasClosedByUser() const noexcept -> bool;

  private:
    struct State;
    explicit Win32SplashWindow(std::unique_ptr<State> state);

    std::unique_ptr<State> state_;
};

} // namespace duct::startup_handoff_probe
