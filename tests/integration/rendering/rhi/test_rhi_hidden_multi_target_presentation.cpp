#include "engine/platform/platform.h"
#include "engine/platform/window.h"
#include "engine/rendering/rhi/rhi_command_list.h"
#include "engine/rendering/rhi/rhi_config.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "tests/shared/rendering/required_validation_diagnostics_guard.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <thread>
#include <utility>
#include <variant>
#include <vector>

#if defined(_WIN32)
#include <Windows.h>
#include <dwmapi.h>
#ifdef CreateWindow
#undef CreateWindow
#endif
#endif

namespace {

#if defined(DUCT_RHI_MULTI_TARGET_TEST_BACKEND_VULKAN) ==                                          \
    defined(DUCT_RHI_MULTI_TARGET_TEST_BACKEND_D3D12)
#error "Select exactly one RHI multi-target certification backend"
#endif

#if defined(DUCT_RHI_MULTI_TARGET_TEST_BACKEND_VULKAN)
constexpr duct::rhi::Backend kBackend = duct::rhi::Backend::Vulkan;
constexpr const char* kBackendName = "Vulkan";
constexpr bool kEnableValidation = true;
constexpr duct::platform::WindowSurfaceIntent kSurfaceIntent =
    duct::platform::WindowSurfaceIntent::VulkanSurface;
#elif defined(DUCT_RHI_MULTI_TARGET_TEST_BACKEND_D3D12)
constexpr duct::rhi::Backend kBackend = duct::rhi::Backend::D3D12;
constexpr const char* kBackendName = "D3D12";
// The app-local Agility SDK supplies a version-matched debug layer, so this lifecycle gate can
// validate D3D12 without depending on the host's optional Graphics Tools component.
constexpr bool kEnableValidation = true;
constexpr duct::platform::WindowSurfaceIntent kSurfaceIntent =
    duct::platform::WindowSurfaceIntent::NativeHandleOnly;
#endif

constexpr std::uint32_t kWindowWidth = 640;
constexpr std::uint32_t kWindowHeight = 360;

[[nodiscard]] auto MakeCertificationError(std::string message) -> duct::Error {
    return duct::Error(duct::ErrorCode::InvalidData, std::move(message),
                       duct::ErrorSubsystem::Rendering);
}

[[nodiscard]] auto MakeUnavailableError(duct::rhi::PresentationUnavailableReason reason)
    -> duct::Error {
    switch (reason) {
    case duct::rhi::PresentationUnavailableReason::ZeroExtent:
        return MakeCertificationError("A hidden presentation target reported zero extent");
    case duct::rhi::PresentationUnavailableReason::NotReady:
        return MakeCertificationError("A hidden presentation target was not ready");
    case duct::rhi::PresentationUnavailableReason::OutOfDate:
        return MakeCertificationError("A hidden presentation target was out of date");
    case duct::rhi::PresentationUnavailableReason::Occluded:
        return MakeCertificationError("A hidden presentation target was classified as occluded");
    case duct::rhi::PresentationUnavailableReason::SurfaceLost:
        return MakeCertificationError("A hidden presentation target lost its surface");
    }
    return MakeCertificationError("A hidden presentation target reported an unknown state");
}

[[nodiscard]] auto MakeNotPresentedError(duct::rhi::NotPresentedReason reason) -> duct::Error {
    switch (reason) {
    case duct::rhi::NotPresentedReason::OutOfDate:
        return MakeCertificationError("A submitted hidden target became out of date");
    case duct::rhi::NotPresentedReason::Occluded:
        return MakeCertificationError("A submitted hidden target was classified as occluded");
    case duct::rhi::NotPresentedReason::SurfaceLost:
        return MakeCertificationError("A submitted hidden target lost its surface");
    case duct::rhi::NotPresentedReason::StillDrawing:
        return MakeCertificationError("A submitted hidden target was still drawing");
    }
    return MakeCertificationError("A submitted hidden target reported an unknown outcome");
}

class RhiHiddenMultiTargetPresentationTest : public testing::Test {
  protected:
    void TearDown() override {
        if (device_ == nullptr) {
            windows_.clear();
            platform_.reset();
            return;
        }

        device_->WaitIdle();
        bool followersRetired = true;
        if (targets_.size() > 1U) {
            followersRetired = RetireTargets(
                std::span<const duct::rhi::PresentationTargetHandle>{targets_}.subspan(1U),
                "followers");
        }
        if (followersRetired && !targets_.empty()) {
            (void)RetireTargets(
                std::span<const duct::rhi::PresentationTargetHandle>{targets_}.first(1U),
                "primary");
        }

        targets_.clear();
        device_.reset();

        ASSERT_NE(validationDiagnostics_, nullptr);
        const auto report = validationDiagnostics_->CaptureReport();
        EXPECT_TRUE(report.finalized);
        EXPECT_EQ(report.requestedPolicy, duct::rhi::ValidationPolicy::Required);
        EXPECT_TRUE(duct::tests::rendering::HasRequiredValidationFacilities(report, kBackend));
        EXPECT_TRUE(report.IsClean())
            << duct::tests::rendering::FormatValidationDiagnosticsReport(report);
        validationDiagnostics_.reset();

        windows_.clear();
        platform_.reset();
    }

    [[nodiscard]] auto RetireTargets(std::span<const duct::rhi::PresentationTargetHandle> targets,
                                     const char* stage) -> bool {
        std::vector<duct::rhi::PresentationTargetRetirementTicket> tickets;
        tickets.reserve(targets.size());
        for (const auto target : targets) {
            auto release = device_->ReleasePresentationTarget(target);
            if (release.IsErr()) {
                ADD_FAILURE() << "ReleasePresentationTarget failed during " << kBackendName
                              << " certification " << stage
                              << " teardown: " << release.GetError().Message();
                continue;
            }
            tickets.push_back(release.Unwrap());
        }

        if (tickets.size() != targets.size()) {
            return false;
        }
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{5};
        std::uint32_t retiredTicketCount = 0;
        for (;;) {
            auto service = device_->ServicePresentationRetirements(
                duct::rhi::PresentationRetirementServiceMode::AllowPresentQueueDrain);
            if (service.IsErr()) {
                ADD_FAILURE() << "Presentation retirement service failed during " << kBackendName
                              << " certification " << stage
                              << " teardown: " << service.GetError().Message();
                return false;
            }
            retiredTicketCount += service.Unwrap().retiredTicketCount;

            bool allRetired = true;
            for (const auto ticket : tickets) {
                auto retired = device_->IsPresentationTargetRetired(ticket);
                if (retired.IsErr()) {
                    ADD_FAILURE() << "Presentation retirement query failed during " << kBackendName
                                  << " certification " << stage
                                  << " teardown: " << retired.GetError().Message();
                    return false;
                }
                allRetired = allRetired && retired.Unwrap();
            }
            if (allRetired) {
                break;
            }
            if (std::chrono::steady_clock::now() >= deadline) {
                ADD_FAILURE() << "Presentation retirement timed out during " << kBackendName
                              << " certification " << stage << " teardown";
                return false;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds{1});
        }
        if (retiredTicketCount != tickets.size()) {
            ADD_FAILURE() << "Presentation retirement count did not match released " << stage
                          << " targets during " << kBackendName << " certification teardown";
            return false;
        }
        return true;
    }

    [[nodiscard]] auto Initialize(std::uint32_t targetCount, bool transparentFollowers = false)
        -> duct::Result<void> {
        if (targetCount == 0U) {
            return duct::Result<void>::Err(
                MakeCertificationError("Certification requires at least one target"));
        }

        auto platform = duct::platform::Platform::Create(
            duct::platform::InitDesc{.appName = "Duct RHI Hidden Certification"});
        if (platform.IsErr()) {
            return duct::Result<void>::Err(std::move(platform).TakeError());
        }
        platform_.emplace(std::move(platform).Unwrap());

        windows_.reserve(targetCount);
        for (std::uint32_t index = 0; index < targetCount; ++index) {
            auto window = platform_->CreateWindow(duct::platform::WindowDesc{
                .title = "Duct RHI Hidden Presentation Target",
                .width = kWindowWidth,
                .height = kWindowHeight,
                .resizable = false,
                .surfaceIntent = kSurfaceIntent,
                .transparentFramebuffer = transparentFollowers && index != 0U,
                .chromeMode = transparentFollowers
                                  ? duct::platform::WindowChromeMode::Borderless
                                  : duct::platform::WindowChromeMode::NativeDecorated,
                .initialVisibility = duct::platform::WindowInitialVisibility::Deferred,
            });
            if (window.IsErr()) {
                return duct::Result<void>::Err(std::move(window).TakeError());
            }
            windows_.push_back(std::move(window).Unwrap());
        }

        auto hidden = RequireAllWindowsHidden("after native creation");
        if (hidden.IsErr()) {
            return hidden;
        }

        auto polled = platform_->PollEvents();
        if (polled.IsErr()) {
            return duct::Result<void>::Err(std::move(polled).TakeError());
        }

        duct::rhi::Config config;
        config.preferredBackend = kBackend;
        config.validationPolicy = kEnableValidation ? duct::rhi::ValidationPolicy::Required
                                                    : duct::rhi::ValidationPolicy::Disabled;
        config.enableDebugLabels = true;
        config.maxFramesInFlight = 2;
        auto device = duct::rhi::CreateDevice(config, windows_.front());
        if (device.IsErr()) {
            return duct::Result<void>::Err(std::move(device).TakeError());
        }

        auto created = std::move(device).Unwrap();
        device_ = std::move(created.device);
        targets_.push_back(created.primaryPresentationTarget);
        if (device_ == nullptr || device_->GetBackend() != kBackend) {
            return duct::Result<void>::Err(
                MakeCertificationError("RHI factory returned the wrong backend"));
        }

        validationDiagnostics_ = device_->GetValidationDiagnostics();
        if (validationDiagnostics_ == nullptr) {
            return duct::Result<void>::Err(MakeCertificationError(
                std::string(kBackendName) + " device did not expose validation diagnostics"));
        }
        const auto validationReport = validationDiagnostics_->CaptureReport();
        if (validationReport.finalized ||
            validationReport.requestedPolicy != duct::rhi::ValidationPolicy::Required ||
            !duct::tests::rendering::HasRequiredValidationFacilities(validationReport, kBackend)) {
            return duct::Result<void>::Err(
                MakeCertificationError(std::string(kBackendName) +
                                       " Required validation facilities were not fully activated"));
        }

        for (std::uint32_t index = 1; index < targetCount; ++index) {
            auto target = device_->CreatePresentationTarget(
                windows_[index], duct::rhi::PresentationTargetDesc{
                                     .preferredPresentMode = duct::rhi::PresentMode::Fifo,
                                     .pacingRole = duct::rhi::PresentationPacingRole::Follower,
                                     .debugName = "RHI hidden follower " + std::to_string(index),
                                 });
            if (target.IsErr()) {
                return duct::Result<void>::Err(std::move(target).TakeError());
            }
            targets_.push_back(target.Unwrap());
        }

        for (std::size_t index = 0; index < targets_.size(); ++index) {
            auto info = device_->GetPresentationTargetInfo(targets_[index]);
            if (info.IsErr()) {
                return duct::Result<void>::Err(std::move(info).TakeError());
            }
            const auto& value = info.Unwrap();
            const auto expectedRole = index == 0U
                                          ? duct::rhi::PresentationPacingRole::PrimaryFramePacer
                                          : duct::rhi::PresentationPacingRole::Follower;
            if (value.windowId != windows_[index].Id() || value.width == 0U || value.height == 0U ||
                value.colorFormat == duct::rhi::Format::Undefined ||
                value.pacingRole != expectedRole) {
                return duct::Result<void>::Err(MakeCertificationError(
                    "Presentation target metadata did not match its hidden native window"));
            }
        }

        return RequireAllWindowsHidden("after presentation target creation");
    }

    [[nodiscard]] auto SubmitOneCommonPresentationBatch(bool requireAllWindowsHidden = true,
                                                        bool waitForCompletion = true)
        -> duct::Result<void> {
        // Match the product frame loop: show/move messages must reach the window owner before
        // submitting the next image. GPU completion alone does not service native window events.
        auto polled = platform_->PollEvents();
        if (polled.IsErr()) {
            return duct::Result<void>::Err(std::move(polled).TakeError());
        }
        std::vector<duct::rhi::PresentationTargetRequest> requests;
        requests.reserve(targets_.size());
        for (const auto target : targets_) {
            requests.push_back(duct::rhi::PresentationTargetRequest{.target = target});
        }

        auto begin = device_->BeginPresentationBatch(requests);
        if (begin.IsErr()) {
            return duct::Result<void>::Err(std::move(begin).TakeError());
        }

        auto beginOutcome = std::move(begin).Unwrap();
        auto* active = std::get_if<duct::rhi::PresentationBatchActive>(&beginOutcome);
        if (active == nullptr) {
            auto inactive = std::get<duct::rhi::PresentationBatchInactive>(std::move(beginOutcome));
            if (!inactive.failed.empty()) {
                return duct::Result<void>::Err(std::move(inactive.failed.front().failure));
            }
            if (!inactive.unavailable.empty()) {
                return duct::Result<void>::Err(
                    MakeUnavailableError(inactive.unavailable.front().reason));
            }
            return duct::Result<void>::Err(MakeCertificationError(
                "Presentation batch was inactive without a target-local reason"));
        }

        auto abortWith = [this, active](duct::Error failure) -> duct::Result<void> {
            auto abort = device_->AbortPresentationBatch(std::move(active->batch));
            if (abort.IsErr()) {
                failure = std::move(failure).WithRelated(
                    std::move(abort).TakeError().WithContext("aborting certification batch"));
            }
            return duct::Result<void>::Err(std::move(failure));
        };

        if (active->acquired.size() != targets_.size() || !active->unavailable.empty() ||
            !active->failed.empty() || active->frame.framesInFlight == 0U ||
            active->frame.frameSerial == 0U) {
            return abortWith(MakeCertificationError(
                "Presentation batch did not acquire the complete requested target set"));
        }

        std::vector<bool> acquiredTargets(targets_.size(), false);
        std::vector<std::pair<std::uint32_t, std::uint32_t>> acquiredExtents(targets_.size());
        for (const auto& acquired : active->acquired) {
            const auto target = std::find(targets_.begin(), targets_.end(), acquired.target);
            if (target == targets_.end()) {
                return abortWith(MakeCertificationError(
                    "Presentation batch acquired a target that was not requested"));
            }
            const auto index = static_cast<std::size_t>(target - targets_.begin());
            if (acquiredTargets[index]) {
                return abortWith(
                    MakeCertificationError("Presentation batch acquired a target more than once"));
            }
            if (acquired.info.width == 0U || acquired.info.height == 0U ||
                acquired.info.colorFormat == duct::rhi::Format::Undefined) {
                return abortWith(MakeCertificationError(
                    "Presentation batch returned invalid acquired target metadata"));
            }
            acquiredTargets[index] = true;
            acquiredExtents[index] = {acquired.info.width, acquired.info.height};
        }

        auto commandList = device_->BeginCommandList();
        if (commandList.IsErr()) {
            return abortWith(std::move(commandList).TakeError());
        }
        auto* commands = commandList.Unwrap();
        if (commands == nullptr) {
            return abortWith(MakeCertificationError("RHI returned a null command list"));
        }

        auto commandBegin = commands->Begin();
        if (commandBegin.IsErr()) {
            return abortWith(std::move(commandBegin).TakeError());
        }

        for (std::size_t index = 0; index < active->acquired.size(); ++index) {
            const auto& acquired = active->acquired[index];
            duct::rhi::RenderingInfo renderingInfo{};
            renderingInfo.colorAttachment.target.kind =
                duct::rhi::RenderingAttachmentTargetKind::PresentationTarget;
            renderingInfo.colorAttachment.target.presentationTarget = acquired.target;
            renderingInfo.colorAttachment.format = acquired.info.colorFormat;
            renderingInfo.colorAttachment.clearColor = duct::rhi::ClearColor{
                0.05F + static_cast<float>(index) * 0.04F, 0.10F, 0.18F, 1.0F};
            if (index != 0U && followerClear_.has_value()) {
                renderingInfo.colorAttachment.clearColor = *followerClear_;
            }
            renderingInfo.colorAttachment.loadOp = duct::rhi::LoadOp::Clear;
            renderingInfo.colorAttachment.storeOp = duct::rhi::StoreOp::Store;
            renderingInfo.colorAttachment.finalState = duct::rhi::ResourceState::Present;
            renderingInfo.renderWidth = acquired.info.width;
            renderingInfo.renderHeight = acquired.info.height;

            auto renderingBegin = commands->BeginRendering(renderingInfo);
            if (renderingBegin.IsErr()) {
                return abortWith(std::move(renderingBegin).TakeError());
            }
            auto renderingEnd = commands->EndRendering();
            if (renderingEnd.IsErr()) {
                return abortWith(std::move(renderingEnd).TakeError());
            }
        }

        auto commandEnd = commands->End();
        if (commandEnd.IsErr()) {
            return abortWith(std::move(commandEnd).TakeError());
        }

        const auto frame = active->frame;
        const auto progressBeforeSubmit = device_->GetLastSubmittedGpuProgress();
        auto submitted = device_->SubmitAndPresent(std::move(active->batch), *commands);
        if (submitted.IsErr()) {
            return duct::Result<void>::Err(std::move(submitted).TakeError());
        }

        auto submitOutcome = std::move(submitted).Unwrap();
        if (auto* untrackable = std::get_if<duct::rhi::UntrackableSubmission>(&submitOutcome)) {
            return duct::Result<void>::Err(std::move(*untrackable).TakeError());
        }
        auto tracked = std::get<duct::rhi::SubmittedPresentationBatch>(std::move(submitOutcome));
        if (!tracked.Progress().IsValid() || tracked.Progress() <= progressBeforeSubmit ||
            tracked.TargetOutcomes().size() != targets_.size()) {
            return duct::Result<void>::Err(MakeCertificationError(
                "Submitted batch did not report one valid common progress value and a complete "
                "target outcome set"));
        }
        const auto submittedProgress = tracked.Progress();

        std::vector<bool> presentedTargets(targets_.size(), false);
        for (auto& outcome : std::move(tracked).TakeTargetOutcomes()) {
            if (auto* presented = std::get_if<duct::rhi::PresentedTarget>(&outcome)) {
                const auto target = std::find(targets_.begin(), targets_.end(), presented->target);
                if (target == targets_.end()) {
                    return duct::Result<void>::Err(MakeCertificationError(
                        "SubmitAndPresent reported an outcome for an unknown target"));
                }
                const auto index = static_cast<std::size_t>(target - targets_.begin());
                if (presentedTargets[index] || presented->width != acquiredExtents[index].first ||
                    presented->height != acquiredExtents[index].second) {
                    return duct::Result<void>::Err(MakeCertificationError(
                        "SubmitAndPresent reported an invalid Presented target fact"));
                }
                presentedTargets[index] = true;
                continue;
            }
            if (auto* notPresented = std::get_if<duct::rhi::NotPresentedTarget>(&outcome)) {
                return duct::Result<void>::Err(MakeNotPresentedError(notPresented->reason));
            }
            auto* failed = std::get_if<duct::rhi::FailedPresentationTarget>(&outcome);
            if (failed == nullptr) {
                return duct::Result<void>::Err(
                    MakeCertificationError("SubmitAndPresent returned an unknown target outcome"));
            }
            return duct::Result<void>::Err(std::move(failed->failure));
        }
        if (!std::all_of(presentedTargets.begin(), presentedTargets.end(),
                         [](bool presented) { return presented; })) {
            return duct::Result<void>::Err(MakeCertificationError(
                "SubmitAndPresent omitted a requested target from the Presented fact set"));
        }

        if (waitForCompletion) {
            auto completed = device_->WaitForFrameCompletion(frame);
            if (completed.IsErr()) {
                return duct::Result<void>::Err(std::move(completed).TakeError());
            }
            if (!device_->IsGpuProgressRetired(submittedProgress)) {
                return duct::Result<void>::Err(MakeCertificationError(
                    "Frame completion returned before common GPU progress retired"));
            }
        }

        if (requireAllWindowsHidden) {
            return RequireAllWindowsHidden("after SubmitAndPresent");
        }
        return duct::Result<void>::Ok();
    }

    [[nodiscard]] auto RequireAllWindowsHidden(const char* stage) const -> duct::Result<void> {
        for (const auto& window : windows_) {
            auto visible = window.IsVisible();
            if (visible.IsErr()) {
                return duct::Result<void>::Err(std::move(visible).TakeError());
            }
            if (visible.Unwrap()) {
                return duct::Result<void>::Err(MakeCertificationError(
                    std::string("Certification window became visible ") + stage));
            }
        }
        return duct::Result<void>::Ok();
    }

    std::optional<duct::platform::Platform> platform_;
    std::optional<duct::rhi::ClearColor> followerClear_;
    std::vector<duct::platform::Window> windows_;
    std::unique_ptr<duct::rhi::Device> device_;
    duct::rhi::ValidationDiagnosticsHandle validationDiagnostics_;
    std::vector<duct::rhi::PresentationTargetHandle> targets_;
};

TEST_F(RhiHiddenMultiTargetPresentationTest, TransparentFollowerPresentsAndRetires) {
    auto initialized = Initialize(2U, true);
    ASSERT_TRUE(initialized.IsOk()) << initialized.GetError().Message();
    auto transparent = windows_[1].HasTransparentFramebuffer();
    ASSERT_TRUE(transparent.IsOk());
    EXPECT_TRUE(transparent.Unwrap());
    followerClear_ = duct::rhi::ClearColor{0.0F, 0.0F, 0.0F, 0.0F};
    for (int frame = 0; frame < 4; ++frame) {
        auto rendered = SubmitOneCommonPresentationBatch();
        ASSERT_TRUE(rendered.IsOk()) << rendered.GetError().Message();
    }
}

#if defined(_WIN32)
[[nodiscard]] auto DesktopPixel(int x, int y) -> COLORREF {
    HDC screen = GetDC(nullptr);
    if (screen == nullptr) {
        return CLR_INVALID;
    }
    const COLORREF pixel = GetPixel(screen, x, y);
    ReleaseDC(nullptr, screen);
    return pixel;
}

TEST_F(RhiHiddenMultiTargetPresentationTest,
       TransparentFollowerClearsAndMovesWithoutDesktopResidue) {
    auto initialized = Initialize(2U, true);
    ASSERT_TRUE(initialized.IsOk()) << initialized.GetError().Message();
    const auto renderUntil = [this](int x, int y, auto matches) -> COLORREF {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{2};
        COLORREF actual = CLR_INVALID;
        do {
            // Keep the visible frame loop running until the compositor consumes the image.
            // A fixed number of fast submissions followed by sleeping does not prove visibility.
            auto rendered = SubmitOneCommonPresentationBatch(false);
            EXPECT_TRUE(rendered.IsOk()) << rendered.GetError().Message();
            if (rendered.IsErr()) {
                return CLR_INVALID;
            }
            EXPECT_TRUE(SUCCEEDED(DwmFlush()));
            actual = DesktopPixel(x, y);
            if (actual != CLR_INVALID && matches(actual)) {
                return actual;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds{10});
        } while (std::chrono::steady_clock::now() < deadline);
        return actual;
    };
    // The overlay must remain above its backing window, as an owned auxiliary viewport does.
    ASSERT_TRUE(windows_[1].SetParent(windows_[0].Id()).IsOk());
    for (auto& window : windows_) {
        ASSERT_TRUE(window.SetPosition({200, 200}).IsOk());
        ASSERT_TRUE(window.SetAlwaysOnTop(true).IsOk());
    }
    followerClear_ = duct::rhi::ClearColor{0.0F, 0.0F, 0.0F, 0.0F};
    auto prepared = SubmitOneCommonPresentationBatch();
    ASSERT_TRUE(prepared.IsOk()) << prepared.GetError().Message();
    ASSERT_TRUE(windows_[0].Show(duct::platform::WindowShowActivation::NoActivate).IsOk());
    // sRGB encoding of the primary clear (0.05, 0.10, 0.18).
    const COLORREF background = RGB(63, 89, 118);
    const auto isBackground = [background](COLORREF pixel) { return pixel == background; };
    ASSERT_EQ(renderUntil(240, 260, isBackground), background);
    ASSERT_TRUE(windows_[1].Show(duct::platform::WindowShowActivation::NoActivate).IsOk());
    EXPECT_EQ(renderUntil(240, 260, isBackground), background);

    followerClear_ = duct::rhi::ClearColor{0.25F, 0.0F, 0.0F, 0.5F};
    const auto isOverlay = [background](COLORREF pixel) {
        return (pixel & 0xFFU) > (background & 0xFFU) &&
               ((pixel >> 8U) & 0xFFU) < ((background >> 8U) & 0xFFU) &&
               ((pixel >> 16U) & 0xFFU) < ((background >> 16U) & 0xFFU);
    };
    const COLORREF overlay = renderUntil(240, 260, isOverlay);
    ASSERT_NE(overlay, CLR_INVALID);
    EXPECT_GT(((overlay >> 0U) & 0xFFU), ((background >> 0U) & 0xFFU));
    EXPECT_LT(((overlay >> 8U) & 0xFFU), ((background >> 8U) & 0xFFU));
    EXPECT_LT(((overlay >> 16U) & 0xFFU), ((background >> 16U) & 0xFFU));

    ASSERT_TRUE(windows_[1].SetPosition({400, 200}).IsOk());
    EXPECT_EQ(renderUntil(240, 260, isBackground), background);
    EXPECT_EQ(renderUntil(440, 260, [overlay](COLORREF pixel) { return pixel == overlay; }),
              overlay);
    followerClear_ = duct::rhi::ClearColor{0.0F, 0.0F, 0.0F, 0.0F};
    EXPECT_EQ(renderUntil(440, 260, isBackground), background);
}
#endif

TEST_F(RhiHiddenMultiTargetPresentationTest, OneTargetUsesOneTrackedHiddenPresentationBatch) {
    auto initialized = Initialize(1U);
    ASSERT_TRUE(initialized.IsOk()) << initialized.GetError().Message();

    auto submitted = SubmitOneCommonPresentationBatch();
    ASSERT_TRUE(submitted.IsOk()) << submitted.GetError().Message();
}

TEST_F(RhiHiddenMultiTargetPresentationTest, FourTargetsUseOneTrackedHiddenPresentationBatch) {
    auto initialized = Initialize(4U);
    ASSERT_TRUE(initialized.IsOk()) << initialized.GetError().Message();

    auto submitted = SubmitOneCommonPresentationBatch();
    ASSERT_TRUE(submitted.IsOk()) << submitted.GetError().Message();
}

TEST_F(RhiHiddenMultiTargetPresentationTest, ZeroExtentFollowerDoesNotBlockPrimaryAndCanRecover) {
    ASSERT_TRUE(Initialize(2U).IsOk());
    ASSERT_TRUE(SubmitOneCommonPresentationBatch().IsOk());
    ASSERT_TRUE(device_->NotifyPresentationTargetExtentChanged(targets_[1], 0, 0).IsOk());
    const std::array requests{duct::rhi::PresentationTargetRequest{.target = targets_[0]},
                              duct::rhi::PresentationTargetRequest{.target = targets_[1]}};
    auto begin = device_->BeginPresentationBatch(requests);
    ASSERT_TRUE(begin.IsOk()) << begin.GetError().Message();
    auto outcome = std::move(begin).Unwrap();
    auto* active = std::get_if<duct::rhi::PresentationBatchActive>(&outcome);
    ASSERT_NE(active, nullptr);
    EXPECT_EQ(active->acquired.size(), 1U);
    EXPECT_EQ(active->unavailable.size(), 1U);
    EXPECT_TRUE(active->failed.empty());
    if (!active->acquired.empty()) {
        EXPECT_EQ(active->acquired.front().target, targets_[0]);
    }
    if (!active->unavailable.empty()) {
        EXPECT_EQ(active->unavailable.front().target, targets_[1]);
        EXPECT_EQ(active->unavailable.front().reason,
                  duct::rhi::PresentationUnavailableReason::ZeroExtent);
    }
    const auto frame = active->frame;
    ASSERT_TRUE(device_->AbortPresentationBatch(std::move(active->batch)).IsOk());
    ASSERT_TRUE(device_->WaitForFrameCompletion(frame).IsOk());
    ASSERT_TRUE(
        device_->NotifyPresentationTargetExtentChanged(targets_[1], kWindowWidth, kWindowHeight)
            .IsOk());
    auto recovered = SubmitOneCommonPresentationBatch();
    ASSERT_TRUE(recovered.IsOk()) << recovered.GetError().Message();
}

TEST_F(RhiHiddenMultiTargetPresentationTest,
       RejectedSubmissionReleasesAcquiredTargetsForNextBatch) {
    ASSERT_TRUE(Initialize(2U).IsOk());
    const std::array requests{duct::rhi::PresentationTargetRequest{.target = targets_[0]},
                              duct::rhi::PresentationTargetRequest{.target = targets_[1]}};
    auto begin = device_->BeginPresentationBatch(requests);
    ASSERT_TRUE(begin.IsOk()) << begin.GetError().Message();
    auto outcome = std::move(begin).Unwrap();
    auto* active = std::get_if<duct::rhi::PresentationBatchActive>(&outcome);
    ASSERT_NE(active, nullptr);
    ASSERT_EQ(active->acquired.size(), 2U);
    auto commands = device_->BeginCommandList();
    ASSERT_TRUE(commands.IsOk()) << commands.GetError().Message();
    ASSERT_TRUE(commands.Unwrap()->Begin().IsOk());
    // Submitting before End is rejected, but acquired images still need abort synchronization.
    auto rejected = device_->SubmitAndPresent(std::move(active->batch), *commands.Unwrap());
    ASSERT_TRUE(rejected.IsErr());
    EXPECT_EQ(rejected.GetError().Code(), duct::ErrorCode::InvalidState);
    auto recovered = SubmitOneCommonPresentationBatch();
    ASSERT_TRUE(recovered.IsOk()) << recovered.GetError().Message();
}

TEST_F(RhiHiddenMultiTargetPresentationTest,
       RepeatedFollowerResizeKeepsPrimaryActiveAndRetiresOldGenerations) {
    auto initialized = Initialize(2U);
    ASSERT_TRUE(initialized.IsOk()) << initialized.GetError().Message();

    auto initialFrame = SubmitOneCommonPresentationBatch();
    ASSERT_TRUE(initialFrame.IsOk()) << initialFrame.GetError().Message();

    constexpr std::uint32_t kResizeCycles = 12U;
    for (std::uint32_t cycle = 0; cycle < kResizeCycles; ++cycle) {
        const std::uint32_t width = kWindowWidth + 16U + cycle;
        const std::uint32_t height = kWindowHeight + 8U + cycle;
        auto notified = device_->NotifyPresentationTargetExtentChanged(targets_[1], width, height);
        ASSERT_TRUE(notified.IsOk()) << "cycle=" << cycle << ' ' << notified.GetError().Message();

        const std::array requests{
            duct::rhi::PresentationTargetRequest{.target = targets_[0]},
            duct::rhi::PresentationTargetRequest{.target = targets_[1]},
        };
        auto begin = device_->BeginPresentationBatch(requests);
        ASSERT_TRUE(begin.IsOk()) << "cycle=" << cycle << ' ' << begin.GetError().Message();
        auto outcome = std::move(begin).Unwrap();
        auto* active = std::get_if<duct::rhi::PresentationBatchActive>(&outcome);
        ASSERT_NE(active, nullptr) << "cycle=" << cycle;
        ASSERT_TRUE(active->failed.empty()) << "cycle=" << cycle;
        ASSERT_TRUE(std::any_of(active->acquired.begin(), active->acquired.end(),
                                [this](const duct::rhi::AcquiredPresentationTarget& acquired) {
                                    return acquired.target == targets_[0];
                                }))
            << "cycle=" << cycle << " primary target stalled behind follower resize";
        for (const auto& unavailable : active->unavailable) {
            EXPECT_EQ(unavailable.target, targets_[1]) << "cycle=" << cycle;
            EXPECT_EQ(unavailable.reason, duct::rhi::PresentationUnavailableReason::NotReady)
                << "cycle=" << cycle;
        }

        const auto frame = active->frame;
        auto aborted = device_->AbortPresentationBatch(std::move(active->batch));
        ASSERT_TRUE(aborted.IsOk()) << "cycle=" << cycle << ' ' << aborted.GetError().Message();
        auto completed = device_->WaitForFrameCompletion(frame);
        ASSERT_TRUE(completed.IsOk()) << "cycle=" << cycle << ' ' << completed.GetError().Message();

        auto serviced = device_->ServicePresentationRetirements(
            duct::rhi::PresentationRetirementServiceMode::AllowPresentQueueDrain);
        ASSERT_TRUE(serviced.IsOk()) << "cycle=" << cycle << ' ' << serviced.GetError().Message();
        EXPECT_EQ(serviced.Unwrap().retiredTicketCount, 0U) << "cycle=" << cycle;

        auto resizedFrame = SubmitOneCommonPresentationBatch();
        ASSERT_TRUE(resizedFrame.IsOk())
            << "cycle=" << cycle << ' ' << resizedFrame.GetError().Message();
    }
}

TEST_F(RhiHiddenMultiTargetPresentationTest,
       RepeatedVisibleFollowerCreatePresentRetireRemainsTrackable) {
    auto initialized = Initialize(1U);
    ASSERT_TRUE(initialized.IsOk()) << initialized.GetError().Message();

    constexpr std::uint32_t kLifecycleCycles = 20U;
    constexpr std::uint32_t kVisibleFramesPerCycle = 4U;
    for (std::uint32_t cycle = 0; cycle < kLifecycleCycles; ++cycle) {
        auto window = platform_->CreateWindow(duct::platform::WindowDesc{
            .title = "Duct RHI Repeated Follower",
            .width = kWindowWidth,
            .height = kWindowHeight,
            .resizable = false,
            .surfaceIntent = kSurfaceIntent,
            .initialVisibility = duct::platform::WindowInitialVisibility::Deferred,
        });
        ASSERT_TRUE(window.IsOk()) << "cycle=" << cycle << ' ' << window.GetError().Message();
        windows_.push_back(std::move(window).Unwrap());

        auto polled = platform_->PollEvents();
        ASSERT_TRUE(polled.IsOk()) << "cycle=" << cycle << ' ' << polled.GetError().Message();

        auto target = device_->CreatePresentationTarget(
            windows_.back(), duct::rhi::PresentationTargetDesc{
                                 .preferredPresentMode = duct::rhi::PresentMode::Fifo,
                                 .pacingRole = duct::rhi::PresentationPacingRole::Follower,
                                 .debugName = "RHI repeated follower " + std::to_string(cycle),
                             });
        ASSERT_TRUE(target.IsOk()) << "cycle=" << cycle << ' ' << target.GetError().Message();
        targets_.push_back(target.Unwrap());

        auto firstPresented = SubmitOneCommonPresentationBatch(true, false);
        ASSERT_TRUE(firstPresented.IsOk())
            << "cycle=" << cycle << " first-present " << firstPresented.GetError().Message();

        auto shown = windows_.back().Show(duct::platform::WindowShowActivation::NoActivate);
        ASSERT_TRUE(shown.IsOk()) << "cycle=" << cycle << ' ' << shown.GetError().Message();
        polled = platform_->PollEvents();
        ASSERT_TRUE(polled.IsOk()) << "cycle=" << cycle << ' ' << polled.GetError().Message();

        for (std::uint32_t frame = 0; frame < kVisibleFramesPerCycle; ++frame) {
            auto submitted = SubmitOneCommonPresentationBatch(false, false);
            ASSERT_TRUE(submitted.IsOk()) << "cycle=" << cycle << " visible-frame=" << frame << ' '
                                          << submitted.GetError().Message();
        }

        const auto follower = targets_.back();
        const bool retired = RetireTargets(
            std::span<const duct::rhi::PresentationTargetHandle>{&follower, 1U}, "follower cycle");
        if (retired) {
            targets_.pop_back();
            windows_.pop_back();
        }
        ASSERT_TRUE(retired) << "cycle=" << cycle;

        polled = platform_->PollEvents();
        ASSERT_TRUE(polled.IsOk()) << "cycle=" << cycle << ' ' << polled.GetError().Message();
    }
}

} // namespace
