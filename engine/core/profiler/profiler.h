#pragma once

#include "engine/core/error/result.h"

namespace duct::profiler {

/// Initialize the profiler backend.
/// Safe to call multiple times - subsequent calls after the first are no-ops.
/// Returns Err if the backend fails to initialize.
[[nodiscard]] Result<void> Init();

/// Shut down the profiler backend.
/// Safe to call multiple times - subsequent calls after the first are no-ops.
void Shutdown();

/// Mark the end of a frame for the profiler timeline.
/// No-op when profiling is disabled at compile time.
void FrameMark();

/// Returns true if profiling is enabled at compile time.
/// When DUCT_ENABLE_PROFILING is not defined, always returns false.
[[nodiscard]] bool IsEnabled() noexcept;

} // namespace duct::profiler

#ifdef DUCT_ENABLE_PROFILING
#include <tracy/Tracy.hpp>
// Keep Tracy's macro from replacing the public profiler function at call sites.
#undef FrameMark

#define DUCT_PROFILE_SCOPE(name) ZoneScopedN(name)
#define DUCT_PROFILE_FUNCTION() ZoneScoped
#define DUCT_PROFILE_FRAME() ::duct::profiler::FrameMark()
#else
#define DUCT_PROFILE_SCOPE(name) ((void)0)
#define DUCT_PROFILE_FUNCTION() ((void)0)
#define DUCT_PROFILE_FRAME() ((void)0)
#endif
