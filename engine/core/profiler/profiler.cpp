#include "engine/core/profiler/profiler.h"

#include "engine/core/error/assert.h"

#include <array>
#include <limits>
#include <mutex>
#include <new>
#include <vector>

namespace duct::profiler {

namespace {
thread_local std::uint32_t threadIndex = std::numeric_limits<std::uint32_t>::max();
thread_local Scope* parentScope = nullptr;
} // namespace

struct Recorder::Impl {
    struct Buffer {
        std::array<ScopeRecord, kScopesPerThread> records{};
        std::size_t count = 0;
        std::uint64_t dropped = 0;
    };
    struct Thread {
        std::array<Buffer, 2> buffers;
        std::mutex boundary;
    };
    // Hold all publication slots while taking the common cutoff and rotating borrowed buffers.
    struct FrameBoundary {
        std::span<Thread> threads;
        explicit FrameBoundary(std::span<Thread> value) : threads(value) {
            for (auto& thread : threads)
                thread.boundary.lock();
        }
        ~FrameBoundary() {
            for (auto& thread : threads)
                thread.boundary.unlock();
        }
    };
    Impl(Clock sampleClock, std::uint32_t count)
        : clock(sampleClock), threads(count), views(count) {}
    Clock clock;
    std::vector<Thread> threads;
    std::vector<ThreadScopes> views;
    std::atomic<std::uint64_t> generation{0};
    std::size_t writing = 0;
    bool requested = false, enabled = false, published = false;
};

void RegisterThread(std::uint32_t index) noexcept {
    threadIndex = index;
}
void UnregisterThread() noexcept {
    DUCT_ASSERT(parentScope == nullptr, "Instrumented work must finish before thread exit");
    threadIndex = std::numeric_limits<std::uint32_t>::max();
}

auto Recorder::Create(Clock clock, std::uint32_t threadCount) -> Result<std::unique_ptr<Recorder>> {
    DUCT_ASSERT(clock && threadCount > 0, "Recorder requires a clock and registered threads");
    try {
        return Result<std::unique_ptr<Recorder>>::Ok(
            std::unique_ptr<Recorder>(new Recorder(std::make_unique<Impl>(clock, threadCount))));
    } catch (const std::bad_alloc&) {
        return Result<std::unique_ptr<Recorder>>::Err(
            ErrorCode::OutOfMemory, "CPU scope buffer allocation failed", ErrorSubsystem::Core);
    }
}
Recorder::Recorder(std::unique_ptr<Impl> impl) noexcept : impl_(std::move(impl)) {}
Recorder::~Recorder() {
    auto* expected = this;
    detail::recording.compare_exchange_strong(expected, nullptr, std::memory_order_acq_rel);
}
void Recorder::SetEnabled(bool enabled) noexcept {
    impl_->requested = enabled;
}
auto Recorder::BeginFrame(bool publishPrevious) noexcept -> std::uint64_t {
    auto& p = *impl_;
    if (!p.enabled && !p.requested)
        return p.clock();
    const Impl::FrameBoundary lock(p.threads);
    const auto now = p.clock();
    p.published = p.enabled && publishPrevious;
    if (p.published) {
        for (std::uint32_t i = 0; i < p.threads.size(); ++i) {
            const auto& completed = p.threads[i].buffers[p.writing];
            p.views[i] = {i, {completed.records.data(), completed.count}, completed.dropped};
        }
        p.writing = 1 - p.writing;
    }
    for (auto& thread : p.threads) {
        auto& next = thread.buffers[p.writing];
        next.count = 0;
        next.dropped = 0;
    }
    if (p.enabled != p.requested)
        p.generation.fetch_add(1, std::memory_order_relaxed);
    p.enabled = p.requested;
    if (!p.enabled)
        p.published = false;
    detail::recording.store(p.enabled ? this : nullptr, std::memory_order_release);
    return now;
}
auto Recorder::Latest() const noexcept -> std::optional<std::span<const ThreadScopes>> {
    if (!impl_->published)
        return std::nullopt;
    return std::span<const ThreadScopes>{impl_->views};
}
void Recorder::BeginScope(Scope& scope, const char* name, Owner owner) noexcept {
    auto& p = *impl_;
    if (threadIndex >= p.threads.size())
        return;
    scope.recorder_ = this;
    scope.thread_ = threadIndex;
    scope.generation_ = p.generation.load(std::memory_order_relaxed);
    scope.parent_ = parentScope;
    const bool nested = scope.parent_ && scope.parent_->recorder_ == this &&
                        scope.parent_->generation_ == scope.generation_;
    scope.record_ = {.beginNs = p.clock(),
                     .name = name,
                     .depth = nested ? scope.parent_->record_.depth + 1 : 0,
                     .owner = owner};
    parentScope = &scope;
}
void Recorder::EndScope(Scope& scope) noexcept {
    auto& p = *impl_;
    std::lock_guard lock(p.threads[scope.thread_].boundary);
    DUCT_ASSERT(parentScope == &scope, "CPU scopes must leave in nesting order");
    auto& record = scope.record_;
    record.endNs = p.clock();
    DUCT_ASSERT(record.endNs >= record.beginNs &&
                    record.directChildNs <= record.endNs - record.beginNs,
                "CPU scope clock and child durations must be monotonic");
    parentScope = scope.parent_;
    if (scope.parent_ && scope.parent_->recorder_ == this &&
        scope.parent_->generation_ == scope.generation_)
        scope.parent_->record_.directChildNs += record.endNs - record.beginNs;
    if (!p.enabled || scope.generation_ != p.generation.load(std::memory_order_relaxed))
        return;
    auto& buffer = p.threads[scope.thread_].buffers[p.writing];
    if (buffer.count == kScopesPerThread)
        ++buffer.dropped;
    else
        buffer.records[buffer.count++] = record;
}

#ifdef DUCT_ENABLE_PROFILING

static bool initialized = false;

Result<void> Init() {
    if (initialized) {
        return Result<void>::Ok();
    }
    // Tracy client initializes itself via global constructors when
    // TRACY_ENABLE is defined. No explicit init call is required,
    // but we track our own state for idempotency.
    initialized = true;
    return Result<void>::Ok();
}

void Shutdown() {
    if (!initialized) {
        return;
    }
    // Tracy shuts down via its own static destruction. We only
    // reset our tracking flag so the profiler can be re-initialized
    // if needed (e.g. in test scenarios).
    initialized = false;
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

} // namespace duct::profiler
