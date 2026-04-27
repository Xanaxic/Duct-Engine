#include "engine/core/profiler/profiler.h"

#if defined(DUCT_ENABLE_PROFILING) && defined(FrameMark)
    #undef FrameMark
#endif

namespace duct {
namespace profiler {

#ifdef DUCT_ENABLE_PROFILING

static bool initialized_ = false;

Result<void> Init() {
    if (initialized_) {
        return Result<void>::Ok();
    }
    // Tracy client initializes itself via global constructors when
    // TRACY_ENABLE is defined. No explicit init call is required,
    // but we track our own state for idempotency.
    initialized_ = true;
    return Result<void>::Ok();
}

void Shutdown() {
    if (!initialized_) {
        return;
    }
    // Tracy shuts down via its own static destruction. We only
    // reset our tracking flag so the profiler can be re-initialized
    // if needed (e.g. in test scenarios).
    initialized_ = false;
}

void FrameMark() {
    tracy::Profiler::SendFrameMark(nullptr);
}

bool IsEnabled() noexcept {
    return true;
}

#else // !DUCT_ENABLE_PROFILING

Result<void> Init() {
    return Result<void>::Ok();
}

void Shutdown() {}

void FrameMark() {}

bool IsEnabled() noexcept {
    return false;
}

#endif // DUCT_ENABLE_PROFILING

} // namespace profiler
} // namespace duct
