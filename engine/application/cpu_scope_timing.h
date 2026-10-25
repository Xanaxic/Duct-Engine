#pragma once

#include "engine/core/profiler/profiler.h"

namespace duct::app {

// Application's latest completed RHI frame. Borrowed until the next loop boundary.
struct CpuScopeFrameTiming {
    std::uint64_t frameSerial = 0;
    std::span<const profiler::ThreadScopes> threads;
    std::uint32_t scopeLimit = profiler::kScopesPerThread;
};

} // namespace duct::app
