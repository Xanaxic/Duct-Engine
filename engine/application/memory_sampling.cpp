#include "engine/application/memory_sampling.h"

#include "engine/core/log/log.h"

#include <array>
#include <bitset>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <system_error>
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
constexpr std::size_t kMaxReadingFieldCount = 64;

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
template <typename Visitor> void VisitReadings(const Sample& sample, Visitor&& visitor) {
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
    visit("residency.evictionRequests", sample.residency.evictionRequests);
    visit("residency.deviceLostInvalidationCount", sample.residency.deviceLostInvalidationCount);
    visit("residency.evictionsPerformed", sample.residency.evictionsPerformed);
    visit("residency.evictedBytes", sample.residency.evictedBytes);
    visit("diagnostics.entryCount", sample.diagnostics.entryCount);
    visit("diagnostics.droppedCount", sample.diagnostics.droppedCount);
    visit("jobs.slotCount", sample.jobs.slotCount);
    visit("jobs.freeSlotCount", sample.jobs.freeSlotCount);
    visit("jobs.failedSlotCount", sample.jobs.failedSlotCount);
}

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
    explicit Impl(const Config& config)
        : enabled_(config.enabled), outputDirectory_(config.outputDirectory),
          startedUtcMs_(NowUtcMilliseconds()) {
        PrepareOutput();
    }

    ~Impl() {
        FlushPending();
        WriteSummary();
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

    // Writes every buffered sample as one JSONL batch. On any failure the batch is dropped and
    // counted; memory stays bounded and nothing propagates into the owner thread.
    void FlushPending() noexcept {
        if (pendingCount_ == 0) {
            return;
        }
        try {
            if (!outputReady_) {
                DropPending();
                return;
            }
            lineBuffer_.clear();
            for (std::size_t offset = 0; offset < pendingCount_; ++offset) {
                AppendSampleJson(lineBuffer_,
                                 pending_[(pendingHead_ + offset) % kSampleRingCapacity]);
            }
            if (lineBuffer_.size() > kOutputSegmentByteLimit) {
                DropPending();
                return;
            }
            if (segmentBytes_ + lineBuffer_.size() > kOutputSegmentByteLimit &&
                !OpenSegment((segment_ + 1) % kOutputSegmentCount)) {
                DropPending();
                return;
            }
            stream_.write(lineBuffer_.data(), static_cast<std::streamsize>(lineBuffer_.size()));
            stream_.flush();
            if (!stream_) {
                DropPending();
                return;
            }
            segmentBytes_ += lineBuffer_.size();
            flushedCount_ += pendingCount_;
            pendingCount_ = 0;
            pendingHead_ = 0;
        } catch (...) {
            // Allocation or stream failure: drop the batch, report through the count only.
            DropPending();
        }
    }

    void DropPending() noexcept {
        droppedCount_ += pendingCount_;
        pendingCount_ = 0;
        pendingHead_ = 0;
    }

    void Submit(const Sample& sample) noexcept {
        if (!enabled_) {
            return;
        }
        if (pendingCount_ == kSampleRingCapacity) {
            FlushPending();
        }
        Sample stamped = sample;
        stamped.wallClockMsUtc = NowUtcMilliseconds();
        stamped.pid = CurrentProcessId();
        stamped.samplingEnabled = true;
        pending_[(pendingHead_ + pendingCount_) % kSampleRingCapacity] = stamped;
        ++pendingCount_;
        ++submittedCount_;
        VisitReadings(stamped, [this](std::size_t index, const char*, const auto& reading) {
            if (reading.has_value() && index < kMaxReadingFieldCount) {
                availableFields_.set(index);
            }
        });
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
            summary += std::to_string(flushedCount_);
            summary += ",\"droppedSamples\":";
            summary += std::to_string(droppedCount_);
            summary += ",\"unavailableFields\":[";
            bool first = true;
            const Sample fieldNames{};
            VisitReadings(fieldNames, [&](std::size_t index, const char* name, const auto&) {
                if (index < kMaxReadingFieldCount && availableFields_.test(index)) {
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
    std::size_t pendingHead_ = 0;
    std::size_t pendingCount_ = 0;

    std::uint64_t startedUtcMs_ = 0;
    std::uint64_t submittedCount_ = 0;
    std::uint64_t flushedCount_ = 0;
    std::uint64_t droppedCount_ = 0;
    std::bitset<kMaxReadingFieldCount> availableFields_{};
    std::string lineBuffer_{};
};

Sampler::Sampler(std::unique_ptr<Impl> impl) noexcept : impl_(std::move(impl)) {}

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
    return impl_ != nullptr ? impl_->flushedCount_ : 0;
}

auto Sampler::DroppedSampleCount() const noexcept -> std::uint64_t {
    return impl_ != nullptr ? impl_->droppedCount_ : 0;
}

auto Sampler::BufferedSampleCount() const noexcept -> std::uint64_t {
    return impl_ != nullptr ? impl_->pendingCount_ : 0;
}

} // namespace duct::app::memory_sampling
