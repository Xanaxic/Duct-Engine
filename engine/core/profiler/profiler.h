#pragma once

#include "engine/core/error/result.h"
#include "engine/core/profiler/profile_owner.h"

#include <atomic>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>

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

// A 72-face Bake frame completes at least four main-thread scopes per face, plus jobs and UI.
inline constexpr std::size_t kScopesPerThread = 1024;

struct ScopeRecord {
    std::uint64_t beginNs = 0, endNs = 0, directChildNs = 0;
    const char* name = nullptr; // String literal; process lifetime.
    std::uint32_t depth = 0;
    Owner owner = Owner::Scene;
    [[nodiscard]] auto SelfNs() const noexcept -> std::uint64_t {
        return endNs - beginNs - directChildNs;
    }
};

struct ThreadScopes {
    // enki index: 0 is Main; index n > 0 is Worker n-1.
    std::uint32_t thread = 0;
    std::span<const ScopeRecord> scopes;
    std::uint64_t dropped = 0;
};

class Scope;
class Recorder;
namespace detail {
inline std::atomic<Recorder*> recording{nullptr};
}

[[nodiscard]] inline auto IsRecording() noexcept -> bool {
    return detail::recording.load(std::memory_order_acquire) != nullptr;
}

// Registration happens on the actual thread, before it executes instrumented work.
void RegisterThread(std::uint32_t index) noexcept;
void UnregisterThread() noexcept;

// Application owns this recorder, and drains its job workers before destruction.
class Recorder {
  public:
    using Clock = auto (*)() noexcept -> std::uint64_t;
    [[nodiscard]] static auto Create(Clock clock, std::uint32_t threadCount)
        -> Result<std::unique_ptr<Recorder>>;
    ~Recorder();
    Recorder(const Recorder&) = delete;
    auto operator=(const Recorder&) -> Recorder& = delete;
    void SetEnabled(bool enabled) noexcept;
    // The only frame cut. The returned clock point is also FrameTiming.startNs.
    [[nodiscard]] auto BeginFrame(bool publishPrevious) noexcept -> std::uint64_t;
    // Borrow valid until BeginFrame. No engine history or allocation during query.
    [[nodiscard]] auto Latest() const noexcept -> std::optional<std::span<const ThreadScopes>>;

  private:
    struct Impl;
    explicit Recorder(std::unique_ptr<Impl> impl) noexcept;
    void BeginScope(Scope& scope, const char* name, Owner owner) noexcept;
    void EndScope(Scope& scope) noexcept;
    std::unique_ptr<Impl> impl_;
    friend class Scope;
};

class Scope {
  public:
    Scope(const char* name, Owner owner) noexcept {
        if (auto* recorder = detail::recording.load(std::memory_order_acquire))
            recorder->BeginScope(*this, name, owner);
    }
    ~Scope() {
        if (recorder_)
            recorder_->EndScope(*this);
    }
    Scope(const Scope&) = delete;
    auto operator=(const Scope&) -> Scope& = delete;

  private:
    Recorder* recorder_ = nullptr;
    Scope* parent_ = nullptr;
    ScopeRecord record_;
    std::uint32_t thread_ = 0;
    std::uint64_t generation_ = 0;
    friend class Recorder;
};

} // namespace duct::profiler

#ifdef DUCT_ENABLE_PROFILING
#include <tracy/Tracy.hpp>
// Keep Tracy's macro from replacing the public profiler function at call sites.
#undef FrameMark

#define DUCT_PROFILE_SCOPE(name, owner)                                                            \
    ::duct::profiler::Scope DUCT_PROFILE_JOIN(ductProfileScope_, __LINE__)(name, owner);           \
    ZoneScopedN(name)
#define DUCT_PROFILE_FUNCTION() ZoneScoped
#define DUCT_PROFILE_FRAME() ::duct::profiler::FrameMark()
#else
#define DUCT_PROFILE_SCOPE(name, owner)                                                            \
    ::duct::profiler::Scope DUCT_PROFILE_JOIN(ductProfileScope_, __LINE__)(name, owner)
#define DUCT_PROFILE_FUNCTION() ((void)0)
#define DUCT_PROFILE_FRAME() ((void)0)
#endif

#define DUCT_PROFILE_JOIN_IMPL(a, b) a##b
#define DUCT_PROFILE_JOIN(a, b) DUCT_PROFILE_JOIN_IMPL(a, b)
