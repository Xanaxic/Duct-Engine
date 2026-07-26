#include "tests/shared/rendering/gpu_failure_evidence.h"
#include "tests/shared/temp_dir.h"

#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <vector>

namespace {

[[nodiscard]] auto ReadBytes(const std::filesystem::path& path) -> std::vector<std::byte> {
    std::ifstream input(path, std::ios::binary);
    input.seekg(0, std::ios::end);
    const auto size = input.tellg();
    input.seekg(0, std::ios::beg);
    std::vector<std::byte> bytes(static_cast<std::size_t>(size));
    input.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    return bytes;
}

void SetArtifactEnvironment(const std::optional<std::string>& value) {
#if defined(_WIN32)
    ASSERT_EQ(_putenv_s(duct::tests::rendering::kGpuGateCaseArtifactDirectoryEnv.data(),
                        value.has_value() ? value->c_str() : ""),
              0);
#else
    const int result =
        value.has_value()
            ? setenv(duct::tests::rendering::kGpuGateCaseArtifactDirectoryEnv.data(),
                     value->c_str(), 1)
            : unsetenv(duct::tests::rendering::kGpuGateCaseArtifactDirectoryEnv.data());
    ASSERT_EQ(result, 0);
#endif
}

class ScopedArtifactEnvironment final {
  public:
    explicit ScopedArtifactEnvironment(const std::optional<std::filesystem::path>& path) {
#if defined(_WIN32)
        char* existing = nullptr;
        std::size_t existingSize = 0;
        EXPECT_EQ(_dupenv_s(&existing, &existingSize,
                            duct::tests::rendering::kGpuGateCaseArtifactDirectoryEnv.data()),
                  0);
        if (existing != nullptr && existingSize > 1U) {
            previous_ = existing;
        }
        std::free(existing);
#else
        const char* existing =
            std::getenv(duct::tests::rendering::kGpuGateCaseArtifactDirectoryEnv.data());
        if (existing != nullptr) {
            previous_ = existing;
        }
#endif
        SetArtifactEnvironment(path.has_value() ? std::optional(path->string()) : std::nullopt);
    }

    ~ScopedArtifactEnvironment() { SetArtifactEnvironment(previous_); }

  private:
    std::optional<std::string> previous_;
};

TEST(GpuFailureEvidence, WritesStageBoundPpmAndMetadataIntoExactCaseDirectory) {
    auto tempDirResult = duct::tests::TempDir::Create("gpu_failure_evidence");
    ASSERT_TRUE(tempDirResult.IsOk()) << tempDirResult.GetError().Message();
    auto tempDir = std::move(tempDirResult).Unwrap();
    ScopedArtifactEnvironment environment(tempDir.Path());

    auto evidenceResult =
        duct::tests::rendering::GpuFailureEvidence::Create("test-visual-producer-v1");
    ASSERT_TRUE(evidenceResult.IsOk()) << evidenceResult.GetError().Message();
    auto evidence = std::move(evidenceResult).Unwrap();
    ASSERT_TRUE(evidence.IsEnabled());

    auto captureStarted = evidence.MarkCaptureStarted();
    ASSERT_TRUE(captureStarted.IsOk()) << captureStarted.GetError().Message();

    const std::array<std::byte, 8> rgba{
        std::byte{0x10}, std::byte{0x20}, std::byte{0x30}, std::byte{0xFF},
        std::byte{0x40}, std::byte{0x50}, std::byte{0x60}, std::byte{0x80},
    };
    auto image = evidence.WriteRgba8Ppm("actual/frame.ppm", 2, 1, rgba);
    ASSERT_TRUE(image.IsOk()) << image.GetError().Message();
    auto comparison = evidence.WriteText("metadata/comparison.json", "{}\n");
    ASSERT_TRUE(comparison.IsOk()) << comparison.GetError().Message();

    duct::rhi::AdapterInfo adapter;
    adapter.name = "GPU \"A\"";
    adapter.backend = duct::rhi::Backend::D3D12;
    adapter.type = duct::rhi::AdapterType::DiscreteGpu;
    adapter.vendorId = 0x10DE;
    adapter.deviceId = 0x1234;
    adapter.dedicatedMemoryBytes = 8ULL * 1024ULL * 1024ULL * 1024ULL;
    auto adapterMetadata = evidence.WriteAdapterMetadata(adapter);
    ASSERT_TRUE(adapterMetadata.IsOk()) << adapterMetadata.GetError().Message();

    auto ready = evidence.MarkEvidenceReady();
    ASSERT_TRUE(ready.IsOk()) << ready.GetError().Message();
    auto completed = evidence.MarkCompleted();
    ASSERT_TRUE(completed.IsOk()) << completed.GetError().Message();

    const auto ppm = ReadBytes(tempDir.Subpath("actual/frame.ppm"));
    const std::string header = "P6\n2 1\n255\n";
    ASSERT_EQ(ppm.size(), header.size() + 6U);
    const auto headerBytes = std::as_bytes(std::span<const char>{header.data(), header.size()});
    EXPECT_TRUE(std::equal(headerBytes.begin(), headerBytes.end(), ppm.begin()));
    EXPECT_EQ(ppm[header.size() + 0U], std::byte{0x10});
    EXPECT_EQ(ppm[header.size() + 1U], std::byte{0x20});
    EXPECT_EQ(ppm[header.size() + 2U], std::byte{0x30});
    EXPECT_EQ(ppm[header.size() + 3U], std::byte{0x40});
    EXPECT_EQ(ppm[header.size() + 4U], std::byte{0x50});
    EXPECT_EQ(ppm[header.size() + 5U], std::byte{0x60});

    const auto producer = ReadBytes(tempDir.Subpath("producer.json"));
    const std::string producerText(reinterpret_cast<const char*>(producer.data()), producer.size());
    EXPECT_NE(producerText.find("\"stage\": \"completed\""), std::string::npos);
    const auto adapterBytes = ReadBytes(tempDir.Subpath("metadata/adapter.json"));
    const std::string adapterText(reinterpret_cast<const char*>(adapterBytes.data()),
                                  adapterBytes.size());
    EXPECT_NE(adapterText.find("GPU \\\"A\\\""), std::string::npos);
}

TEST(GpuFailureEvidence, RejectsTraversalInvalidImageShapeAndStageJumps) {
    auto tempDirResult = duct::tests::TempDir::Create("gpu_failure_evidence_invalid");
    ASSERT_TRUE(tempDirResult.IsOk()) << tempDirResult.GetError().Message();
    auto tempDir = std::move(tempDirResult).Unwrap();
    ScopedArtifactEnvironment environment(tempDir.Path());

    auto evidenceResult =
        duct::tests::rendering::GpuFailureEvidence::Create("test-visual-producer-v1");
    ASSERT_TRUE(evidenceResult.IsOk()) << evidenceResult.GetError().Message();
    auto evidence = std::move(evidenceResult).Unwrap();

    EXPECT_TRUE(evidence.WriteText("../other-case/file.txt", "bad").IsErr());
    EXPECT_TRUE(evidence.MarkEvidenceReady().IsErr());
    ASSERT_TRUE(evidence.MarkCaptureStarted().IsOk());

    const std::array<std::byte, 4> onePixel{};
    EXPECT_TRUE(evidence.WriteRgba8Ppm("actual/frame.ppm", 2, 1, onePixel).IsErr());
}

TEST(GpuFailureEvidence, IsAValidatedNoOpOutsideTheGpuGateRunner) {
    ScopedArtifactEnvironment environment(std::nullopt);
    auto evidenceResult =
        duct::tests::rendering::GpuFailureEvidence::Create("test-visual-producer-v1");
    ASSERT_TRUE(evidenceResult.IsOk()) << evidenceResult.GetError().Message();
    auto evidence = std::move(evidenceResult).Unwrap();
    EXPECT_FALSE(evidence.IsEnabled());

    ASSERT_TRUE(evidence.MarkCaptureStarted().IsOk());
    const std::array<std::byte, 4> onePixel{};
    ASSERT_TRUE(evidence.WriteRgba8Ppm("actual/frame.ppm", 1, 1, onePixel).IsOk());
    ASSERT_TRUE(evidence.MarkEvidenceReady().IsOk());
    ASSERT_TRUE(evidence.MarkCompleted().IsOk());
}

} // namespace
