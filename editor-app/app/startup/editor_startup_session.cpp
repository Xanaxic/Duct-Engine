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

struct EditorStartupProductModelControl final {
    std::string brand;
    std::string action;
    std::string subject;
    std::string version;
};

namespace {

struct EditorStartupGateText final {
    app::StartupGateId id;
    std::string text;
};

[[nodiscard]] auto SessionError(ErrorCode code, std::string message) -> Error {
    return Error(code, std::move(message), ErrorSubsystem::Editor);
}

[[nodiscard]] auto ResolveAction(EditorStartupLaunchSource launchSource) -> Result<std::string> {
    switch (launchSource) {
    case EditorStartupLaunchSource::ProjectManager:
        return Result<std::string>::Ok("OPENING PROJECT");
    case EditorStartupLaunchSource::CommandLine:
        return Result<std::string>::Ok("STARTING EDITOR");
    }
    return Result<std::string>::Err(
        SessionError(ErrorCode::InvalidData, "Editor startup launch source is invalid"));
}

[[nodiscard]] auto BuildGateTexts(std::span<const app::StartupGateSpec> productPlan)
    -> Result<std::vector<EditorStartupGateText>> {
    auto catalogValidation = ValidateEditorStartupTextCatalog(productPlan);
    if (catalogValidation.IsErr()) {
        return Result<std::vector<EditorStartupGateText>>::Err(
            std::move(catalogValidation).TakeError());
    }
    if (productPlan.size() > std::numeric_limits<std::uint32_t>::max()) {
        return Result<std::vector<EditorStartupGateText>>::Err(SessionError(
            ErrorCode::InvalidData, "Editor startup plan exceeds snapshot gate capacity"));
    }

    std::vector<EditorStartupGateText> gateTexts;
    gateTexts.reserve(productPlan.size());
    for (const app::StartupGateSpec& gate : productPlan) {
        auto text = FindEditorStartupText(gate.id);
        if (text.IsErr()) {
            return Result<std::vector<EditorStartupGateText>>::Err(std::move(text).TakeError());
        }
        gateTexts.push_back(EditorStartupGateText{
            .id = gate.id,
            .text = std::string(text.Unwrap()),
        });
    }
    return Result<std::vector<EditorStartupGateText>>::Ok(std::move(gateTexts));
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
        return Result<std::uint64_t>::Err(SessionError(
            ErrorCode::InvalidData, "Editor startup progress wide division invariant failed"));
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
        return Result<std::uint64_t>::Err(SessionError(
            ErrorCode::InvalidData, "Editor startup progress wide division lost exactness"));
    }
    return Result<std::uint64_t>::Ok((static_cast<std::uint64_t>(quotient1) << 32U) | quotient0);
}

[[nodiscard]] auto BuildPresentationProgress(const app::StartupProgressSnapshot& snapshot)
    -> Result<PresentationProgress> {
    if (snapshot.totalGates == 0 || snapshot.completedGates > snapshot.totalGates) {
        return Result<PresentationProgress>::Err(SessionError(
            ErrorCode::InvalidData, "Editor startup snapshot has invalid gate progress"));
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
        return Result<PresentationProgress>::Err(SessionError(
            ErrorCode::InvalidData, "Editor startup snapshot has invalid local progress"));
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
        return Result<PresentationProgress>::Err(SessionError(
            ErrorCode::PoolExhausted,
            "Editor startup local progress cannot be represented by the presentation rational"));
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
            SessionError(ErrorCode::PoolExhausted,
                         "Editor startup local progress numerator exceeds presentation capacity"));
    }
    const std::uint64_t numerator = baseNumerator + remainderNumerator.Unwrap();
    if (numerator > denominator) {
        return Result<PresentationProgress>::Err(SessionError(
            ErrorCode::InvalidData, "Editor startup presentation progress exceeds completion"));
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

class EditorStartupPresentationObserver final : public app::IStartupProgressObserver {
  public:
    EditorStartupPresentationObserver(
        std::unique_ptr<IEditorStartupPresentation> presentation,
        std::shared_ptr<EditorStartupProductModelControl> productModel,
        std::vector<EditorStartupGateText> gateTexts, std::thread::id ownerThread)
        : presentation_(std::move(presentation)), productModel_(std::move(productModel)),
          gateTexts_(std::move(gateTexts)), ownerThread_(ownerThread) {}

    auto OnStartupProgress(const app::StartupProgressSnapshot& snapshot) -> Result<void> override {
        if (IsTerminal(snapshot.transactionState)) {
            return Result<void>::Err(SessionError(
                ErrorCode::InvalidState,
                "Editor startup progress callback received a terminal transaction state"));
        }
        return Publish(snapshot, false);
    }

    auto OnStartupTerminal(const app::StartupProgressSnapshot& finalSnapshot)
        -> Result<void> override {
        if (!IsTerminal(finalSnapshot.transactionState)) {
            return Result<void>::Err(SessionError(
                ErrorCode::InvalidState,
                "Editor startup terminal callback received a non-terminal transaction state"));
        }
        return Publish(finalSnapshot, true);
    }

  private:
    [[nodiscard]] auto BuildSnapshot(const app::StartupProgressSnapshot& transactionSnapshot)
        -> Result<startup_presentation::StartupSplashSnapshot> {
        if (std::this_thread::get_id() != ownerThread_) {
            return Result<startup_presentation::StartupSplashSnapshot>::Err(
                SessionError(ErrorCode::InvalidState,
                             "Editor startup presentation observer must run on its owner thread"));
        }
        if (transactionSnapshot.sequence <= lastSequence_) {
            return Result<startup_presentation::StartupSplashSnapshot>::Err(
                SessionError(ErrorCode::InvalidState,
                             "Editor startup presentation sequence must increase monotonically"));
        }
        if (transactionSnapshot.totalGates != gateTexts_.size() || gateTexts_.empty() ||
            transactionSnapshot.completedGates > gateTexts_.size()) {
            return Result<startup_presentation::StartupSplashSnapshot>::Err(
                SessionError(ErrorCode::InvalidData,
                             "Editor startup snapshot does not match the frozen product plan"));
        }

        std::size_t textIndex = gateTexts_.size() - 1;
        if (transactionSnapshot.activeGate.has_value()) {
            textIndex = transactionSnapshot.completedGates;
            if (textIndex >= gateTexts_.size() ||
                gateTexts_[textIndex].id != transactionSnapshot.activeGate->id) {
                return Result<startup_presentation::StartupSplashSnapshot>::Err(
                    SessionError(ErrorCode::InvalidState,
                                 "Editor startup active gate is outside frozen product order"));
            }
        } else if (transactionSnapshot.completedGates < gateTexts_.size()) {
            textIndex = transactionSnapshot.completedGates;
        }

        auto progress = BuildPresentationProgress(transactionSnapshot);
        if (progress.IsErr()) {
            return Result<startup_presentation::StartupSplashSnapshot>::Err(
                std::move(progress).TakeError());
        }

        std::string status = gateTexts_[textIndex].text;
        if (transactionSnapshot.activeGate.has_value() &&
            !transactionSnapshot.activeGate->detail.empty()) {
            status += " - ";
            status += transactionSnapshot.activeGate->detail;
        }
        const PresentationProgress resolvedProgress = progress.Unwrap();
        return Result<startup_presentation::StartupSplashSnapshot>::Ok(
            startup_presentation::StartupSplashSnapshot{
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
                SessionError(ErrorCode::InvalidState,
                             "Editor startup presentation already received its terminal callback"));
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

    std::unique_ptr<IEditorStartupPresentation> presentation_;
    std::shared_ptr<EditorStartupProductModelControl> productModel_;
    std::vector<EditorStartupGateText> gateTexts_;
    std::thread::id ownerThread_;
    std::uint64_t lastSequence_ = 0;
    bool terminalPublished_ = false;
};

class EditorStartupWindowEventSink final : public startup_presentation::IStartupWindowEventSink {
  public:
    explicit EditorStartupWindowEventSink(std::shared_ptr<app::StartupAbortSignal> abortSignal)
        : abortSignal_(std::move(abortSignal)) {}

    void OnUserExitRequested() noexcept override { abortSignal_->RequestUserQuit(); }

  private:
    std::shared_ptr<app::StartupAbortSignal> abortSignal_;
};

class NativeEditorStartupPresentation final : public IEditorStartupPresentation {
  public:
    explicit NativeEditorStartupPresentation(startup_presentation::StartupWindow window)
        : window_(std::move(window)) {}

    auto Update(startup_presentation::StartupSplashSnapshot snapshot) -> Result<void> override {
        return window_.Update(std::move(snapshot));
    }

    auto Close() -> Result<void> override { return window_.Close(); }

  private:
    startup_presentation::StartupWindow window_;
};

[[nodiscard]] auto
CreateNativePresentation(startup_presentation::StartupSplashSpec visualSpec,
                         startup_presentation::StartupSplashSnapshot initialSnapshot,
                         std::shared_ptr<startup_presentation::IStartupWindowEventSink> eventSink)
    -> Result<std::unique_ptr<IEditorStartupPresentation>> {
    auto capability = startup_presentation::StartupWindow::QueryCapability();
    if (auto* unavailable =
            std::get_if<startup_presentation::StartupWindowUnavailable>(&capability)) {
        return Result<std::unique_ptr<IEditorStartupPresentation>>::Err(
            std::move(unavailable->diagnostic));
    }

    auto window = startup_presentation::StartupWindow::Create(
        std::move(visualSpec), std::move(initialSnapshot), std::move(eventSink));
    if (window.IsErr()) {
        return Result<std::unique_ptr<IEditorStartupPresentation>>::Err(
            std::move(window).TakeError());
    }
    try {
        std::unique_ptr<IEditorStartupPresentation> presentation =
            std::make_unique<NativeEditorStartupPresentation>(std::move(window).Unwrap());
        return Result<std::unique_ptr<IEditorStartupPresentation>>::Ok(std::move(presentation));
    } catch (const std::bad_alloc&) {
        return Result<std::unique_ptr<IEditorStartupPresentation>>::Err(SessionError(
            ErrorCode::OutOfMemory, "Unable to allocate the Editor startup presentation owner"));
    }
}

} // namespace

auto EditorStartupSessionFactory::CreateWithFactory(
    std::vector<app::StartupGateSpec> productPlan,
    startup_presentation::StartupSplashSpec visualSpec, EditorStartupLaunchSource launchSource,
    const EditorStartupPresentationFactory& presentationFactory) -> Result<EditorStartupSession> {
    if (!presentationFactory) {
        return Result<EditorStartupSession>::Err(
            SessionError(ErrorCode::InvalidData, "Editor startup presentation factory is empty"));
    }

    auto gateTexts = BuildGateTexts(productPlan);
    if (gateTexts.IsErr()) {
        return Result<EditorStartupSession>::Err(std::move(gateTexts).TakeError());
    }
    auto action = ResolveAction(launchSource);
    if (action.IsErr()) {
        return Result<EditorStartupSession>::Err(std::move(action).TakeError());
    }

    const std::thread::id ownerThread = std::this_thread::get_id();
    auto productModel =
        std::make_shared<EditorStartupProductModelControl>(EditorStartupProductModelControl{
            .brand = "DUCT ENGINE",
            .action = std::move(action).Unwrap(),
            .subject = "Resolving project",
            .version = std::string("DUCT EDITOR ") + core::VersionString(),
        });
    const auto& resolvedGateTexts = gateTexts.Unwrap();
    startup_presentation::StartupSplashSnapshot initialSnapshot{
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
    std::weak_ptr<EditorStartupProductModelControl> weakProductModel;
    std::optional<Error> presentationDiagnostic;
    auto abortSignal = std::make_shared<app::StartupAbortSignal>();
    auto eventSink = std::make_shared<EditorStartupWindowEventSink>(abortSignal);
    auto presentation = presentationFactory(std::move(visualSpec), std::move(initialSnapshot),
                                            std::move(eventSink));
    if (presentation.IsErr()) {
        presentationDiagnostic.emplace(std::move(presentation).TakeError());
        productModel.reset();
    } else {
        std::unique_ptr<IEditorStartupPresentation> presentationOwner =
            std::move(presentation).Unwrap();
        if (presentationOwner == nullptr) {
            return Result<EditorStartupSession>::Err(
                SessionError(ErrorCode::InvalidState,
                             "Editor startup presentation factory returned a null owner"));
        }
        weakProductModel = productModel;
        observer = std::make_shared<EditorStartupPresentationObserver>(
            std::move(presentationOwner), std::move(productModel), std::move(gateTexts).Unwrap(),
            ownerThread);
    }

    auto transaction = app::StartupTransaction::Create(std::move(productPlan), std::move(observer),
                                                       std::move(abortSignal));
    if (transaction.IsErr()) {
        return Result<EditorStartupSession>::Err(std::move(transaction).TakeError());
    }
    return Result<EditorStartupSession>::Ok(
        EditorStartupSession(std::move(transaction).Unwrap(), std::move(weakProductModel),
                             std::move(presentationDiagnostic), ownerThread));
}

} // namespace detail

EditorStartupSession::EditorStartupSession(
    std::shared_ptr<app::StartupTransaction> transaction,
    std::weak_ptr<detail::EditorStartupProductModelControl> productModel,
    std::optional<Error> presentationDiagnostic, std::thread::id ownerThread) noexcept
    : transaction_(std::move(transaction)), productModel_(std::move(productModel)),
      presentationDiagnostic_(std::move(presentationDiagnostic)), ownerThread_(ownerThread) {}

auto EditorStartupSession::Create(std::vector<app::StartupGateSpec> productPlan,
                                  startup_presentation::StartupSplashSpec visualSpec,
                                  EditorStartupLaunchSource launchSource)
    -> Result<EditorStartupSession> {
    return detail::EditorStartupSessionFactory::CreateWithFactory(
        std::move(productPlan), std::move(visualSpec), launchSource,
        detail::CreateNativePresentation);
}

auto EditorStartupSession::ShareTransaction() const -> std::shared_ptr<app::StartupTransaction> {
    return transaction_;
}

auto EditorStartupSession::UpdateProjectSubject(std::string_view validatedProjectName)
    -> Result<void> {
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

auto EditorStartupSession::TakePresentationDiagnostic() -> std::optional<Error> {
    if (presentationDiagnostic_.has_value()) {
        auto diagnostic = std::move(presentationDiagnostic_);
        presentationDiagnostic_.reset();
        return diagnostic;
    }
    return transaction_->TakeObserverFailure();
}

} // namespace duct::editor
