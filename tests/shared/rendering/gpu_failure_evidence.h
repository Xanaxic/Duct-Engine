#pragma once

#include "engine/core/error/error_code.h"
#include "engine/core/error/result.h"
#include "engine/rendering/rhi/rhi_adapter.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace duct::tests::rendering {

inline constexpr std::string_view kGpuGateCaseArtifactDirectoryEnv =
    "DUCT_GPU_GATE_CASE_ARTIFACT_DIR";

namespace detail {

[[nodiscard]] inline auto ReadEnvironmentVariable(std::string_view name)
    -> Result<std::optional<std::string>> {
#if defined(_WIN32)
    char* value = nullptr;
    std::size_t valueSize = 0;
    const errno_t result = _dupenv_s(&value, &valueSize, std::string(name).c_str());
    if (result != 0) {
        return Result<std::optional<std::string>>::Err(
            ErrorCode::Unknown, "Failed to read GPU gate environment variable " + std::string(name),
            duct::ErrorSubsystem::Rendering);
    }
    std::optional<std::string> output;
    if (value != nullptr && valueSize > 1U) {
        output.emplace(value);
    }
    std::free(value);
    return Result<std::optional<std::string>>::Ok(std::move(output));
#else
    const char* value = std::getenv(std::string(name).c_str());
    if (value == nullptr || value[0] == '\0') {
        return Result<std::optional<std::string>>::Ok(std::nullopt);
    }
    return Result<std::optional<std::string>>::Ok(std::string(value));
#endif
}

[[nodiscard]] inline auto JsonEscape(std::string_view value) -> std::string {
    std::string escaped;
    escaped.reserve(value.size());
    for (const unsigned char character : value) {
        switch (character) {
        case '"':
            escaped += "\\\"";
            break;
        case '\\':
            escaped += "\\\\";
            break;
        case '\b':
            escaped += "\\b";
            break;
        case '\f':
            escaped += "\\f";
            break;
        case '\n':
            escaped += "\\n";
            break;
        case '\r':
            escaped += "\\r";
            break;
        case '\t':
            escaped += "\\t";
            break;
        default:
            if (character < 0x20U) {
                constexpr std::array<char, 16> kHex{
                    '0', '1', '2', '3', '4', '5', '6', '7', '8', '9', 'a', 'b', 'c', 'd', 'e', 'f',
                };
                escaped += "\\u00";
                escaped.push_back(kHex[(character >> 4U) & 0x0FU]);
                escaped.push_back(kHex[character & 0x0FU]);
            } else {
                escaped.push_back(static_cast<char>(character));
            }
            break;
        }
    }
    return escaped;
}

[[nodiscard]] inline auto CurrentGpuGateEvidenceRoot()
    -> Result<std::optional<std::filesystem::path>> {
    auto environment = ReadEnvironmentVariable(kGpuGateCaseArtifactDirectoryEnv);
    if (environment.IsErr()) {
        return Result<std::optional<std::filesystem::path>>::Err(
            std::move(environment).TakeError());
    }
    auto value = std::move(environment).Unwrap();
    if (!value.has_value()) {
        return Result<std::optional<std::filesystem::path>>::Ok(std::nullopt);
    }
    std::filesystem::path root(*value);
    if (!root.is_absolute()) {
        return Result<std::optional<std::filesystem::path>>::Err(
            ErrorCode::InvalidData, "GPU gate case artifact directory must be an absolute path",
            duct::ErrorSubsystem::Rendering);
    }
    std::error_code error;
    if (!std::filesystem::is_directory(root, error) || error) {
        return Result<std::optional<std::filesystem::path>>::Err(
            ErrorCode::InvalidData,
            "GPU gate case artifact directory does not exist or is not a directory: " +
                root.string(),
            duct::ErrorSubsystem::Rendering);
    }
    return Result<std::optional<std::filesystem::path>>::Ok(std::move(root));
}

[[nodiscard]] inline auto AdapterBackendName(rhi::Backend backend) noexcept -> const char* {
    switch (backend) {
    case rhi::Backend::Vulkan:
        return "Vulkan";
    case rhi::Backend::D3D12:
        return "D3D12";
    }
    return "Unknown";
}

[[nodiscard]] inline auto ResolveEvidencePath(const std::filesystem::path& root,
                                              const std::filesystem::path& relativePath)
    -> Result<std::filesystem::path> {
    if (relativePath.empty() || relativePath.is_absolute() || relativePath.has_root_name() ||
        relativePath.has_root_directory()) {
        return Result<std::filesystem::path>::Err(
            ErrorCode::InvalidData, "GPU failure evidence path must be a non-empty relative path",
            duct::ErrorSubsystem::Rendering);
    }
    for (const auto& part : relativePath) {
        if (part.empty() || part == "." || part == "..") {
            return Result<std::filesystem::path>::Err(
                ErrorCode::InvalidData,
                "GPU failure evidence path must not contain empty, current, or parent components",
                duct::ErrorSubsystem::Rendering);
        }
    }
    return Result<std::filesystem::path>::Ok(root / relativePath);
}

[[nodiscard]] inline auto WriteEvidenceBytes(const std::filesystem::path& root,
                                             const std::filesystem::path& relativePath,
                                             std::span<const std::byte> bytes) -> Result<void> {
    auto resolved = ResolveEvidencePath(root, relativePath);
    if (resolved.IsErr()) {
        return Result<void>::Err(std::move(resolved).TakeError());
    }
    const auto outputPath = std::move(resolved).Unwrap();
    std::error_code directoryError;
    std::filesystem::create_directories(outputPath.parent_path(), directoryError);
    if (directoryError) {
        return Result<void>::Err(ErrorCode::PermissionDenied,
                                 "Failed to create GPU failure evidence directory: " +
                                     directoryError.message(),
                                 duct::ErrorSubsystem::Rendering);
    }

    std::ofstream output(outputPath, std::ios::binary | std::ios::trunc);
    if (!output.is_open()) {
        return Result<void>::Err(ErrorCode::PermissionDenied,
                                 "Failed to open GPU failure evidence file: " + outputPath.string(),
                                 duct::ErrorSubsystem::Rendering);
    }
    output.write(reinterpret_cast<const char*>(bytes.data()),
                 static_cast<std::streamsize>(bytes.size()));
    output.flush();
    if (!output) {
        return Result<void>::Err(ErrorCode::DiskFull,
                                 "Failed to write GPU failure evidence file: " +
                                     outputPath.string(),
                                 duct::ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

[[nodiscard]] inline auto WriteEvidenceText(const std::filesystem::path& root,
                                            const std::filesystem::path& relativePath,
                                            std::string_view text) -> Result<void> {
    return WriteEvidenceBytes(root, relativePath,
                              std::as_bytes(std::span<const char>{text.data(), text.size()}));
}

} // namespace detail

enum class GpuFailureEvidenceStage : std::uint8_t {
    Setup,
    CaptureStarted,
    EvidenceReady,
    Completed,
};

class GpuFailureEvidence final {
  public:
    [[nodiscard]] static auto Create(std::string producer) -> Result<GpuFailureEvidence> {
        if (producer.empty()) {
            return Result<GpuFailureEvidence>::Err(
                ErrorCode::InvalidData, "GPU failure evidence producer identity must be non-empty",
                duct::ErrorSubsystem::Rendering);
        }
        auto rootResult = detail::CurrentGpuGateEvidenceRoot();
        if (rootResult.IsErr()) {
            return Result<GpuFailureEvidence>::Err(std::move(rootResult).TakeError());
        }

        GpuFailureEvidence evidence(std::move(producer), std::move(rootResult).Unwrap());
        auto state = evidence.WriteProducerState();
        if (state.IsErr()) {
            return Result<GpuFailureEvidence>::Err(std::move(state).TakeError());
        }
        return Result<GpuFailureEvidence>::Ok(std::move(evidence));
    }

    GpuFailureEvidence(GpuFailureEvidence&&) noexcept = default;
    auto operator=(GpuFailureEvidence&&) noexcept -> GpuFailureEvidence& = default;
    GpuFailureEvidence(const GpuFailureEvidence&) = delete;
    auto operator=(const GpuFailureEvidence&) -> GpuFailureEvidence& = delete;

    [[nodiscard]] auto IsEnabled() const noexcept -> bool { return root_.has_value(); }

    [[nodiscard]] auto MarkCaptureStarted() -> Result<void> {
        return AdvanceTo(GpuFailureEvidenceStage::CaptureStarted);
    }

    [[nodiscard]] auto MarkEvidenceReady() -> Result<void> {
        return AdvanceTo(GpuFailureEvidenceStage::EvidenceReady);
    }

    [[nodiscard]] auto MarkCompleted() -> Result<void> {
        return AdvanceTo(GpuFailureEvidenceStage::Completed);
    }

    [[nodiscard]] auto WriteText(const std::filesystem::path& relativePath,
                                 std::string_view text) const -> Result<void> {
        if (!root_.has_value()) {
            return Result<void>::Ok();
        }
        return detail::WriteEvidenceText(*root_, relativePath, text);
    }

    [[nodiscard]] auto WriteRgba8Ppm(const std::filesystem::path& relativePath, std::uint32_t width,
                                     std::uint32_t height, std::span<const std::byte> rgba8) const
        -> Result<void> {
        if (stage_ < GpuFailureEvidenceStage::CaptureStarted) {
            return Result<void>::Err(
                ErrorCode::InvalidState,
                "GPU image evidence cannot be written before capture has started",
                duct::ErrorSubsystem::Rendering);
        }
        if (width == 0U || height == 0U ||
            width > (std::numeric_limits<std::size_t>::max)() / height / 4U) {
            return Result<void>::Err(ErrorCode::InvalidData, "GPU image evidence extent is invalid",
                                     duct::ErrorSubsystem::Rendering);
        }
        const std::size_t expectedBytes = static_cast<std::size_t>(width) * height * 4U;
        if (rgba8.size() != expectedBytes) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "GPU image evidence RGBA8 byte count does not match its extent",
                duct::ErrorSubsystem::Rendering);
        }
        if (!root_.has_value()) {
            return Result<void>::Ok();
        }

        const std::string header =
            "P6\n" + std::to_string(width) + " " + std::to_string(height) + "\n255\n";
        std::vector<std::byte> ppm;
        ppm.reserve(header.size() + static_cast<std::size_t>(width) * height * 3U);
        const auto headerBytes = std::as_bytes(std::span<const char>{header.data(), header.size()});
        ppm.insert(ppm.end(), headerBytes.begin(), headerBytes.end());
        for (std::size_t offset = 0; offset < rgba8.size(); offset += 4U) {
            ppm.push_back(rgba8[offset]);
            ppm.push_back(rgba8[offset + 1U]);
            ppm.push_back(rgba8[offset + 2U]);
        }
        return detail::WriteEvidenceBytes(*root_, relativePath, ppm);
    }

    [[nodiscard]] auto WriteAdapterMetadata(const rhi::AdapterInfo& adapter) const -> Result<void> {
        const std::string json = "{\n"
                                 "  \"schemaVersion\": 1,\n"
                                 "  \"backend\": \"" +
                                 detail::JsonEscape(detail::AdapterBackendName(adapter.backend)) +
                                 "\",\n"
                                 "  \"name\": \"" +
                                 detail::JsonEscape(adapter.name) +
                                 "\",\n"
                                 "  \"vendorId\": " +
                                 std::to_string(adapter.vendorId) +
                                 ",\n"
                                 "  \"deviceId\": " +
                                 std::to_string(adapter.deviceId) +
                                 ",\n"
                                 "  \"dedicatedMemoryBytes\": " +
                                 std::to_string(adapter.dedicatedMemoryBytes) +
                                 ",\n"
                                 "  \"adapterType\": \"" +
                                 detail::JsonEscape(rhi::AdapterTypeName(adapter.type)) +
                                 "\"\n"
                                 "}\n";
        return WriteText("metadata/adapter.json", json);
    }

  private:
    GpuFailureEvidence(std::string producer, std::optional<std::filesystem::path> root) noexcept
        : producer_(std::move(producer)), root_(std::move(root)) {}

    [[nodiscard]] static auto StageName(GpuFailureEvidenceStage stage) noexcept -> const char* {
        switch (stage) {
        case GpuFailureEvidenceStage::Setup:
            return "setup";
        case GpuFailureEvidenceStage::CaptureStarted:
            return "capture-started";
        case GpuFailureEvidenceStage::EvidenceReady:
            return "evidence-ready";
        case GpuFailureEvidenceStage::Completed:
            return "completed";
        }
        return "invalid";
    }

    [[nodiscard]] auto AdvanceTo(GpuFailureEvidenceStage next) -> Result<void> {
        const auto currentValue = static_cast<std::uint8_t>(stage_);
        const auto nextValue = static_cast<std::uint8_t>(next);
        if (nextValue != currentValue + 1U) {
            return Result<void>::Err(
                ErrorCode::InvalidState,
                "GPU failure evidence stages must advance exactly once in declaration order",
                duct::ErrorSubsystem::Rendering);
        }
        stage_ = next;
        return WriteProducerState();
    }

    [[nodiscard]] auto WriteProducerState() const -> Result<void> {
        if (!root_.has_value()) {
            return Result<void>::Ok();
        }
        const std::string json = "{\n"
                                 "  \"schemaVersion\": 1,\n"
                                 "  \"producer\": \"" +
                                 detail::JsonEscape(producer_) +
                                 "\",\n"
                                 "  \"stage\": \"" +
                                 StageName(stage_) +
                                 "\"\n"
                                 "}\n";
        return detail::WriteEvidenceText(*root_, "producer.json", json);
    }

    std::string producer_;
    std::optional<std::filesystem::path> root_;
    GpuFailureEvidenceStage stage_ = GpuFailureEvidenceStage::Setup;
};

[[nodiscard]] inline auto WriteCurrentGpuGateEvidenceText(const std::filesystem::path& relativePath,
                                                          std::string_view text) -> Result<void> {
    auto rootResult = detail::CurrentGpuGateEvidenceRoot();
    if (rootResult.IsErr()) {
        return Result<void>::Err(std::move(rootResult).TakeError());
    }
    auto root = std::move(rootResult).Unwrap();
    if (!root.has_value()) {
        return Result<void>::Ok();
    }
    return detail::WriteEvidenceText(*root, relativePath, text);
}

} // namespace duct::tests::rendering
