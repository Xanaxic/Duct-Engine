#include "editor_startup_session_internal.h"

#include "editor-app/app/bootstrap/editor_startup_gates.h"

#include "engine/core/core.h"
#include "engine/core/error/error_code.h"

#include <cstddef>
#include <limits>
#include <memory>
#include <new>
#include <numeric>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <variant>
#include <vector>

namespace duct::editor {
namespace detail {

struct StartupProductModelControl final {
    std::string brand;
    std::string action;
    std::string subject;
    std::string version;
};

namespace {

struct StartupGateText final {
    app::StartupGateId id;
    std::string text;
};

[[nodiscard]] auto ResolveAction(StartupLaunchSource launchSource) -> Result<std::string> {
    switch (launchSource) {
    case StartupLaunchSource::ProjectManager:
        return Result<std::string>::Ok("OPENING PROJECT");
    case StartupLaunchSource::CommandLine:
        return Result<std::string>::Ok("STARTING EDITOR");
    }
    return Result<std::string>::Err(Error(
        ErrorCode::InvalidData, "Editor startup launch source is invalid", ErrorSubsystem::Editor));
}

[[nodiscard]] auto BuildGateTexts(std::span<const app::StartupGateSpec> productPlan)
    -> Result<std::vector<StartupGateText>> {
    auto catalogValidation = ValidateStartupTextCatalog(productPlan);
    if (catalogValidation.IsErr()) {
        return Result<std::vector<StartupGateText>>::Err(std::move(catalogValidation).TakeError());
    }
    if (productPlan.size() > std::numeric_limits<std::uint32_t>::max()) {
        return Result<std::vector<StartupGateText>>::Err(
            Error(ErrorCode::InvalidData, "Editor startup plan exceeds snapshot gate capacity",
                  ErrorSubsystem::Editor));
    }

    std::vector<StartupGateText> gateTexts;
    gateTexts.reserve(productPlan.size());
    for (const app::StartupGateSpec& gate : productPlan) {
        auto text = FindStartupText(gate.id);
        if (text.IsErr()) {
            return Result<std::vector<StartupGateText>>::Err(std::move(text).TakeError());
        }
        gateTexts.push_back(StartupGateText{
            .id = gate.id,
            .text = std::string(text.Unwrap()),
        });
    }
    return Result<std::vector<StartupGateText>>::Ok(std::move(gateTexts));
}

struct PresentationProgress final {
    std::uint64_t numerator;
    std::uint64_t denominator;
    bool activityWithinCurrentGate;
};

// Computes (multiplier * multiplicand + addend) / divisor exactly with three 32-bit limbs. This
// keeps the product portable across MSVC/GCC/Clang without relying on a non-standard uint128 type.
[[nodiscard]] auto DivideMulAddBy32(std::uint32_t multiplier, std::uint64_t multiplicand,
                                    std::uint64_t addend, std::uint32_t divisor)
    -> Result<std::uint64_t> {
    constexpr std::uint64_t kLimbMask = 0xffff'ffffULL;
    const std::uint64_t lowProduct =
        static_cast<std::uint64_t>(multiplier) * (multiplicand & kLimbMask);
    std::uint32_t limb0 = static_cast<std::uint32_t>(lowProduct);
    const std::uint64_t highProduct =
        static_cast<std::uint64_t>(multiplier) * (multiplicand >> 32U) + (lowProduct >> 32U);
    std::uint32_t limb1 = static_cast<std::uint32_t>(highProduct);
    std::uint32_t limb2 = static_cast<std::uint32_t>(highProduct >> 32U);

    const std::uint64_t lowSum = static_cast<std::uint64_t>(limb0) + (addend & kLimbMask);
    limb0 = static_cast<std::uint32_t>(lowSum);
    const std::uint64_t middleSum =
        static_cast<std::uint64_t>(limb1) + (addend >> 32U) + (lowSum >> 32U);
    limb1 = static_cast<std::uint32_t>(middleSum);
    const std::uint64_t highSum = static_cast<std::uint64_t>(limb2) + (middleSum >> 32U);
    if (highSum > kLimbMask || divisor == 0) {
        return Result<std::uint64_t>::Err(
            Error(ErrorCode::InvalidData, "Editor startup progress wide division invariant failed",
                  ErrorSubsystem::Editor));
    }
    limb2 = static_cast<std::uint32_t>(highSum);

    std::uint64_t remainder = 0;
    const auto divideLimb = [&](std::uint32_t limb) -> std::uint32_t {
        const std::uint64_t current = (remainder << 32U) | limb;
        const std::uint32_t quotient = static_cast<std::uint32_t>(current / divisor);
        remainder = current % divisor;
        return quotient;
    };
    const std::uint32_t quotient2 = divideLimb(limb2);
    const std::uint32_t quotient1 = divideLimb(limb1);
    const std::uint32_t quotient0 = divideLimb(limb0);
    if (quotient2 != 0 || remainder != 0) {
        return Result<std::uint64_t>::Err(
            Error(ErrorCode::InvalidData, "Editor startup progress wide division lost exactness",
                  ErrorSubsystem::Editor));
    }
    return Result<std::uint64_t>::Ok((static_cast<std::uint64_t>(quotient1) << 32U) | quotient0);
}

[[nodiscard]] auto BuildPresentationProgress(const app::StartupProgressSnapshot& snapshot)
    -> Result<PresentationProgress> {
    if (snapshot.totalGates == 0 || snapshot.completedGates > snapshot.totalGates) {
        return Result<PresentationProgress>::Err(
            Error(ErrorCode::InvalidData, "Editor startup snapshot has invalid gate progress",
                  ErrorSubsystem::Editor));
    }
    if (!snapshot.activeGate.has_value() || !snapshot.activeGate->localProgress.has_value()) {
        return Result<PresentationProgress>::Ok(PresentationProgress{
            .numerator = snapshot.completedGates,
            .denominator = snapshot.totalGates,
            .activityWithinCurrentGate = snapshot.activeGate.has_value(),
        });
    }

    const app::StartupGateProgress local = *snapshot.activeGate->localProgress;
    if (local.total == 0 || local.completed > local.total) {
        return Result<PresentationProgress>::Err(
            Error(ErrorCode::InvalidData, "Editor startup snapshot has invalid local progress",
                  ErrorSubsystem::Editor));
    }

    const std::uint64_t localDivisor = std::gcd(local.completed, local.total);
    const std::uint64_t localNumerator = local.completed / localDivisor;
    const std::uint64_t localDenominator = local.total / localDivisor;
    const std::uint64_t gateCount = snapshot.totalGates;
    const std::uint64_t completedGates = snapshot.completedGates;

    // gcd(completed * localDenominator + localNumerator, localDenominator) == 1 after
    // owner-local reduction, so the only remaining cancellation comes from gateCount. Compute the
    // numerator modulo gateCount without constructing the potentially 96-bit numerator.
    const std::uint64_t multipliedModulo =
        (completedGates * (localDenominator % gateCount)) % gateCount;
    const std::uint64_t numeratorModulo =
        (multipliedModulo + (localNumerator % gateCount)) % gateCount;
    const std::uint64_t combinedDivisor = std::gcd(numeratorModulo, gateCount);
    const std::uint64_t reducedGateCount = gateCount / combinedDivisor;

    constexpr std::uint64_t kMaximum = std::numeric_limits<std::uint64_t>::max();
    if (localDenominator > kMaximum / reducedGateCount) {
        return Result<PresentationProgress>::Err(Error(
            ErrorCode::PoolExhausted,
            "Editor startup local progress cannot be represented by the presentation rational",
            ErrorSubsystem::Editor));
    }
    const std::uint64_t denominator = reducedGateCount * localDenominator;

    const std::uint64_t completedQuotient = completedGates / combinedDivisor;
    const std::uint64_t completedRemainder = completedGates % combinedDivisor;
    const std::uint64_t baseNumerator = completedQuotient * localDenominator;
    auto remainderNumerator =
        DivideMulAddBy32(static_cast<std::uint32_t>(completedRemainder), localDenominator,
                         localNumerator, static_cast<std::uint32_t>(combinedDivisor));
    if (remainderNumerator.IsErr()) {
        return Result<PresentationProgress>::Err(std::move(remainderNumerator).TakeError());
    }
    if (baseNumerator > kMaximum - remainderNumerator.Unwrap()) {
        return Result<PresentationProgress>::Err(
            Error(ErrorCode::PoolExhausted,
                  "Editor startup local progress numerator exceeds presentation capacity",
                  ErrorSubsystem::Editor));
    }
    const std::uint64_t numerator = baseNumerator + remainderNumerator.Unwrap();
    if (numerator > denominator) {
        return Result<PresentationProgress>::Err(
            Error(ErrorCode::InvalidData, "Editor startup presentation progress exceeds completion",
                  ErrorSubsystem::Editor));
    }
    return Result<PresentationProgress>::Ok(PresentationProgress{
        .numerator = numerator,
        .denominator = denominator,
        .activityWithinCurrentGate = false,
    });
}

[[nodiscard]] auto IsTerminal(app::StartupTransactionState state) noexcept -> bool {
    return state == app::StartupTransactionState::Ready ||
           state == app::StartupTransactionState::Failed ||
           state == app::StartupTransactionState::Aborted;
}

class StartupPresentationObserver final : public app::IStartupProgressObserver {
  public:
    StartupPresentationObserver(std::unique_ptr<IStartupPresentation> presentation,
                                std::shared_ptr<StartupProductModelControl> productModel,
                                std::vector<StartupGateText> gateTexts, std::thread::id ownerThread)
        : presentation_(std::move(presentation)), productModel_(std::move(productModel)),
          gateTexts_(std::move(gateTexts)), ownerThread_(ownerThread) {}

    auto OnStartupProgress(const app::StartupProgressSnapshot& snapshot) -> Result<void> override {
        if (IsTerminal(snapshot.transactionState)) {
            return Result<void>::Err(
                Error(ErrorCode::InvalidState,
                      "Editor startup progress callback received a terminal transaction state",
                      ErrorSubsystem::Editor));
        }
        return Publish(snapshot, false);
    }

    auto OnStartupTerminal(const app::StartupCompletionReport& report) -> Result<void> override {
        if (!IsTerminal(report.finalProgress.transactionState)) {
            return Result<void>::Err(
                Error(ErrorCode::InvalidState,
                      "Editor startup terminal callback received a non-terminal transaction state",
                      ErrorSubsystem::Editor));
        }
        return Publish(report.finalProgress, true);
    }

  private:
    [[nodiscard]] auto BuildSnapshot(const app::StartupProgressSnapshot& transactionSnapshot)
        -> Result<startup_presentation::SplashSnapshot> {
        if (std::this_thread::get_id() != ownerThread_) {
            return Result<startup_presentation::SplashSnapshot>::Err(
                Error(ErrorCode::InvalidState,
                      "Editor startup presentation observer must run on its owner thread",
                      ErrorSubsystem::Editor));
        }
        if (transactionSnapshot.sequence <= lastSequence_) {
            return Result<startup_presentation::SplashSnapshot>::Err(
                Error(ErrorCode::InvalidState,
                      "Editor startup presentation sequence must increase monotonically",
                      ErrorSubsystem::Editor));
        }
        if (transactionSnapshot.totalGates != gateTexts_.size() || gateTexts_.empty() ||
            transactionSnapshot.completedGates > gateTexts_.size()) {
            return Result<startup_presentation::SplashSnapshot>::Err(
                Error(ErrorCode::InvalidData,
                      "Editor startup snapshot does not match the frozen product plan",
                      ErrorSubsystem::Editor));
        }

        std::size_t textIndex = gateTexts_.size() - 1;
        if (transactionSnapshot.activeGate.has_value()) {
            textIndex = transactionSnapshot.completedGates;
            if (textIndex >= gateTexts_.size() ||
                gateTexts_[textIndex].id != transactionSnapshot.activeGate->id) {
                return Result<startup_presentation::SplashSnapshot>::Err(
                    Error(ErrorCode::InvalidState,
                          "Editor startup active gate is outside frozen product order",
                          ErrorSubsystem::Editor));
            }
        } else if (transactionSnapshot.completedGates < gateTexts_.size()) {
            textIndex = transactionSnapshot.completedGates;
        }

        auto progress = BuildPresentationProgress(transactionSnapshot);
        if (progress.IsErr()) {
            return Result<startup_presentation::SplashSnapshot>::Err(
                std::move(progress).TakeError());
        }

        std::string status = gateTexts_[textIndex].text;
        if (transactionSnapshot.activeGate.has_value() &&
            !transactionSnapshot.activeGate->detail.empty()) {
            status += " - ";
            status += transactionSnapshot.activeGate->detail;
        }
        const PresentationProgress resolvedProgress = progress.Unwrap();
        return Result<startup_presentation::SplashSnapshot>::Ok(
            startup_presentation::SplashSnapshot{
                .sequence = transactionSnapshot.sequence,
                .brand = productModel_->brand,
                .action = productModel_->action,
                .subject = productModel_->subject,
                .status = std::move(status),
                .version = productModel_->version,
                .progressNumerator = resolvedProgress.numerator,
                .progressDenominator = resolvedProgress.denominator,
                .activityWithinCurrentGate = resolvedProgress.activityWithinCurrentGate,
            });
    }

    [[nodiscard]] auto Publish(const app::StartupProgressSnapshot& transactionSnapshot,
                               bool terminal) -> Result<void> {
        if (terminalPublished_) {
            return Result<void>::Err(
                Error(ErrorCode::InvalidState,
                      "Editor startup presentation already received its terminal callback",
                      ErrorSubsystem::Editor));
        }
        auto presentationSnapshot = BuildSnapshot(transactionSnapshot);
        if (presentationSnapshot.IsErr()) {
            return Result<void>::Err(std::move(presentationSnapshot).TakeError());
        }
        lastSequence_ = transactionSnapshot.sequence;
        terminalPublished_ = terminal;

        if (presentation_ == nullptr) {
            return Result<void>::Ok();
        }

        auto update = presentation_->Update(std::move(presentationSnapshot).Unwrap());
        if (!terminal) {
            if (update.IsErr()) {
                return Result<void>::Err(std::move(update).TakeError());
            }
            return Result<void>::Ok();
        }

        std::optional<Error> failure;
        if (update.IsErr()) {
            failure.emplace(std::move(update).TakeError());
        }
        auto close = presentation_->Close();
        presentation_.reset();
        if (close.IsErr()) {
            Error closeError = std::move(close).TakeError();
            if (failure.has_value()) {
                failure = std::move(*failure).WithRelated(std::move(closeError));
            } else {
                failure.emplace(std::move(closeError));
            }
        }
        if (failure.has_value()) {
            return Result<void>::Err(std::move(*failure));
        }
        return Result<void>::Ok();
    }

    std::unique_ptr<IStartupPresentation> presentation_;
    std::shared_ptr<StartupProductModelControl> productModel_;
    std::vector<StartupGateText> gateTexts_;
    std::thread::id ownerThread_;
    std::uint64_t lastSequence_ = 0;
    bool terminalPublished_ = false;
};

class StartupWindowEventSink final : public startup_presentation::IStartupWindowEventSink {
  public:
    explicit StartupWindowEventSink(std::shared_ptr<app::StartupAbortSignal> abortSignal)
        : abortSignal_(std::move(abortSignal)) {}

    void OnUserExitRequested() noexcept override { abortSignal_->RequestUserQuit(); }

  private:
    std::shared_ptr<app::StartupAbortSignal> abortSignal_;
};

class NativeStartupPresentation final : public IStartupPresentation {
  public:
    explicit NativeStartupPresentation(startup_presentation::StartupWindow window)
        : window_(std::move(window)) {}

    auto Update(startup_presentation::SplashSnapshot snapshot) -> Result<void> override {
        return window_.Update(std::move(snapshot));
    }

    auto Close() -> Result<void> override { return window_.Close(); }

  private:
    startup_presentation::StartupWindow window_;
};

[[nodiscard]] auto
CreateNativePresentation(startup_presentation::SplashSpec visualSpec,
                         startup_presentation::SplashSnapshot initialSnapshot,
                         std::shared_ptr<startup_presentation::IStartupWindowEventSink> eventSink)
    -> Result<std::unique_ptr<IStartupPresentation>> {
    auto capability = startup_presentation::StartupWindow::QueryCapability();
    if (auto* unavailable =
            std::get_if<startup_presentation::StartupWindowUnavailable>(&capability)) {
        return Result<std::unique_ptr<IStartupPresentation>>::Err(
            std::move(unavailable->diagnostic));
    }

    auto window = startup_presentation::StartupWindow::Create(
        std::move(visualSpec), std::move(initialSnapshot), std::move(eventSink));
    if (window.IsErr()) {
        return Result<std::unique_ptr<IStartupPresentation>>::Err(std::move(window).TakeError());
    }
    try {
        std::unique_ptr<IStartupPresentation> presentation =
            std::make_unique<NativeStartupPresentation>(std::move(window).Unwrap());
        return Result<std::unique_ptr<IStartupPresentation>>::Ok(std::move(presentation));
    } catch (const std::bad_alloc&) {
        return Result<std::unique_ptr<IStartupPresentation>>::Err(Error(
            ErrorCode::OutOfMemory, "Unable to allocate the Editor startup presentation owner",
            ErrorSubsystem::Editor));
    }
}

} // namespace

auto StartupSessionFactory::CreateWithFactory(std::vector<app::StartupGateSpec> productPlan,
                                              startup_presentation::SplashSpec visualSpec,
                                              StartupLaunchSource launchSource,
                                              const StartupPresentationFactory& presentationFactory)
    -> Result<StartupSession> {
    if (!presentationFactory) {
        return Result<StartupSession>::Err(Error(ErrorCode::InvalidData,
                                                 "Editor startup presentation factory is empty",
                                                 ErrorSubsystem::Editor));
    }

    auto gateTexts = BuildGateTexts(productPlan);
    if (gateTexts.IsErr()) {
        return Result<StartupSession>::Err(std::move(gateTexts).TakeError());
    }
    auto action = ResolveAction(launchSource);
    if (action.IsErr()) {
        return Result<StartupSession>::Err(std::move(action).TakeError());
    }

    const std::thread::id ownerThread = std::this_thread::get_id();
    auto productModel = std::make_shared<StartupProductModelControl>(StartupProductModelControl{
        .brand = "DUCT ENGINE",
        .action = std::move(action).Unwrap(),
        .subject = "Resolving project",
        .version = std::string("DUCT EDITOR ") + core::VersionString(),
    });
    const auto& resolvedGateTexts = gateTexts.Unwrap();
    startup_presentation::SplashSnapshot initialSnapshot{
        .sequence = 0,
        .brand = productModel->brand,
        .action = productModel->action,
        .subject = productModel->subject,
        .status = resolvedGateTexts.front().text,
        .version = productModel->version,
        .progressNumerator = 0,
        .progressDenominator = static_cast<std::uint64_t>(resolvedGateTexts.size()),
        .activityWithinCurrentGate = false,
    };

    std::shared_ptr<app::IStartupProgressObserver> observer;
    std::weak_ptr<StartupProductModelControl> weakProductModel;
    std::optional<Error> presentationDiagnostic;
    auto abortSignal = std::make_shared<app::StartupAbortSignal>();
    auto eventSink = std::make_shared<StartupWindowEventSink>(abortSignal);
    auto presentation = presentationFactory(std::move(visualSpec), std::move(initialSnapshot),
                                            std::move(eventSink));
    if (presentation.IsErr()) {
        presentationDiagnostic.emplace(std::move(presentation).TakeError());
        productModel.reset();
    } else {
        std::unique_ptr<IStartupPresentation> presentationOwner = std::move(presentation).Unwrap();
        if (presentationOwner == nullptr) {
            return Result<StartupSession>::Err(
                Error(ErrorCode::InvalidState,
                      "Editor startup presentation factory returned a null owner",
                      ErrorSubsystem::Editor));
        }
        weakProductModel = productModel;
        observer = std::make_shared<StartupPresentationObserver>(
            std::move(presentationOwner), std::move(productModel), std::move(gateTexts).Unwrap(),
            ownerThread);
    }

    return app::StartupTransaction::Create(std::move(productPlan), std::move(observer),
                                           std::move(abortSignal))
        .Map([&](auto transaction) {
            return StartupSession(std::move(transaction), std::move(weakProductModel),
                                  std::move(presentationDiagnostic), ownerThread);
        });
}

} // namespace detail

StartupSession::StartupSession(std::shared_ptr<app::StartupTransaction> transaction,
                               std::weak_ptr<detail::StartupProductModelControl> productModel,
                               std::optional<Error> presentationDiagnostic,
                               std::thread::id ownerThread) noexcept
    : transaction_(std::move(transaction)), productModel_(std::move(productModel)),
      presentationDiagnostic_(std::move(presentationDiagnostic)), ownerThread_(ownerThread) {}

auto StartupSession::Create(std::vector<app::StartupGateSpec> productPlan,
                            startup_presentation::SplashSpec visualSpec,
                            StartupLaunchSource launchSource) -> Result<StartupSession> {
    return detail::StartupSessionFactory::CreateWithFactory(std::move(productPlan),
                                                            std::move(visualSpec), launchSource,
                                                            detail::CreateNativePresentation);
}

auto StartupSession::ShareTransaction() const -> std::shared_ptr<app::StartupTransaction> {
    return transaction_;
}

auto StartupSession::UpdateProjectSubject(std::string_view validatedProjectName) -> Result<void> {
    if (std::this_thread::get_id() != ownerThread_) {
        return Result<void>::Err(
            ErrorCode::InvalidState,
            "Editor startup product model must be updated on the session owner thread",
            ErrorSubsystem::Editor);
    }
    if (validatedProjectName.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Editor startup project subject must not be empty",
                                 ErrorSubsystem::Editor);
    }
    if (auto productModel = productModel_.lock(); productModel != nullptr) {
        productModel->subject = std::string(validatedProjectName);
    }
    return Result<void>::Ok();
}

auto StartupSession::TakePresentationDiagnostic() -> std::optional<Error> {
    if (presentationDiagnostic_.has_value()) {
        auto diagnostic = std::move(presentationDiagnostic_);
        presentationDiagnostic_.reset();
        return diagnostic;
    }
    return transaction_->TakeObserverFailure();
}

} // namespace duct::editor
