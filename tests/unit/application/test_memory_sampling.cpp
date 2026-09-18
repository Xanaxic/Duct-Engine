#include "engine/application/memory_sampling.h"

#include "tests/shared/temp_dir.h"

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#if defined(_WIN32)
#include <process.h>
#else
#include <unistd.h>
#endif

namespace {

using duct::app::memory_sampling::kOutputSegmentByteLimit;
using duct::app::memory_sampling::kSampleRingCapacity;
using duct::app::memory_sampling::kSampleSegmentPrefix;
using duct::app::memory_sampling::kSummaryFileName;
using duct::app::memory_sampling::Sample;
using duct::app::memory_sampling::Sampler;
using duct::tests::TempDir;

[[nodiscard]] auto MakeTempDir(std::string_view label) -> TempDir {
    auto result = TempDir::Create(label);
    EXPECT_TRUE(result.IsOk()) << result.GetError().Message();
    return std::move(result).Unwrap();
}

[[nodiscard]] auto SegmentPath(const TempDir& dir, std::uint32_t segment) -> std::filesystem::path {
    return dir.Path() / (std::string{kSampleSegmentPrefix} + std::to_string(segment) + ".jsonl");
}

[[nodiscard]] auto SummaryPath(const TempDir& dir) -> std::filesystem::path {
    return dir.Path() / kSummaryFileName;
}

[[nodiscard]] auto MakeConfig(const TempDir& dir) -> Sampler::Config {
    Sampler::Config config;
    config.enabled = true;
    config.outputDirectory = dir.Path();
    return config;
}

[[nodiscard]] auto ReadLines(const std::filesystem::path& path) -> std::vector<std::string> {
    std::vector<std::string> lines;
    std::ifstream input{path};
    std::string line;
    while (std::getline(input, line)) {
        if (!line.empty()) {
            lines.push_back(line);
        }
    }
    return lines;
}

[[nodiscard]] auto ReadText(const std::filesystem::path& path) -> std::string {
    std::ifstream input{path, std::ios::binary};
    return std::string{std::istreambuf_iterator<char>{input}, std::istreambuf_iterator<char>{}};
}

[[nodiscard]] auto CurrentProcessIdForTest() -> std::uint64_t {
#if defined(_WIN32)
    return static_cast<std::uint64_t>(_getpid());
#else
    return static_cast<std::uint64_t>(getpid());
#endif
}

[[nodiscard]] auto ExtractUnsigned(const std::string& text, std::string_view key)
    -> std::optional<std::uint64_t> {
    const auto keyPosition = text.find(key);
    if (keyPosition == std::string::npos) {
        return std::nullopt;
    }
    const auto valuePosition = keyPosition + key.size();
    std::size_t end = valuePosition;
    while (end < text.size() && text[end] >= '0' && text[end] <= '9') {
        ++end;
    }
    if (end == valuePosition) {
        return std::nullopt;
    }
    return std::stoull(text.substr(valuePosition, end - valuePosition));
}

[[nodiscard]] auto MakeFullGpuSample() -> Sample {
    Sample sample;
    sample.deviceLost = false;
    sample.gpu.allocationCount = 11u;
    sample.gpu.allocationLive = 9u;
    sample.gpu.allocationRetiring = 2u;
    sample.gpu.allocationLiveBytes = 4096u;
    sample.gpu.committedMirrorCount = 7u;
    sample.gpu.committedMirrorBytes = 8192u;
    sample.gpu.descriptorLive = 5u;
    sample.gpu.descriptorRetired = 1u;
    sample.gpu.bindlessLive = 3u;
    sample.gpu.bindlessRetired = 0u;
    sample.gpu.uploadTicketCount = 1u;
    sample.gpu.readbackTicketCount = 2u;
    sample.gpu.stagingRecordCount = 4u;
    sample.gpu.stagingRecordCapacity = 64u;
    sample.gpu.stagingInFlightBytes = 512u;
    sample.gpu.stagingRingCapacityBytes = 1024u;
    sample.gpu.readbackQueueInFlightBytes = 256u;
    sample.gpu.pressureLevel = duct::rhi::GpuMemoryPressureLevel::Warning;
    return sample;
}

void SetEnv(const char* name, const std::optional<std::string>& value) {
#if defined(_WIN32)
    ASSERT_EQ(_putenv_s(name, value.has_value() ? value->c_str() : ""), 0);
#else
    const int result = value.has_value() ? setenv(name, value->c_str(), 1) : unsetenv(name);
    ASSERT_EQ(result, 0);
#endif
}

[[nodiscard]] auto GetEnv(const char* name) -> std::optional<std::string> {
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

class ScopedEnvVar {
  public:
    explicit ScopedEnvVar(const char* name) : name_(name), previous_(GetEnv(name)) {}
    ~ScopedEnvVar() { SetEnv(name_.c_str(), previous_); }

    ScopedEnvVar(const ScopedEnvVar&) = delete;
    auto operator=(const ScopedEnvVar&) -> ScopedEnvVar& = delete;

    void Set(const std::string& value) { SetEnv(name_.c_str(), value); }
    void Clear() { SetEnv(name_.c_str(), std::nullopt); }

  private:
    std::string name_;
    std::optional<std::string> previous_;
};

TEST(MemorySampling, DisabledSamplerDoesNotSubmitOrWrite) {
    auto dir = MakeTempDir("memory_sampling_disabled");
    Sampler::Config config;
    config.outputDirectory = dir.Path();
    {
        Sampler sampler = Sampler::Create(config);
        EXPECT_FALSE(sampler.Enabled());
        sampler.Submit(MakeFullGpuSample());
        EXPECT_EQ(sampler.SubmittedSampleCount(), 0u);
        EXPECT_EQ(sampler.DroppedSampleCount(), 0u);
    }
    EXPECT_FALSE(std::filesystem::exists(SegmentPath(dir, 0)));
    EXPECT_FALSE(std::filesystem::exists(SummaryPath(dir)));
}

TEST(MemorySampling, EnvironmentSelectsSamplingAndOutputDirectory) {
    auto dir = MakeTempDir("memory_sampling_environment");
    ScopedEnvVar enableVar{"DUCT_MEMORY_SAMPLING"};
    ScopedEnvVar directoryVar{"DUCT_MEMORY_SAMPLING_DIR"};
    enableVar.Set("1");
    directoryVar.Set(dir.Path().string());
    {
        Sampler sampler = Sampler::FromEnvironment();
        EXPECT_TRUE(sampler.Enabled());
        sampler.Submit(MakeFullGpuSample());
        EXPECT_EQ(sampler.SubmittedSampleCount(), 1u);
    }
    EXPECT_TRUE(std::filesystem::exists(SegmentPath(dir, 0)));
    EXPECT_TRUE(std::filesystem::exists(SummaryPath(dir)));
}

TEST(MemorySampling, EnvironmentValuesOtherThanOneOrTrueStayOff) {
    auto dir = MakeTempDir("memory_sampling_environment_off");
    ScopedEnvVar enableVar{"DUCT_MEMORY_SAMPLING"};
    ScopedEnvVar directoryVar{"DUCT_MEMORY_SAMPLING_DIR"};
    directoryVar.Set(dir.Path().string());

    enableVar.Clear();
    EXPECT_FALSE(Sampler::FromEnvironment().Enabled());
    enableVar.Set("0");
    EXPECT_FALSE(Sampler::FromEnvironment().Enabled());
    enableVar.Set("true");
    EXPECT_TRUE(Sampler::FromEnvironment().Enabled());
}

TEST(MemorySampling, BuffersAtMostRingCapacityBeforeFlush) {
    auto dir = MakeTempDir("memory_sampling_capacity");
    {
        Sampler sampler = Sampler::Create(MakeConfig(dir));
        for (std::size_t index = 0; index < kSampleRingCapacity; ++index) {
            sampler.Submit(MakeFullGpuSample());
        }
        EXPECT_EQ(sampler.SubmittedSampleCount(), 600u);
        EXPECT_EQ(sampler.BufferedSampleCount(), 600u);
        EXPECT_EQ(sampler.FlushedSampleCount(), 0u);

        sampler.Submit(MakeFullGpuSample());
        EXPECT_EQ(sampler.SubmittedSampleCount(), 601u);
        EXPECT_EQ(sampler.BufferedSampleCount(), 1u);
        EXPECT_EQ(sampler.FlushedSampleCount(), 600u);
        EXPECT_EQ(sampler.DroppedSampleCount(), 0u);

        // Sampler still alive: the first full batch must already be on disk, so a crash before
        // destruction does not lose the samples that were flushed mid-session.
        EXPECT_GE(ReadLines(SegmentPath(dir, 0)).size(), 600u);
    }
    EXPECT_EQ(ReadLines(SegmentPath(dir, 0)).size(), 601u);
}

TEST(MemorySampling, RotatesSegmentsWithinByteLimit) {
    auto dir = MakeTempDir("memory_sampling_rotation");
    constexpr std::size_t kSubmitted = 9000;
    {
        Sampler sampler = Sampler::Create(MakeConfig(dir));
        for (std::size_t index = 0; index < kSubmitted; ++index) {
            sampler.Submit(MakeFullGpuSample());
        }
        EXPECT_EQ(sampler.DroppedSampleCount(), 0u);
    }

    const auto firstSegment = SegmentPath(dir, 0);
    const auto secondSegment = SegmentPath(dir, 1);
    ASSERT_TRUE(std::filesystem::exists(firstSegment));
    ASSERT_TRUE(std::filesystem::exists(secondSegment));
    const auto firstSize = std::filesystem::file_size(firstSegment);
    const auto secondSize = std::filesystem::file_size(secondSegment);
    EXPECT_GT(secondSize, 0u);
    EXPECT_LE(firstSize, kOutputSegmentByteLimit);
    EXPECT_LE(secondSize, kOutputSegmentByteLimit);
    EXPECT_LE(ReadLines(firstSegment).size() + ReadLines(secondSegment).size(), kSubmitted);
}

TEST(MemorySampling, WriteFailureDropsSamplesAndCountsThem) {
    auto dir = MakeTempDir("memory_sampling_write_failure");
    const auto blockedPath = dir.Subpath("blocked");
    {
        std::ofstream blocked{blockedPath};
        ASSERT_TRUE(blocked.is_open());
        blocked << "not a directory";
    }

    Sampler::Config config;
    config.enabled = true;
    config.outputDirectory = blockedPath;
    {
        Sampler sampler = Sampler::Create(config);
        EXPECT_TRUE(sampler.Enabled());
        for (std::size_t index = 0; index < kSampleRingCapacity + 1; ++index) {
            sampler.Submit(Sample{});
        }
        EXPECT_EQ(sampler.SubmittedSampleCount(), 601u);
        EXPECT_EQ(sampler.FlushedSampleCount(), 0u);
        EXPECT_EQ(sampler.DroppedSampleCount(), 600u);
        EXPECT_EQ(sampler.BufferedSampleCount(), 1u);
    }
    EXPECT_TRUE(std::filesystem::is_regular_file(blockedPath));
}

TEST(MemorySampling, UnavailableReadingsAreNullAndListedInSummary) {
    auto dir = MakeTempDir("memory_sampling_unavailable");
    {
        Sampler sampler = Sampler::Create(MakeConfig(dir));
        sampler.Submit(Sample{});
    }

    const auto lines = ReadLines(SegmentPath(dir, 0));
    ASSERT_EQ(lines.size(), 1u);
    EXPECT_NE(lines[0].find("\"gpu.allocationCount\":null"), std::string::npos);
    EXPECT_EQ(lines[0].find("\"gpu.allocationCount\":0"), std::string::npos);
    EXPECT_NE(lines[0].find("\"residency.residentBytes\":null"), std::string::npos);
    EXPECT_NE(lines[0].find("\"residency.evictionsPerformed\":null"), std::string::npos);
    EXPECT_NE(lines[0].find("\"residency.evictedBytes\":null"), std::string::npos);
    EXPECT_NE(lines[0].find("\"diagnostics.entryCount\":null"), std::string::npos);
    EXPECT_NE(lines[0].find("\"diagnostics.droppedCount\":null"), std::string::npos);
    EXPECT_NE(lines[0].find("\"jobs.slotCount\":null"), std::string::npos);
    EXPECT_NE(lines[0].find("\"jobs.freeSlotCount\":null"), std::string::npos);
    EXPECT_NE(lines[0].find("\"jobs.failedSlotCount\":null"), std::string::npos);

    const auto summary = ReadText(SummaryPath(dir));
    EXPECT_NE(summary.find("\"gpu.allocationCount\""), std::string::npos);
    EXPECT_NE(summary.find("\"allocator.currentBytes\""), std::string::npos);
    EXPECT_NE(summary.find("\"residency.deviceLostInvalidationCount\""), std::string::npos);
    EXPECT_NE(summary.find("\"residency.evictionsPerformed\""), std::string::npos);
    EXPECT_NE(summary.find("\"residency.evictedBytes\""), std::string::npos);
    EXPECT_NE(summary.find("\"diagnostics.entryCount\""), std::string::npos);
    EXPECT_NE(summary.find("\"diagnostics.droppedCount\""), std::string::npos);
    EXPECT_NE(summary.find("\"jobs.slotCount\""), std::string::npos);
    EXPECT_NE(summary.find("\"jobs.freeSlotCount\""), std::string::npos);
    EXPECT_NE(summary.find("\"jobs.failedSlotCount\""), std::string::npos);
}

TEST(MemorySampling, FilledReadingsLandInSamplesAndClearTheirUnavailableEntry) {
    auto dir = MakeTempDir("memory_sampling_filled");
    {
        Sampler sampler = Sampler::Create(MakeConfig(dir));
        auto sample = MakeFullGpuSample();
        sample.residency.evictionsPerformed = 12u;
        sample.residency.evictedBytes = 8192u;
        sample.diagnostics.entryCount = 64u;
        sample.diagnostics.droppedCount = 2u;
        sample.jobs.slotCount = 8u;
        sample.jobs.freeSlotCount = 3u;
        sample.jobs.failedSlotCount = 1u;
        sampler.Submit(sample);
    }

    const auto lines = ReadLines(SegmentPath(dir, 0));
    ASSERT_EQ(lines.size(), 1u);
    EXPECT_NE(lines[0].find("\"samplingEnabled\":true"), std::string::npos);
    EXPECT_NE(lines[0].find("\"deviceLost\":false"), std::string::npos);
    EXPECT_NE(lines[0].find("\"gpu.allocationLive\":9"), std::string::npos);
    EXPECT_NE(lines[0].find("\"gpu.pressureLevel\":1"), std::string::npos);
    EXPECT_NE(lines[0].find("\"residency.evictionsPerformed\":12"), std::string::npos);
    EXPECT_NE(lines[0].find("\"residency.evictedBytes\":8192"), std::string::npos);
    EXPECT_NE(lines[0].find("\"diagnostics.entryCount\":64"), std::string::npos);
    EXPECT_NE(lines[0].find("\"diagnostics.droppedCount\":2"), std::string::npos);
    EXPECT_NE(lines[0].find("\"jobs.slotCount\":8"), std::string::npos);
    EXPECT_NE(lines[0].find("\"jobs.freeSlotCount\":3"), std::string::npos);
    EXPECT_NE(lines[0].find("\"jobs.failedSlotCount\":1"), std::string::npos);

    const auto summary = ReadText(SummaryPath(dir));
    EXPECT_EQ(summary.find("\"gpu.allocationLive\""), std::string::npos);
    EXPECT_NE(summary.find("\"commandStack.historyEntries\""), std::string::npos);
    EXPECT_EQ(summary.find("\"residency.evictionsPerformed\""), std::string::npos);
    EXPECT_EQ(summary.find("\"residency.evictedBytes\""), std::string::npos);
    EXPECT_EQ(summary.find("\"diagnostics.entryCount\""), std::string::npos);
    EXPECT_EQ(summary.find("\"jobs.slotCount\""), std::string::npos);
}

TEST(MemorySampling, SummaryRecordsScenarioFacts) {
    auto dir = MakeTempDir("memory_sampling_summary");
    {
        Sampler sampler = Sampler::Create(MakeConfig(dir));
        sampler.Submit(MakeFullGpuSample());
        sampler.Submit(MakeFullGpuSample());
    }

    const auto summary = ReadText(SummaryPath(dir));
    EXPECT_NE(summary.find("\"enabled\":true"), std::string::npos);
    EXPECT_NE(summary.find("\"submittedSamples\":2"), std::string::npos);
    EXPECT_NE(summary.find("\"flushedSamples\":2"), std::string::npos);
    EXPECT_NE(summary.find("\"droppedSamples\":0"), std::string::npos);
    EXPECT_NE(summary.find("\"unavailableFields\":["), std::string::npos);
    const auto started = ExtractUnsigned(summary, "\"startedUtcMs\":");
    const auto ended = ExtractUnsigned(summary, "\"endedUtcMs\":");
    const auto pid = ExtractUnsigned(summary, "\"pid\":");
    ASSERT_TRUE(started.has_value());
    ASSERT_TRUE(ended.has_value());
    ASSERT_TRUE(pid.has_value());
    EXPECT_LE(*started, *ended);
    EXPECT_EQ(*pid, CurrentProcessIdForTest());
}

TEST(MemorySampling, MovedSamplerFlushesAndDestructionLeavesNoDanglingState) {
    auto dir = MakeTempDir("memory_sampling_owner");
    {
        auto sampler = std::make_unique<Sampler>(Sampler::Create(MakeConfig(dir)));
        sampler->Submit(MakeFullGpuSample());
        Sampler moved = std::move(*sampler);
        sampler.reset();
        moved.Submit(MakeFullGpuSample());
        EXPECT_EQ(moved.SubmittedSampleCount(), 2u);
    }
    EXPECT_EQ(ReadLines(SegmentPath(dir, 0)).size(), 2u);
    EXPECT_TRUE(std::filesystem::exists(SummaryPath(dir)));

    // A destroyed owner leaves nothing dangling: a fresh sampler reuses the same directory.
    {
        Sampler sampler = Sampler::Create(MakeConfig(dir));
        sampler.Submit(Sample{});
    }
    EXPECT_EQ(ReadLines(SegmentPath(dir, 0)).size(), 1u);
}

} // namespace
