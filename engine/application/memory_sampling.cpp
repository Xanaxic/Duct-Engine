#include "engine/application/memory_sampling.h"

#include "engine/core/log/log.h"

#include <array>
#include <atomic>
#include <bitset>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <system_error>
#include <thread>
#include <type_traits>
#include <utility>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <unistd.h>
#endif

namespace duct::app::memory_sampling {

namespace {

constexpr log::Category kLogCategory{"MemorySampling"};
constexpr std::uint32_t kOutputSegmentCount = 2;

[[nodiscard]] auto NowUtcMilliseconds() noexcept -> std::uint64_t {
    const auto elapsed = std::chrono::system_clock::now().time_since_epoch();
    return static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count());
}

[[nodiscard]] auto CurrentProcessId() noexcept -> std::uint32_t {
#if defined(_WIN32)
    return static_cast<std::uint32_t>(GetCurrentProcessId());
#else
    return static_cast<std::uint32_t>(getpid());
#endif
}

// Read a variable's text value. MSVC reads through the CRT's non-deprecated duplicate functions so
// the build stays clean under warnings-as-errors.
[[nodiscard]] auto EnvValue(const char* name) -> std::optional<std::string> {
#if defined(_MSC_VER) && defined(_WIN32)
    char* buffer = nullptr;
    std::size_t size = 0;
    if (_dupenv_s(&buffer, &size, name) != 0 || buffer == nullptr) {
        return std::nullopt;
    }
    std::optional<std::string> result;
    if (buffer[0] != '\0') {
        result = std::string{buffer};
    }
    std::free(buffer);
    return result;
#else
    const char* value = std::getenv(name);
    if (value == nullptr || value[0] == '\0') {
        return std::nullopt;
    }
    return std::string{value};
#endif
}

// Read a directory override as a path. Windows reads wide text so a non-ASCII output directory
// survives the process code page.
[[nodiscard]] auto EnvPath(const char* name) -> std::optional<std::filesystem::path> {
#if defined(_MSC_VER) && defined(_WIN32)
    const std::wstring wideName(name, name + std::strlen(name));
    wchar_t* buffer = nullptr;
    std::size_t size = 0;
    if (_wdupenv_s(&buffer, &size, wideName.c_str()) != 0 || buffer == nullptr) {
        return std::nullopt;
    }
    std::optional<std::filesystem::path> result;
    if (buffer[0] != L'\0') {
        result = std::filesystem::path{buffer};
    }
    std::free(buffer);
    return result;
#else
    const char* value = std::getenv(name);
    if (value == nullptr || value[0] == '\0') {
        return std::nullopt;
    }
    return std::filesystem::path{value};
#endif
}

[[nodiscard]] auto SamplingRequested(const std::optional<std::string>& value) -> bool {
    return value == "1" || value == "true";
}

// Walks every reading field of a sample in stable output order. The JSONL writer, the
// availability accumulator, and the summary's unavailable-field list all use this one walk, so
// adding a reading is one struct field plus one visit line.
template <typename Visitor> constexpr void VisitReadings(const Sample& sample, Visitor&& visitor) {
    std::size_t index = 0;
    const auto visit = [&](const char* name, const auto& reading) {
        visitor(index, name, reading);
        ++index;
    };

    visit("deviceLost", sample.deviceLost);
    visit("gpu.allocationCount", sample.gpu.allocationCount);
    visit("gpu.allocationLive", sample.gpu.allocationLive);
    visit("gpu.allocationRetiring", sample.gpu.allocationRetiring);
    visit("gpu.allocationLiveBytes", sample.gpu.allocationLiveBytes);
    visit("gpu.committedMirrorCount", sample.gpu.committedMirrorCount);
    visit("gpu.committedMirrorBytes", sample.gpu.committedMirrorBytes);
    visit("gpu.descriptorLive", sample.gpu.descriptorLive);
    visit("gpu.descriptorRetired", sample.gpu.descriptorRetired);
    visit("gpu.bindlessLive", sample.gpu.bindlessLive);
    visit("gpu.bindlessRetired", sample.gpu.bindlessRetired);
    visit("gpu.uploadTicketCount", sample.gpu.uploadTicketCount);
    visit("gpu.readbackTicketCount", sample.gpu.readbackTicketCount);
    visit("gpu.stagingRecordCount", sample.gpu.stagingRecordCount);
    visit("gpu.stagingRecordCapacity", sample.gpu.stagingRecordCapacity);
    visit("gpu.stagingInFlightBytes", sample.gpu.stagingInFlightBytes);
    visit("gpu.stagingRingCapacityBytes", sample.gpu.stagingRingCapacityBytes);
    visit("gpu.readbackQueueInFlightBytes", sample.gpu.readbackQueueInFlightBytes);
    visit("gpu.pressureLevel", sample.gpu.pressureLevel);
    visit("gpu.localBudgetBytes", sample.gpu.localBudgetBytes);
    visit("gpu.localUsageBytes", sample.gpu.localUsageBytes);
    visit("gpu.localHeadroomBytes", sample.gpu.localHeadroomBytes);
    visit("gpu.budgetRevision", sample.gpu.budgetRevision);
    visit("transient.sampleRevision", sample.transient.sampleRevision);
    visit("transient.growthBudgetBytes", sample.transient.growthBudgetBytes);
    visit("transient.requiredBackingBytes", sample.transient.requiredBackingBytes);
    visit("transient.reusedBackingBytes", sample.transient.reusedBackingBytes);
    visit("transient.newBackingBytes", sample.transient.newBackingBytes);
    visit("transient.trimmedCachedBytes", sample.transient.trimmedCachedBytes);
    visit("transient.logicalRequirementBytes", sample.transient.logicalRequirementBytes);
    visit("transient.plannedBlockBytes", sample.transient.plannedBlockBytes);
    visit("transient.occupiedUnionBytes", sample.transient.occupiedUnionBytes);
    visit("transient.freshBlockBytes", sample.transient.freshBlockBytes);
    visit("transient.reusedBlockBytes", sample.transient.reusedBlockBytes);
    visit("transient.retiringBlockBytes", sample.transient.retiringBlockBytes);
    visit("transient.timeReusedBytes", sample.transient.timeReusedBytes);
    visit("transient.blockHoleBytes", sample.transient.blockHoleBytes);
    visit("transient.plannedBlockCount", sample.transient.plannedBlockCount);
    visit("transient.placedCount", sample.transient.placedCount);
    visit("transient.aliasHandoffCount", sample.transient.aliasHandoffCount);
    visit("transient.planCacheHitCount", sample.transient.planCacheHitCount);
    visit("transient.planRebuildCount", sample.transient.planRebuildCount);
    visit("transient.nativeRequirementQueryCount", sample.transient.nativeRequirementQueryCount);
    visit("transient.netOccupancyRatio", sample.transient.netOccupancyRatio);
    visit("transient.netSavingsRatio", sample.transient.netSavingsRatio);
    visit("allocator.currentBytes", sample.allocator.currentBytes);
    visit("allocator.peakBytes", sample.allocator.peakBytes);
    visit("allocator.liveAllocationCount", sample.allocator.liveAllocationCount);
    visit("commandStack.historyEntries", sample.commandStack.historyEntries);
    visit("commandStack.undoEntries", sample.commandStack.undoEntries);
    visit("commandStack.redoEntries", sample.commandStack.redoEntries);
    visit("commandStack.mergeStagedRedoEntries", sample.commandStack.mergeStagedRedoEntries);
    visit("resourceRegistry.loadedRecords", sample.resourceRegistry.loadedRecords);
    visit("resourceRegistry.slotCount", sample.resourceRegistry.slotCount);
    visit("resourceRegistry.referenceCountSum", sample.resourceRegistry.referenceCountSum);
    visit("residency.residentMeshCount", sample.residency.residentMeshCount);
    visit("residency.residentTextureCount", sample.residency.residentTextureCount);
    visit("residency.residentMaterialCount", sample.residency.residentMaterialCount);
    visit("residency.residentEnvironmentCount", sample.residency.residentEnvironmentCount);
    visit("residency.residentBytes", sample.residency.residentBytes);
    visit("residency.uploadBytes", sample.residency.uploadBytes);
    visit("residency.failedRequests", sample.residency.failedRequests);
    visit("residency.deviceLostInvalidationCount", sample.residency.deviceLostInvalidationCount);
    visit("residency.evictionsPerformed", sample.residency.evictionsPerformed);
    visit("residency.evictedBytes", sample.residency.evictedBytes);
    visit("diagnostics.entryCount", sample.diagnostics.entryCount);
    visit("diagnostics.droppedCount", sample.diagnostics.droppedCount);
    visit("jobs.slotCount", sample.jobs.slotCount);
    visit("jobs.freeSlotCount", sample.jobs.freeSlotCount);
    visit("jobs.failedSlotCount", sample.jobs.failedSlotCount);
}

constexpr auto kReadingFieldCount = [] {
    std::size_t count = 0;
    VisitReadings(Sample{}, [&](std::size_t, const char*, const auto&) { ++count; });
    return count;
}();

template <typename T> void AppendScalar(std::string& out, const T& value) {
    if constexpr (std::is_same_v<T, bool>) {
        out += value ? "true" : "false";
    } else if constexpr (std::is_enum_v<T>) {
        out += std::to_string(static_cast<std::underlying_type_t<T>>(value));
    } else {
        out += std::to_string(value);
    }
}

void AppendSampleJson(std::string& out, const Sample& sample) {
    out += "{\"wallClockMsUtc\":";
    AppendScalar(out, sample.wallClockMsUtc);
    out += ",\"pid\":";
    AppendScalar(out, sample.pid);
    out += ",\"samplingEnabled\":";
    AppendScalar(out, sample.samplingEnabled);
    VisitReadings(sample, [&out](std::size_t, const char* name, const auto& reading) {
        out += ",\"";
        out += name;
        out += "\":";
        if (reading.has_value()) {
            AppendScalar(out, *reading);
        } else {
            out += "null";
        }
    });
    out += "}\n";
}

} // namespace

struct Sampler::Impl {
    explicit Impl(const Config& config, std::function<void()> beforeWrite = {})
        : enabled_(config.enabled), outputDirectory_(config.outputDirectory),
          startedUtcMs_(NowUtcMilliseconds()), beforeWrite_(std::move(beforeWrite)) {
        PrepareOutput();
        if (outputReady_) {
            try {
                writer_ = std::thread([this] { WriteLoop(); });
            } catch (const std::system_error& error) {
                DUCT_LOG_ERROR(kLogCategory, "Memory sampling writer could not start: %s",
                               error.what());
            }
        }
    }

    ~Impl() {
        stopping_.store(true, std::memory_order_release);
        wake_.fetch_add(1, std::memory_order_release);
        wake_.notify_one();
        if (writer_.joinable())
            writer_.join();
        WriteSummary();
    }

    void WriteLoop() noexcept {
        for (;;) {
            const auto wake = wake_.load(std::memory_order_acquire);
            // Observing stop must happen before reading the queue end, so the final Submit
            // published by the owner is visible before an empty queue can terminate the writer.
            const bool stopping = stopping_.load(std::memory_order_acquire);
            const auto begin = consumed_.load(std::memory_order_relaxed);
            const auto end = published_.load(std::memory_order_acquire);
            if (begin != end) {
                const auto count = end - begin;
                if (WriteBatch(begin, count))
                    flushedCount_.fetch_add(count, std::memory_order_relaxed);
                else
                    droppedCount_.fetch_add(count, std::memory_order_relaxed);
                // Keep every slot in this batch occupied until the write finishes. Submit never
                // overwrites samples the writer is reading, even when the filesystem stalls.
                consumed_.store(end, std::memory_order_release);
                consumed_.notify_all();
                continue;
            }
            if (stopping)
                return;
            wake_.wait(wake, std::memory_order_acquire);
        }
    }

    void WaitForWrites() const {
        const auto end = published_.load(std::memory_order_acquire);
        auto consumed = consumed_.load(std::memory_order_acquire);
        while (consumed != end) {
            consumed_.wait(consumed, std::memory_order_acquire);
            consumed = consumed_.load(std::memory_order_acquire);
        }
    }

    [[nodiscard]] auto SegmentPath(std::uint32_t segment) const -> std::filesystem::path {
        return outputDirectory_ /
               (std::string{kSampleSegmentPrefix} + std::to_string(segment) + ".jsonl");
    }

    // Opens one segment with truncation. Rotation overwrites the older segment, keeping the output
    // at two bounded files instead of growing a log.
    [[nodiscard]] auto OpenSegment(std::uint32_t segment) -> bool {
        std::error_code ec;
        std::filesystem::create_directories(outputDirectory_, ec);
        if (ec) {
            return false;
        }
        if (stream_.is_open()) {
            stream_.close();
        }
        stream_.clear();
        stream_.open(SegmentPath(segment), std::ios::binary | std::ios::trunc);
        if (!stream_.is_open()) {
            return false;
        }
        segment_ = segment;
        segmentBytes_ = 0;
        return true;
    }

    void PrepareOutput() {
        if (!enabled_) {
            return;
        }
        // Clear both segments so a new scenario never mixes with an earlier run's records.
        for (std::uint32_t segment = 0; segment < kOutputSegmentCount; ++segment) {
            std::error_code ec;
            std::filesystem::create_directories(outputDirectory_, ec);
            if (ec) {
                ReportOutputUnavailable();
                return;
            }
            std::ofstream truncate{SegmentPath(segment), std::ios::binary | std::ios::trunc};
            if (!truncate.is_open()) {
                ReportOutputUnavailable();
                return;
            }
        }
        if (!OpenSegment(0)) {
            ReportOutputUnavailable();
            return;
        }
        outputReady_ = true;
    }

    // One line at setup, never per dropped sample: a failing disk must not turn sampling into a
    // log storm or block the owner thread.
    void ReportOutputUnavailable() {
        DUCT_LOG_ERROR(kLogCategory,
                       "Memory sampling is enabled but its output directory is unavailable: %s; "
                       "samples are dropped and counted",
                       outputDirectory_.string().c_str());
    }

    // The sole writer serializes and rotates files. Failed batches are counted once and are
    // never retried from Submit or turned into a second unbounded queue.
    [[nodiscard]] auto WriteBatch(std::uint64_t begin, std::uint64_t count) noexcept -> bool {
        try {
            if (beforeWrite_)
                beforeWrite_();
            lineBuffer_.clear();
            for (std::uint64_t offset = 0; offset < count; ++offset)
                AppendSampleJson(lineBuffer_, pending_[(begin + offset) % kSampleRingCapacity]);
            if (lineBuffer_.size() > kOutputSegmentByteLimit)
                return false;
            if (segmentBytes_ + lineBuffer_.size() > kOutputSegmentByteLimit &&
                !OpenSegment((segment_ + 1) % kOutputSegmentCount))
                return false;
            stream_.write(lineBuffer_.data(), static_cast<std::streamsize>(lineBuffer_.size()));
            stream_.flush();
            if (!stream_)
                return false;
            segmentBytes_ += lineBuffer_.size();
            return true;
        } catch (...) {
            return false;
        }
    }

    void Submit(const Sample& sample) noexcept {
        if (!enabled_)
            return;
        ++submittedCount_;
        VisitReadings(sample, [this](std::size_t index, const char*, const auto& reading) {
            if (reading.has_value())
                availableFields_.set(index);
        });
        if (!writer_.joinable() ||
            writeIndex_ - consumed_.load(std::memory_order_acquire) == kSampleRingCapacity) {
            droppedCount_.fetch_add(1, std::memory_order_relaxed);
            return;
        }
        auto& stamped = pending_[writeIndex_ % kSampleRingCapacity];
        stamped = sample;
        stamped.wallClockMsUtc = NowUtcMilliseconds();
        stamped.pid = CurrentProcessId();
        stamped.samplingEnabled = true;
        published_.store(++writeIndex_, std::memory_order_release);
        wake_.fetch_add(1, std::memory_order_release);
        wake_.notify_one();
    }

    // Scenario summary: when the scenario started and ended, its process identity, the sample
    // accounting, and every field this run never managed to measure.
    void WriteSummary() noexcept {
        if (!enabled_ || !outputReady_) {
            return;
        }
        try {
            std::string summary;
            summary += "{\"startedUtcMs\":";
            summary += std::to_string(startedUtcMs_);
            summary += ",\"endedUtcMs\":";
            summary += std::to_string(NowUtcMilliseconds());
            summary += ",\"pid\":";
            summary += std::to_string(CurrentProcessId());
            summary += ",\"enabled\":true,\"submittedSamples\":";
            summary += std::to_string(submittedCount_);
            summary += ",\"flushedSamples\":";
            summary += std::to_string(flushedCount_.load());
            summary += ",\"droppedSamples\":";
            summary += std::to_string(droppedCount_.load());
            summary += ",\"unavailableFields\":[";
            bool first = true;
            const Sample fieldNames{};
            VisitReadings(fieldNames, [&](std::size_t index, const char* name, const auto&) {
                if (availableFields_.test(index)) {
                    return;
                }
                if (!first) {
                    summary += ',';
                }
                first = false;
                summary += '"';
                summary += name;
                summary += '"';
            });
            summary += "]}\n";

            std::ofstream out{outputDirectory_ / kSummaryFileName,
                              std::ios::binary | std::ios::trunc};
            if (out.is_open()) {
                out.write(summary.data(), static_cast<std::streamsize>(summary.size()));
            }
        } catch (...) {
            // The summary is best effort; sample accounting was already counted.
        }
    }

    bool enabled_ = false;
    std::filesystem::path outputDirectory_{};
    std::ofstream stream_{};
    std::uint32_t segment_ = 0;
    std::uint64_t segmentBytes_ = 0;
    bool outputReady_ = false;

    std::array<Sample, kSampleRingCapacity> pending_{};
    std::uint64_t writeIndex_ = 0;
    std::atomic<std::uint64_t> published_{0};
    std::atomic<std::uint64_t> consumed_{0};
    std::atomic<std::uint64_t> wake_{0};
    std::atomic<bool> stopping_{false};

    std::uint64_t startedUtcMs_ = 0;
    std::uint64_t submittedCount_ = 0;
    std::atomic<std::uint64_t> flushedCount_{0};
    std::atomic<std::uint64_t> droppedCount_{0};
    std::bitset<kReadingFieldCount> availableFields_{};
    std::string lineBuffer_{};
    std::function<void()> beforeWrite_{};
    std::thread writer_{};
};

Sampler::Sampler(std::unique_ptr<Impl> impl) noexcept : impl_(std::move(impl)) {}

Sampler::Sampler(const Config& config, std::function<void()> beforeWrite)
    : impl_(std::make_unique<Impl>(config, std::move(beforeWrite))) {}

void Sampler::WaitForWrites() const {
    if (impl_)
        impl_->WaitForWrites();
}

Sampler::Sampler(Sampler&&) noexcept = default;

auto Sampler::operator=(Sampler&&) noexcept -> Sampler& = default;

Sampler::~Sampler() = default;

auto Sampler::Create(const Config& config) -> Sampler {
    return Sampler{std::make_unique<Impl>(config)};
}

auto Sampler::FromEnvironment() -> Sampler {
    Config config;
    config.enabled = SamplingRequested(EnvValue("DUCT_MEMORY_SAMPLING"));
    if (auto directory = EnvPath("DUCT_MEMORY_SAMPLING_DIR"); directory.has_value()) {
        config.outputDirectory = std::move(*directory);
    }
    return Create(config);
}

auto Sampler::Enabled() const noexcept -> bool {
    return impl_ != nullptr && impl_->enabled_;
}

void Sampler::Submit(const Sample& sample) noexcept {
    if (impl_ != nullptr) {
        impl_->Submit(sample);
    }
}

auto Sampler::SubmittedSampleCount() const noexcept -> std::uint64_t {
    return impl_ != nullptr ? impl_->submittedCount_ : 0;
}

auto Sampler::FlushedSampleCount() const noexcept -> std::uint64_t {
    return impl_ != nullptr ? impl_->flushedCount_.load(std::memory_order_relaxed) : 0;
}

auto Sampler::DroppedSampleCount() const noexcept -> std::uint64_t {
    return impl_ != nullptr ? impl_->droppedCount_.load(std::memory_order_relaxed) : 0;
}

auto Sampler::BufferedSampleCount() const noexcept -> std::uint64_t {
    return SubmittedSampleCount() - FlushedSampleCount() - DroppedSampleCount();
}

} // namespace duct::app::memory_sampling
