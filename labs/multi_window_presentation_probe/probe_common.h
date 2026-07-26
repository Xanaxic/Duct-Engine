#pragma once

#include "engine/core/error/result.h"

#include <SDL3/SDL.h>
#include <Windows.h>

#include <array>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace duct::multi_window_probe {

enum class ProbeBackend : std::uint8_t {
    Vulkan,
    D3D12,
};

struct PixelExtent {
    std::uint32_t width = 0;
    std::uint32_t height = 0;

    auto operator==(const PixelExtent&) const noexcept -> bool = default;
};

struct ProbeColor {
    float red = 0.0F;
    float green = 0.0F;
    float blue = 0.0F;
    float alpha = 1.0F;
};

struct ProbeOptions {
    ProbeBackend backend = ProbeBackend::Vulkan;
    std::uint32_t windowCount = 4;
    std::uint32_t steadyFrames = 120;
    std::uint32_t recreateCycles = 1;
    PixelExtent extent{640, 360};
    std::filesystem::path outputDirectory;
    std::string runId = "manual";
    std::string repoCommit = "unknown";
    bool repoDirty = true;
    bool enableValidation = true;
    bool exerciseLifecycle = true;
    bool showRecreateSoak = false;
};

[[nodiscard]] auto ParseProbeOptions(int argc, wchar_t** argv) -> Result<ProbeOptions>;
[[nodiscard]] auto Utf8FromWide(std::wstring_view text) -> Result<std::string>;
[[nodiscard]] auto ProbeBackendName(ProbeBackend backend) noexcept -> const char*;
void PrintProbeUsage();

struct EvidenceField {
    std::string_view name;
    std::string value;
};

class ProbeEvidence final {
  public:
    [[nodiscard]] static auto Create(const ProbeOptions& options) -> Result<ProbeEvidence>;

    ProbeEvidence(ProbeEvidence&&) noexcept = default;
    auto operator=(ProbeEvidence&&) noexcept -> ProbeEvidence& = default;
    ProbeEvidence(const ProbeEvidence&) = delete;
    auto operator=(const ProbeEvidence&) -> ProbeEvidence& = delete;

    [[nodiscard]] auto Record(std::string_view event,
                              std::initializer_list<EvidenceField> fields = {}) -> Result<void>;
    [[nodiscard]] auto RecordTiming(std::string_view phase, std::uint64_t frame,
                                    std::uint32_t target, std::string_view operation,
                                    std::chrono::nanoseconds duration, std::string_view result)
        -> Result<void>;
    [[nodiscard]] auto WriteSummary(bool succeeded, std::string_view capabilityDecision,
                                    std::string_view message) -> Result<void>;
    [[nodiscard]] auto WriteTextArtifact(std::string_view fileName, std::string_view content)
        -> Result<void>;

    [[nodiscard]] auto RunDirectory() const noexcept -> const std::filesystem::path& {
        return runDirectory_;
    }

  private:
    ProbeEvidence(std::filesystem::path runDirectory, std::ofstream events, std::ofstream timings,
                  ProbeOptions options);

    std::filesystem::path runDirectory_;
    std::ofstream events_;
    std::ofstream timings_;
    ProbeOptions options_;
    std::uint64_t sequence_ = 0;
};

class SdlRuntime final {
  public:
    [[nodiscard]] static auto Create() -> Result<SdlRuntime>;

    SdlRuntime(SdlRuntime&& other) noexcept;
    auto operator=(SdlRuntime&& other) noexcept -> SdlRuntime&;
    SdlRuntime(const SdlRuntime&) = delete;
    auto operator=(const SdlRuntime&) -> SdlRuntime& = delete;
    ~SdlRuntime();

    [[nodiscard]] auto PumpEvents(std::chrono::milliseconds wait = std::chrono::milliseconds{0})
        -> Result<bool>;

  private:
    explicit SdlRuntime(bool initialized) noexcept;
    bool initialized_ = false;
};

class ProbeWindow final {
  public:
    [[nodiscard]] static auto Create(ProbeBackend backend, std::uint32_t index, PixelExtent extent)
        -> Result<ProbeWindow>;

    ProbeWindow() noexcept = default;
    ProbeWindow(ProbeWindow&& other) noexcept;
    auto operator=(ProbeWindow&& other) noexcept -> ProbeWindow&;
    ProbeWindow(const ProbeWindow&) = delete;
    auto operator=(const ProbeWindow&) -> ProbeWindow& = delete;
    ~ProbeWindow();

    [[nodiscard]] auto ShowNoActivate() -> Result<void>;
    [[nodiscard]] auto SetLogicalSize(PixelExtent extent) -> Result<void>;
    [[nodiscard]] auto SetPosition(std::int32_t x, std::int32_t y) -> Result<void>;
    [[nodiscard]] auto Minimize() -> Result<void>;
    [[nodiscard]] auto Restore() -> Result<void>;
    [[nodiscard]] auto PixelSize() const -> Result<PixelExtent>;
    [[nodiscard]] auto LogicalSize() const -> Result<PixelExtent>;
    [[nodiscard]] auto DisplayScale() const -> Result<float>;
    [[nodiscard]] auto NativeWindow() const -> Result<HWND>;

    [[nodiscard]] auto SdlWindow() const noexcept -> SDL_Window* { return window_; }
    [[nodiscard]] auto Index() const noexcept -> std::uint32_t { return index_; }
    [[nodiscard]] auto IsHidden() const noexcept -> bool;
    [[nodiscard]] auto IsMinimized() const noexcept -> bool;

    void Destroy() noexcept;

  private:
    ProbeWindow(SDL_Window* window, std::uint32_t index) noexcept;

    SDL_Window* window_ = nullptr;
    std::uint32_t index_ = 0;
};

struct DisplaySnapshot {
    std::uint32_t index = 0;
    std::uint32_t nativeId = 0;
    std::string name;
    std::int32_t x = 0;
    std::int32_t y = 0;
    std::int32_t width = 0;
    std::int32_t height = 0;
    float contentScale = 0.0F;
    float refreshRate = 0.0F;
};

struct TargetFrameObservation {
    std::uint32_t targetIndex = 0;
    bool requested = false;
    bool rendered = false;
    bool presented = false;
    bool injectedUnavailable = false;
    std::string acquireResult;
    std::string presentResult;
    std::chrono::nanoseconds acquireDuration{};
    std::chrono::nanoseconds presentDuration{};
    PixelExtent extent;
};

struct BatchFrameObservation {
    std::uint64_t frameIndex = 0;
    std::uint32_t graphicsSubmissionCount = 0;
    std::chrono::nanoseconds cpuFrameDuration{};
    std::chrono::nanoseconds submitDuration{};
    std::chrono::nanoseconds gpuCompletionDuration{};
    std::chrono::nanoseconds wsiCompletionDuration{};
    std::string overallPresentResult;
    std::vector<TargetFrameObservation> targets;
};

struct RetirementObservation {
    std::uint32_t targetIndex = 0;
    std::string gpuCompletionMode;
    std::string wsiCompletionMode;
    std::chrono::nanoseconds gpuCompletionDuration{};
    std::chrono::nanoseconds wsiCompletionDuration{};
};

class ProbePresentationBackend {
  public:
    virtual ~ProbePresentationBackend() = default;

    [[nodiscard]] virtual auto PresentFrame(std::uint64_t frameIndex,
                                            std::span<const bool> eligibleTargets,
                                            bool injectLastFollowerUnavailable)
        -> Result<BatchFrameObservation> = 0;
    [[nodiscard]] virtual auto ResizeTarget(std::uint32_t targetIndex, PixelExtent extent)
        -> Result<RetirementObservation> = 0;
    [[nodiscard]] virtual auto ReleaseTarget(std::uint32_t targetIndex)
        -> Result<RetirementObservation> = 0;
    [[nodiscard]] virtual auto AddTarget(std::uint32_t targetIndex, ProbeWindow& window)
        -> Result<void> = 0;
    [[nodiscard]] virtual auto RecordRetirementCapabilityEvidence(ProbeEvidence& evidence)
        -> Result<void> = 0;
    [[nodiscard]] virtual auto FinalizeForValidation() -> Result<void> = 0;
    [[nodiscard]] virtual auto RecordEnvironment(ProbeEvidence& evidence) const -> Result<void> = 0;
    [[nodiscard]] virtual auto WriteDebugArtifacts(ProbeEvidence& evidence) const
        -> Result<void> = 0;
    [[nodiscard]] virtual auto CapabilityDecision() const -> std::string = 0;
    [[nodiscard]] virtual auto ValidationIssueCount() const noexcept -> std::uint32_t = 0;
};

[[nodiscard]] auto QueryDisplayTopology() -> Result<std::vector<DisplaySnapshot>>;
[[nodiscard]] auto RecordDisplayTopology(ProbeEvidence& evidence,
                                         std::span<const DisplaySnapshot> displays) -> Result<void>;

struct CapturedPixel {
    std::uint8_t red = 0;
    std::uint8_t green = 0;
    std::uint8_t blue = 0;
};

struct CapturedWindowFrame {
    PixelExtent extent;
    CapturedPixel centerPixel;
    std::uint64_t matchingPixelCount = 0;
    std::uint64_t totalPixelCount = 0;
};

[[nodiscard]] auto CaptureWindowCenterPixel(HWND window) -> Result<CapturedPixel>;
[[nodiscard]] auto CaptureWindowClientBmp(HWND window, const std::filesystem::path& outputPath,
                                          ProbeColor expected, std::uint8_t tolerance = 16)
    -> Result<CapturedWindowFrame>;
[[nodiscard]] auto PixelMatchesColor(CapturedPixel pixel, ProbeColor expected,
                                     std::uint8_t tolerance = 24) noexcept -> bool;
[[nodiscard]] auto IsBlackOrWhite(CapturedPixel pixel, std::uint8_t tolerance = 12) noexcept
    -> bool;

[[nodiscard]] auto ProbeColorForTarget(std::uint32_t targetIndex, std::uint64_t frameIndex) noexcept
    -> ProbeColor;
[[nodiscard]] auto ToString(PixelExtent extent) -> std::string;
[[nodiscard]] auto ToString(std::chrono::nanoseconds duration) -> std::string;
[[nodiscard]] auto ToString(bool value) -> std::string;
[[nodiscard]] auto Hex(std::int64_t value) -> std::string;

} // namespace duct::multi_window_probe
