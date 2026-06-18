#pragma once

#include "engine/core/error/result.h"
#include "engine/platform/window.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>

#ifdef GetMessage
#undef GetMessage
#endif

namespace duct::rhi::d3d12 {

[[nodiscard]] auto GetWin32Hwnd(const platform::Window& window) -> Result<HWND>;

} // namespace duct::rhi::d3d12
