#pragma once

#include "engine/rendering/rhi/rhi_gpu_diagnostics.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string_view>

namespace duct::app::memory_sampling {

class SamplerTestAccess;

// Bounded, opt-in memory-observation output for the running product. The sampler is disabled by
// default and only turns on when DUCT_MEMORY_SAMPLING is "1" or "true" at process start; the
// output directory defaults to <CWD>/build/verification/memory-observation and can be overridden
// with DUCT_MEMORY_SAMPLING_DIR. There is no runtime switch: a sampler reads its configuration
// once and never changes it.
//
// Samples are plain value copies. Owners fill the reading groups they own on their legal thread
// and hand the copy to Submit; the sampler never holds or borrows an observed object. A reading
// that an owner cannot provide (owner absent, locking, device lost, not wired yet) stays empty and
// is recorded as unavailable instead of a fake zero, so an unmeasured field is never read as a
// real measurement.

// One reading from one source field. Empty means the owner could not provide it at this sample.
template <typename T> using Reading = std::optional<T>;

// Ledger fields describe runtime records, not OS allocation totals. Local budget, usage, headroom
// and pressure come from the same cached OS revision used for the product's eviction decisions.
struct GpuLedgerReadings {
    Reading<std::uint32_t> allocationCount;
    Reading<std::uint32_t> allocationLive;
    Reading<std::uint32_t> allocationRetiring;
    Reading<std::uint64_t> allocationLiveBytes;
    Reading<std::uint32_t> committedMirrorCount;
    Reading<std::uint64_t> committedMirrorBytes;
    Reading<std::uint32_t> descriptorLive;
    Reading<std::uint32_t> descriptorRetired;
    Reading<std::uint32_t> bindlessLive;
    Reading<std::uint32_t> bindlessRetired;
    Reading<std::uint32_t> uploadTicketCount;
    Reading<std::uint32_t> readbackTicketCount;
    Reading<std::uint32_t> stagingRecordCount;
    Reading<std::uint32_t> stagingRecordCapacity;
    Reading<std::uint64_t> stagingInFlightBytes;
    Reading<std::uint64_t> stagingRingCapacityBytes;
    Reading<std::uint64_t> readbackQueueInFlightBytes;
    Reading<rhi::GpuMemoryPressureLevel> pressureLevel;
    Reading<std::uint64_t> localBudgetBytes;
    Reading<std::uint64_t> localUsageBytes;
    Reading<std::uint64_t> localHeadroomBytes;
    Reading<std::uint64_t> budgetRevision;
};

// Process allocator totals. No owner reports these yet, so they stay unavailable rather than
// fabricated as zero.
struct AllocatorReadings {
    Reading<std::uint64_t> currentBytes;
    Reading<std::uint64_t> peakBytes;
    Reading<std::uint32_t> liveAllocationCount;
};

// Editor command stack counts: history entries, undo/redo entries, and redo entries staged by an
// in-progress merge gesture.
struct CommandStackReadings {
    Reading<std::uint32_t> historyEntries;
    Reading<std::uint32_t> undoEntries;
    Reading<std::uint32_t> redoEntries;
    Reading<std::uint32_t> mergeStagedRedoEntries;
};

// Resource registry summary: loaded records, slots, and the sum of loaded-record reference counts
// (pairing observation only; it does not replace a real refcount).
struct ResourceRegistryReadings {
    Reading<std::uint32_t> loadedRecords;
    Reading<std::uint32_t> slotCount;
    Reading<std::uint64_t> referenceCountSum;
};

// Render residency totals. Filled from the pipeline diagnostics read once residency exposes them.
struct ResidencyReadings {
    Reading<std::uint32_t> residentMeshCount;
    Reading<std::uint32_t> residentTextureCount;
    Reading<std::uint32_t> residentMaterialCount;
    Reading<std::uint32_t> residentEnvironmentCount;
    Reading<std::uint64_t> residentBytes;
    Reading<std::uint64_t> uploadBytes;
    Reading<std::uint32_t> failedRequests;
    Reading<std::uint32_t> deviceLostInvalidationCount;
    // Cumulative residency evictions and reclaimed bytes, same counters and units as the
    // residency owner's Metrics.
    Reading<std::uint64_t> evictionsPerformed;
    Reading<std::uint64_t> evictedBytes;
};

// FrameLifecycle diagnostic accounting: retained entries and entries rejected after the bounded
// list filled up. Filled from the render path's lifecycle owner; the diagnostic list itself is
// never copied into a sample.
struct DiagnosticsReadings {
    Reading<std::uint32_t> entryCount;
    Reading<std::uint32_t> droppedCount;
};

// JobSystem slot accounting: allocated slots (high-water mark, reused until shutdown), reusable
// free slots, and in-use slots whose recorded failure Wait() has not consumed yet.
struct JobsReadings {
    Reading<std::uint32_t> slotCount;
    Reading<std::uint32_t> freeSlotCount;
    Reading<std::uint32_t> failedSlotCount;
};

struct TransientReadings {
    Reading<std::uint64_t> sampleRevision;
    Reading<std::uint64_t> growthBudgetBytes;
    Reading<std::uint64_t> requiredBackingBytes;
    Reading<std::uint64_t> reusedBackingBytes;
    Reading<std::uint64_t> newBackingBytes;
    Reading<std::uint64_t> trimmedCachedBytes;
    Reading<std::uint64_t> logicalRequirementBytes;
    Reading<std::uint64_t> plannedBlockBytes;
    Reading<std::uint64_t> occupiedUnionBytes;
    Reading<std::uint64_t> freshBlockBytes;
    Reading<std::uint64_t> reusedBlockBytes;
    Reading<std::uint64_t> retiringBlockBytes;
    Reading<std::uint64_t> timeReusedBytes;
    Reading<std::uint64_t> blockHoleBytes;
    Reading<std::uint64_t> plannedBlockCount;
    Reading<std::uint64_t> placedCount;
    Reading<std::uint64_t> aliasHandoffCount;
    Reading<std::uint64_t> planCacheHitCount;
    Reading<std::uint64_t> planRebuildCount;
    Reading<std::uint64_t> nativeRequirementQueryCount;
    Reading<double> netOccupancyRatio;
    Reading<double> netSavingsRatio;
};

struct Sample {
    // Process metadata is stamped by the sampler on Submit, so every stored sample carries the
    // same clock and identity basis as the external process monitor.
    std::uint64_t wallClockMsUtc = 0;
    std::uint32_t pid = 0;
    bool samplingEnabled = false;

    Reading<bool> deviceLost;
    GpuLedgerReadings gpu;
    AllocatorReadings allocator;
    CommandStackReadings commandStack;
    ResourceRegistryReadings resourceRegistry;
    ResidencyReadings residency;
    TransientReadings transient;
    DiagnosticsReadings diagnostics;
    JobsReadings jobs;
};

// Fixed output bounds: at most 600 compact samples buffered in memory, at most two rotating
// sample segments of 8 MiB each, plus one small scenario summary.
inline constexpr std::size_t kSampleRingCapacity = 600;
inline constexpr std::uint64_t kOutputSegmentByteLimit = 8u * 1024u * 1024u;
inline constexpr const char* kSampleSegmentPrefix = "samples.";
inline constexpr const char* kSummaryFileName = "summary.json";

class Sampler {
  public:
    struct Config {
        bool enabled = false;
        std::filesystem::path outputDirectory{"build/verification/memory-observation"};
    };

    // Reads DUCT_MEMORY_SAMPLING and DUCT_MEMORY_SAMPLING_DIR once. Never fails: an unwritable
    // output directory leaves the sampler enabled and counts every dropped sample.
    [[nodiscard]] static auto FromEnvironment() -> Sampler;
    [[nodiscard]] static auto Create(const Config& config) -> Sampler;

    Sampler(Sampler&&) noexcept;
    auto operator=(Sampler&&) noexcept -> Sampler&;
    ~Sampler();

    Sampler(const Sampler&) = delete;
    auto operator=(const Sampler&) -> Sampler& = delete;

    [[nodiscard]] auto Enabled() const noexcept -> bool;

    // Stores one sample. Process metadata (wall-clock UTC milliseconds, PID, enabled state) is
    // stamped by the sampler; callers fill the reading fields they own. Owner-thread only,
    // noexcept, with no file I/O or wait for the writer; no-op when disabled.
    void Submit(const Sample& sample) noexcept;

    // Owner-thread observations. Completion advances asynchronously; buffered includes a batch
    // being written. At quiescence, submitted = flushed + dropped + buffered.
    [[nodiscard]] auto SubmittedSampleCount() const noexcept -> std::uint64_t;
    [[nodiscard]] auto FlushedSampleCount() const noexcept -> std::uint64_t;
    [[nodiscard]] auto DroppedSampleCount() const noexcept -> std::uint64_t;
    [[nodiscard]] auto BufferedSampleCount() const noexcept -> std::uint64_t;

  private:
    friend class SamplerTestAccess;
    struct Impl;

    explicit Sampler(std::unique_ptr<Impl> impl) noexcept;
    Sampler(const Config& config, std::function<void()> beforeWrite);
    void WaitForWrites() const;

    std::unique_ptr<Impl> impl_;
};

} // namespace duct::app::memory_sampling
