#include "d3d12_validation_diagnostics.h"

#include "d3d12_device_lost.h"
#include "engine/core/log/log.h"
#include "engine/rendering/rhi/rhi_validation_diagnostics_internal.h"

#include <wrl/client.h>

#ifdef GetMessage
#undef GetMessage
#endif

#include <algorithm>
#include <array>
#include <cstdint>
#include <limits>
#include <mutex>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace duct::rhi::d3d12 {

namespace {

using Microsoft::WRL::ComPtr;

constexpr UINT64 kD3D12InfoQueueMessageLimit = 1024;
constexpr UINT64 kDxgiInfoQueueMessageLimit = 1024;
constexpr std::size_t kDxgiProducerCount = 1;

[[nodiscard]] auto DxgiDiagnosticProducers() noexcept
    -> const std::array<DXGI_DEBUG_ID, kDxgiProducerCount>& {
    static const std::array<DXGI_DEBUG_ID, kDxgiProducerCount> producers{
        DXGI_DEBUG_DXGI,
    };
    return producers;
}

struct D3D12DebugActivation {
    bool debugLayer = false;
    bool gpuBasedValidation = false;
};

struct D3D12PreDeviceDiagnosticsState {
    std::mutex mutex{};
    std::optional<RHIValidationPolicy> validationPolicy{};
    bool bootstrapComplete = false;
    std::string bootstrapFailure{};
    bool debugLayerActive = false;
    bool gpuBasedValidationActive = false;
    bool dredActive = false;
    ComPtr<IDXGIDebug1> dxgiDebug{};
    ComPtr<IDXGIInfoQueue> dxgiInfoQueue{};
    std::array<UINT64, kDxgiProducerCount> dxgiDiscardedBaselines{};
    bool dxgiMessageCollectionActive = false;
    std::uint64_t activeSessionId = 0;
    std::uint64_t nextSessionId = 1;
};

[[nodiscard]] auto PreDeviceDiagnosticsState() -> D3D12PreDeviceDiagnosticsState& {
    static D3D12PreDeviceDiagnosticsState state;
    return state;
}

[[nodiscard]] auto ValidationEnabled(RHIValidationPolicy policy) noexcept -> bool {
    return policy != RHIValidationPolicy::Disabled;
}

[[nodiscard]] auto IsRequired(RHIValidationPolicy policy) noexcept -> bool {
    return policy == RHIValidationPolicy::Required;
}

[[nodiscard]] auto ConfigureDebugLayer(RHIValidationPolicy policy) -> Result<D3D12DebugActivation> {
    if (!ValidationEnabled(policy)) {
        return Result<D3D12DebugActivation>::Ok({});
    }

    ComPtr<ID3D12Debug> debug;
    HRESULT result = D3D12GetDebugInterface(IID_PPV_ARGS(debug.GetAddressOf()));
    if (FAILED(result)) {
        if (IsRequired(policy)) {
            return Result<D3D12DebugActivation>::Err(MakeD3D12Error(
                "D3D12GetDebugInterface(ID3D12Debug)", result, ErrorCode::InvalidData));
        }
        const std::string error =
            D3D12HResultMessage("D3D12GetDebugInterface(ID3D12Debug)", result);
        DUCT_LOG_WARN(log::Category{"D3D12"},
                      "Optional D3D12 validation unavailable; continuing without the debug "
                      "layer: %s",
                      error.c_str());
        return Result<D3D12DebugActivation>::Ok({});
    }

    debug->EnableDebugLayer();
    D3D12DebugActivation activation{.debugLayer = true};

    ComPtr<ID3D12Debug1> debug1;
    result = debug.As(&debug1);
    if (SUCCEEDED(result)) {
        debug1->SetEnableGPUBasedValidation(TRUE);
        activation.gpuBasedValidation = true;
        DUCT_LOG_INFO(log::Category{"D3D12"}, "D3D12 GPU-based validation enabled");
    } else {
        const std::string error =
            D3D12HResultMessage("ID3D12Debug::QueryInterface(ID3D12Debug1)", result);
        DUCT_LOG_WARN(log::Category{"D3D12"},
                      "D3D12 GPU-based validation unavailable; CPU validation remains active: %s",
                      error.c_str());
    }

    DUCT_LOG_INFO(log::Category{"D3D12"}, "D3D12 debug layer enabled");
    return Result<D3D12DebugActivation>::Ok(activation);
}

[[nodiscard]] auto ConfigureDred(RHIValidationPolicy policy) -> Result<bool> {
    if (!ValidationEnabled(policy)) {
        return Result<bool>::Ok(false);
    }

    ComPtr<ID3D12DeviceRemovedExtendedDataSettings> settings;
    const HRESULT result = D3D12GetDebugInterface(IID_PPV_ARGS(settings.GetAddressOf()));
    if (FAILED(result)) {
        const std::string error = D3D12HResultMessage(
            "D3D12GetDebugInterface(ID3D12DeviceRemovedExtendedDataSettings)", result);
        DUCT_LOG_WARN(log::Category{"D3D12"},
                      "DRED diagnostics unavailable; device-loss reports will omit breadcrumbs "
                      "and page-fault allocations: %s",
                      error.c_str());
        return Result<bool>::Ok(false);
    }

    settings->SetAutoBreadcrumbsEnablement(D3D12_DRED_ENABLEMENT_FORCED_ON);
    settings->SetPageFaultEnablement(D3D12_DRED_ENABLEMENT_FORCED_ON);
    DUCT_LOG_INFO(log::Category{"D3D12"},
                  "D3D12 DRED auto-breadcrumbs and page-fault reporting enabled");
    return Result<bool>::Ok(true);
}

struct DxgiDebugActivation {
    ComPtr<IDXGIDebug1> debug{};
    ComPtr<IDXGIInfoQueue> infoQueue{};
    std::array<UINT64, kDxgiProducerCount> discardedBaselines{};
};

[[nodiscard]] auto ConfigureDxgiDebug(RHIValidationPolicy policy) -> Result<DxgiDebugActivation> {
    if (!ValidationEnabled(policy)) {
        return Result<DxgiDebugActivation>::Ok({});
    }

    DxgiDebugActivation activation;
    HRESULT result = DXGIGetDebugInterface1(0, IID_PPV_ARGS(activation.debug.GetAddressOf()));
    if (FAILED(result)) {
        if (IsRequired(policy)) {
            return Result<DxgiDebugActivation>::Err(MakeD3D12Error(
                "DXGIGetDebugInterface1(IDXGIDebug1)", result, ErrorCode::InvalidData));
        }
        const std::string error =
            D3D12HResultMessage("DXGIGetDebugInterface1(IDXGIDebug1)", result);
        DUCT_LOG_WARN(log::Category{"D3D12"}, "Optional DXGI teardown diagnostics unavailable: %s",
                      error.c_str());
        return Result<DxgiDebugActivation>::Ok({});
    }

    result = DXGIGetDebugInterface1(0, IID_PPV_ARGS(activation.infoQueue.GetAddressOf()));
    if (FAILED(result)) {
        if (IsRequired(policy)) {
            return Result<DxgiDebugActivation>::Err(MakeD3D12Error(
                "DXGIGetDebugInterface1(IDXGIInfoQueue)", result, ErrorCode::InvalidData));
        }
        const std::string error =
            D3D12HResultMessage("DXGIGetDebugInterface1(IDXGIInfoQueue)", result);
        DUCT_LOG_WARN(log::Category{"D3D12"},
                      "Optional DXGI InfoQueue unavailable; teardown diagnostics disabled: %s",
                      error.c_str());
        activation.debug.Reset();
        return Result<DxgiDebugActivation>::Ok({});
    }

    const auto& producers = DxgiDiagnosticProducers();
    for (std::size_t index = 0; index < producers.size(); ++index) {
        activation.infoQueue->ClearStoredMessages(producers[index]);
        activation.discardedBaselines[index] =
            activation.infoQueue->GetNumMessagesDiscardedByMessageCountLimit(producers[index]);
    }

    return Result<DxgiDebugActivation>::Ok(std::move(activation));
}

[[nodiscard]] auto DescriptionView(const char* description, std::size_t bytes) noexcept
    -> std::string_view {
    if (description == nullptr || bytes == 0) {
        return {};
    }
    if (description[bytes - 1] == '\0') {
        --bytes;
    }
    return std::string_view(description, bytes);
}

[[nodiscard]] auto MakeD3D12Message(const D3D12_MESSAGE& message) -> std::string {
    std::string text = "D3D12 message id=";
    text += std::to_string(static_cast<std::uint32_t>(message.ID));
    text += ": ";
    text += DescriptionView(message.pDescription, message.DescriptionByteLength);
    return text;
}

[[nodiscard]] auto MakeDxgiMessage(const DXGI_INFO_QUEUE_MESSAGE& message) -> std::string {
    std::string text = "DXGI message id=";
    text += std::to_string(message.ID);
    text += ": ";
    text += DescriptionView(message.pDescription, message.DescriptionByteLength);
    return text;
}

void RecordHResultFailureNoexcept(detail::RhiValidationDiagnosticsCollector& collector,
                                  const char* operation, HRESULT result,
                                  std::string_view fallback) noexcept {
    try {
        collector.RecordMessage(RhiValidationMessageSeverity::Error,
                                D3D12HResultMessage(operation, result));
    } catch (...) {
        collector.RecordMessage(RhiValidationMessageSeverity::Error, fallback);
    }
}

void ReleaseSessionLease(
    std::uint64_t sessionId,
    const std::array<UINT64, kDxgiProducerCount>& dxgiDiscardedBaselines) noexcept {
    if (sessionId == 0) {
        return;
    }
    auto& state = PreDeviceDiagnosticsState();
    std::scoped_lock lock(state.mutex);
    if (state.activeSessionId == sessionId) {
        if (state.dxgiMessageCollectionActive) {
            state.dxgiDiscardedBaselines = dxgiDiscardedBaselines;
        }
        state.activeSessionId = 0;
    }
}

} // namespace

auto ConfigureD3D12PreDeviceDiagnostics(const RHIConfig& config) -> Result<void> {
    auto& state = PreDeviceDiagnosticsState();
    std::scoped_lock lock(state.mutex);
    if (state.validationPolicy.has_value()) {
        if (*state.validationPolicy != config.validationPolicy) {
            return Result<void>::Err(
                ErrorCode::InvalidState,
                "D3D12 process diagnostics policy cannot change after the first device probe",
                ErrorSubsystem::Rendering);
        }
        if (!state.bootstrapComplete) {
            std::string message =
                "D3D12 process diagnostics bootstrap previously failed and cannot be retried";
            if (!state.bootstrapFailure.empty()) {
                message += ": ";
                message += state.bootstrapFailure;
            }
            return Result<void>::Err(ErrorCode::InvalidState, std::move(message),
                                     ErrorSubsystem::Rendering);
        }
        return Result<void>::Ok();
    }

    // Lock the requested policy before touching any irreversible process-global native setting.
    // A partial activation failure poisons this process instead of allowing a later caller to
    // relabel the already-mutated process as a different policy.
    state.validationPolicy = config.validationPolicy;
    auto dred = ConfigureDred(config.validationPolicy);
    if (dred.IsErr()) {
        Error error = std::move(dred).TakeError();
        state.bootstrapFailure = std::string(error.Message());
        return Result<void>::Err(std::move(error));
    }
    auto debug = ConfigureDebugLayer(config.validationPolicy);
    if (debug.IsErr()) {
        Error error = std::move(debug).TakeError();
        state.bootstrapFailure = std::string(error.Message());
        return Result<void>::Err(std::move(error));
    }
    auto dxgi = ConfigureDxgiDebug(config.validationPolicy);
    if (dxgi.IsErr()) {
        Error error = std::move(dxgi).TakeError();
        state.bootstrapFailure = std::string(error.Message());
        return Result<void>::Err(std::move(error));
    }

    const D3D12DebugActivation debugActivation = debug.Unwrap();
    DxgiDebugActivation dxgiActivation = std::move(dxgi).Unwrap();
    state.debugLayerActive = debugActivation.debugLayer;
    state.gpuBasedValidationActive = debugActivation.gpuBasedValidation;
    state.dredActive = dred.Unwrap();
    state.dxgiDebug = std::move(dxgiActivation.debug);
    state.dxgiInfoQueue = std::move(dxgiActivation.infoQueue);
    state.dxgiDiscardedBaselines = dxgiActivation.discardedBaselines;
    state.bootstrapComplete = true;
    return Result<void>::Ok();
}

auto CreateD3D12DxgiFactory() -> Result<ComPtr<IDXGIFactory6>> {
    RHIValidationPolicy policy = RHIValidationPolicy::Disabled;
    bool enableDebug = false;
    {
        auto& state = PreDeviceDiagnosticsState();
        std::scoped_lock lock(state.mutex);
        if (!state.validationPolicy.has_value() || !state.bootstrapComplete) {
            return Result<ComPtr<IDXGIFactory6>>::Err(
                ErrorCode::InvalidState,
                "CreateD3D12DxgiFactory requires a successfully locked process diagnostics policy",
                ErrorSubsystem::Rendering);
        }
        policy = *state.validationPolicy;
        enableDebug = state.dxgiDebug != nullptr && state.dxgiInfoQueue != nullptr;
    }

    ComPtr<IDXGIFactory6> factory;
    const UINT flags = enableDebug ? DXGI_CREATE_FACTORY_DEBUG : 0;
    HRESULT result = CreateDXGIFactory2(flags, IID_PPV_ARGS(factory.GetAddressOf()));
    if (FAILED(result) && enableDebug && policy == RHIValidationPolicy::Optional) {
        const std::string warning =
            D3D12HResultMessage("CreateDXGIFactory2(DXGI_CREATE_FACTORY_DEBUG)", result);
        DUCT_LOG_WARN(log::Category{"D3D12"},
                      "Optional DXGI debug factory creation failed; retrying without the debug "
                      "factory flag: %s",
                      warning.c_str());
        factory.Reset();
        result = CreateDXGIFactory2(0, IID_PPV_ARGS(factory.GetAddressOf()));
        auto& state = PreDeviceDiagnosticsState();
        std::scoped_lock lock(state.mutex);
        state.dxgiInfoQueue.Reset();
        state.dxgiDebug.Reset();
        state.dxgiMessageCollectionActive = false;
    }
    if (FAILED(result)) {
        return Result<ComPtr<IDXGIFactory6>>::Err(
            MakeD3D12Error("CreateDXGIFactory2", result, ErrorCode::InvalidData));
    }

    if (enableDebug) {
        auto& state = PreDeviceDiagnosticsState();
        std::scoped_lock lock(state.mutex);
        if (state.dxgiInfoQueue != nullptr && !state.dxgiMessageCollectionActive) {
            HRESULT limitResult = S_OK;
            for (const DXGI_DEBUG_ID producer : DxgiDiagnosticProducers()) {
                limitResult =
                    state.dxgiInfoQueue->SetMessageCountLimit(producer, kDxgiInfoQueueMessageLimit);
                if (FAILED(limitResult)) {
                    break;
                }
            }
            if (FAILED(limitResult)) {
                const std::string error =
                    D3D12HResultMessage("IDXGIInfoQueue::SetMessageCountLimit", limitResult);
                if (policy == RHIValidationPolicy::Required) {
                    state.bootstrapComplete = false;
                    state.bootstrapFailure = error;
                    return Result<ComPtr<IDXGIFactory6>>::Err(
                        MakeD3D12Error("IDXGIInfoQueue::SetMessageCountLimit", limitResult,
                                       ErrorCode::InvalidData));
                }
                DUCT_LOG_WARN(log::Category{"D3D12"},
                              "Optional DXGI diagnostics could not configure bounded storage: %s",
                              error.c_str());
                state.dxgiInfoQueue.Reset();
                state.dxgiDebug.Reset();
            } else {
                state.dxgiMessageCollectionActive = true;
            }
        }
    }
    return Result<ComPtr<IDXGIFactory6>>::Ok(std::move(factory));
}

auto ToRhiValidationSeverity(D3D12_MESSAGE_SEVERITY severity) noexcept
    -> std::optional<RhiValidationMessageSeverity> {
    switch (severity) {
    case D3D12_MESSAGE_SEVERITY_CORRUPTION:
        return RhiValidationMessageSeverity::Corruption;
    case D3D12_MESSAGE_SEVERITY_ERROR:
        return RhiValidationMessageSeverity::Error;
    case D3D12_MESSAGE_SEVERITY_WARNING:
        return RhiValidationMessageSeverity::Warning;
    case D3D12_MESSAGE_SEVERITY_INFO:
    case D3D12_MESSAGE_SEVERITY_MESSAGE:
        return std::nullopt;
    }
    return std::nullopt;
}

auto ToRhiValidationSeverity(DXGI_INFO_QUEUE_MESSAGE_SEVERITY severity) noexcept
    -> std::optional<RhiValidationMessageSeverity> {
    switch (severity) {
    case DXGI_INFO_QUEUE_MESSAGE_SEVERITY_CORRUPTION:
        return RhiValidationMessageSeverity::Corruption;
    case DXGI_INFO_QUEUE_MESSAGE_SEVERITY_ERROR:
        return RhiValidationMessageSeverity::Error;
    case DXGI_INFO_QUEUE_MESSAGE_SEVERITY_WARNING:
        return RhiValidationMessageSeverity::Warning;
    case DXGI_INFO_QUEUE_MESSAGE_SEVERITY_INFO:
    case DXGI_INFO_QUEUE_MESSAGE_SEVERITY_MESSAGE:
        return std::nullopt;
    }
    return std::nullopt;
}

struct D3D12ValidationDiagnosticsSession::Impl {
    std::shared_ptr<detail::RhiValidationDiagnosticsCollector> collector{};
    ComPtr<IDXGIDebug1> dxgiDebug{};
    ComPtr<IDXGIInfoQueue> dxgiInfoQueue{};
    ComPtr<ID3D12InfoQueue> deviceInfoQueue{};
    RHIValidationPolicy policy = RHIValidationPolicy::Disabled;
    std::uint64_t sessionId = 0;
    UINT64 deviceDiscardedBaseline = 0;
    std::array<UINT64, kDxgiProducerCount> dxgiDiscardedBaselines{};
    bool finalized = false;

    ~Impl() {
        if (finalized) {
            return;
        }
        collector->RecordMessage(
            RhiValidationMessageSeverity::Error,
            "D3D12 validation diagnostics session ended before device teardown finalization");
        DrainDeviceMessages();
        DrainDxgiMessages();
        deviceInfoQueue.Reset();
        dxgiInfoQueue.Reset();
        dxgiDebug.Reset();
        collector->Finalize();
        ReleaseSessionLease(sessionId, dxgiDiscardedBaselines);
    }

    void RecordRetrievalFailure(const char* operation, HRESULT result,
                                std::uint64_t droppedCount) noexcept {
        RecordHResultFailureNoexcept(*collector, operation, result,
                                     "D3D12 validation message retrieval failed");
        collector->RecordDroppedMessages(std::max<std::uint64_t>(droppedCount, 1));
    }

    void DrainDeviceMessages() noexcept {
        if (deviceInfoQueue == nullptr) {
            return;
        }

        UINT64 unobserved = 1;
        try {
            const UINT64 stored = deviceInfoQueue->GetNumStoredMessagesAllowedByRetrievalFilter();
            unobserved = std::max<UINT64>(stored, 1);
            for (UINT64 index = 0; index < stored; ++index) {
                unobserved = stored - index;
                SIZE_T bytes = 0;
                HRESULT result = deviceInfoQueue->GetMessage(index, nullptr, &bytes);
                if (FAILED(result) || bytes < sizeof(D3D12_MESSAGE)) {
                    RecordRetrievalFailure("ID3D12InfoQueue::GetMessage(size)", result, unobserved);
                    break;
                }

                const std::size_t wordCount =
                    (static_cast<std::size_t>(bytes) + sizeof(std::uint64_t) - 1) /
                    sizeof(std::uint64_t);
                std::vector<std::uint64_t> storage(wordCount);
                auto* message = reinterpret_cast<D3D12_MESSAGE*>(storage.data());
                result = deviceInfoQueue->GetMessage(index, message, &bytes);
                if (FAILED(result)) {
                    RecordRetrievalFailure("ID3D12InfoQueue::GetMessage", result, unobserved);
                    break;
                }

                const auto severity = ToRhiValidationSeverity(message->Severity);
                if (severity.has_value()) {
                    collector->RecordMessage(*severity, MakeD3D12Message(*message));
                }
                unobserved = stored - index - 1;
            }

            const UINT64 discarded = deviceInfoQueue->GetNumMessagesDiscardedByMessageCountLimit();
            if (discarded > deviceDiscardedBaseline) {
                collector->RecordDroppedMessages(discarded - deviceDiscardedBaseline);
            }
        } catch (...) {
            collector->RecordMessage(
                RhiValidationMessageSeverity::Error,
                "D3D12 validation message drain failed while retaining native queue evidence");
            collector->RecordDroppedMessages(std::max<UINT64>(unobserved, 1));
        }

        deviceInfoQueue->ClearStoredMessages();
        deviceInfoQueue.Reset();
    }

    void DrainDxgiMessages() noexcept {
        if (dxgiInfoQueue == nullptr) {
            return;
        }

        UINT64 unobserved = 1;
        try {
            const auto& producers = DxgiDiagnosticProducers();
            for (std::size_t producerIndex = 0; producerIndex < producers.size(); ++producerIndex) {
                const DXGI_DEBUG_ID producer = producers[producerIndex];
                const UINT64 stored =
                    dxgiInfoQueue->GetNumStoredMessagesAllowedByRetrievalFilters(producer);
                unobserved = std::max<UINT64>(stored, 1);
                for (UINT64 messageIndex = 0; messageIndex < stored; ++messageIndex) {
                    unobserved = stored - messageIndex;
                    SIZE_T bytes = 0;
                    HRESULT result =
                        dxgiInfoQueue->GetMessage(producer, messageIndex, nullptr, &bytes);
                    if (FAILED(result) || bytes < sizeof(DXGI_INFO_QUEUE_MESSAGE)) {
                        RecordRetrievalFailure("IDXGIInfoQueue::GetMessage(size)", result,
                                               unobserved);
                        break;
                    }

                    const std::size_t wordCount =
                        (static_cast<std::size_t>(bytes) + sizeof(std::uint64_t) - 1) /
                        sizeof(std::uint64_t);
                    std::vector<std::uint64_t> storage(wordCount);
                    auto* message = reinterpret_cast<DXGI_INFO_QUEUE_MESSAGE*>(storage.data());
                    result = dxgiInfoQueue->GetMessage(producer, messageIndex, message, &bytes);
                    if (FAILED(result)) {
                        RecordRetrievalFailure("IDXGIInfoQueue::GetMessage", result, unobserved);
                        break;
                    }

                    const auto severity = ToRhiValidationSeverity(message->Severity);
                    if (severity.has_value()) {
                        collector->RecordMessage(*severity, MakeDxgiMessage(*message));
                    }
                    unobserved = stored - messageIndex - 1;
                }

                const UINT64 discarded =
                    dxgiInfoQueue->GetNumMessagesDiscardedByMessageCountLimit(producer);
                if (discarded > dxgiDiscardedBaselines[producerIndex]) {
                    collector->RecordDroppedMessages(discarded -
                                                     dxgiDiscardedBaselines[producerIndex]);
                }
                dxgiDiscardedBaselines[producerIndex] = discarded;
                dxgiInfoQueue->ClearStoredMessages(producer);
            }
        } catch (...) {
            collector->RecordMessage(
                RhiValidationMessageSeverity::Error,
                "DXGI validation message drain failed while retaining native queue evidence");
            collector->RecordDroppedMessages(std::max<UINT64>(unobserved, 1));
            for (const DXGI_DEBUG_ID producer : DxgiDiagnosticProducers()) {
                dxgiInfoQueue->ClearStoredMessages(producer);
            }
            const auto& producers = DxgiDiagnosticProducers();
            for (std::size_t index = 0; index < producers.size(); ++index) {
                dxgiDiscardedBaselines[index] =
                    dxgiInfoQueue->GetNumMessagesDiscardedByMessageCountLimit(producers[index]);
            }
        }
    }
};

auto D3D12ValidationDiagnosticsSession::Create(const RHIConfig& config)
    -> Result<D3D12ValidationDiagnosticsSession> {
    auto configured = ConfigureD3D12PreDeviceDiagnostics(config);
    if (configured.IsErr()) {
        return Result<D3D12ValidationDiagnosticsSession>::Err(std::move(configured).TakeError());
    }

    auto impl = std::make_unique<Impl>();
    impl->policy = config.validationPolicy;
    impl->collector = std::make_shared<detail::RhiValidationDiagnosticsCollector>(
        Backend::D3D12, config.validationPolicy);

    auto& state = PreDeviceDiagnosticsState();
    {
        std::scoped_lock lock(state.mutex);
        if (!state.validationPolicy.has_value() ||
            *state.validationPolicy != config.validationPolicy || !state.bootstrapComplete) {
            return Result<D3D12ValidationDiagnosticsSession>::Err(
                ErrorCode::InvalidState,
                "D3D12 diagnostics session requires a successfully locked matching process "
                "validation policy",
                ErrorSubsystem::Rendering);
        }
        if (ValidationEnabled(config.validationPolicy) && state.activeSessionId != 0) {
            return Result<D3D12ValidationDiagnosticsSession>::Err(
                ErrorCode::InvalidState,
                "Concurrent D3D12 validation sessions cannot share the process-global DXGI "
                "InfoQueue",
                ErrorSubsystem::Rendering);
        }
        if (ValidationEnabled(config.validationPolicy)) {
            if (state.nextSessionId == std::numeric_limits<std::uint64_t>::max()) {
                return Result<D3D12ValidationDiagnosticsSession>::Err(
                    ErrorCode::InvalidState, "D3D12 diagnostics session identity exhausted",
                    ErrorSubsystem::Rendering);
            }
            impl->sessionId = state.nextSessionId++;
            state.activeSessionId = impl->sessionId;
        }
        if (state.debugLayerActive) {
            impl->collector->SetFacilityActive(RhiValidationFacility::D3D12DebugLayer);
        }
        if (state.gpuBasedValidationActive) {
            impl->collector->SetFacilityActive(RhiValidationFacility::D3D12GpuBasedValidation);
        }
        impl->dxgiDebug = state.dxgiDebug;
        impl->dxgiInfoQueue = state.dxgiInfoQueue;
        if (state.dxgiMessageCollectionActive) {
            impl->dxgiDiscardedBaselines = state.dxgiDiscardedBaselines;
            impl->collector->SetFacilityActive(RhiValidationFacility::DxgiDebug);
        }
    }

    return Result<D3D12ValidationDiagnosticsSession>::Ok(
        D3D12ValidationDiagnosticsSession(std::move(impl)));
}

D3D12ValidationDiagnosticsSession::D3D12ValidationDiagnosticsSession(
    std::unique_ptr<Impl> impl) noexcept
    : impl_(std::move(impl)) {}

D3D12ValidationDiagnosticsSession::D3D12ValidationDiagnosticsSession(
    D3D12ValidationDiagnosticsSession&& other) noexcept = default;

auto D3D12ValidationDiagnosticsSession::operator=(
    D3D12ValidationDiagnosticsSession&& other) noexcept
    -> D3D12ValidationDiagnosticsSession& = default;

D3D12ValidationDiagnosticsSession::~D3D12ValidationDiagnosticsSession() = default;

auto D3D12ValidationDiagnosticsSession::GetHandle() const noexcept
    -> RhiValidationDiagnosticsHandle {
    return impl_ != nullptr ? impl_->collector : RhiValidationDiagnosticsHandle{};
}

auto D3D12ValidationDiagnosticsSession::ActivateDxgiMessageCollection() -> Result<void> {
    if (impl_ == nullptr || !ValidationEnabled(impl_->policy)) {
        return Result<void>::Ok();
    }

    bool active = false;
    {
        auto& state = PreDeviceDiagnosticsState();
        std::scoped_lock lock(state.mutex);
        if (state.validationPolicy.has_value() && *state.validationPolicy == impl_->policy &&
            state.bootstrapComplete && state.dxgiMessageCollectionActive) {
            impl_->dxgiDebug = state.dxgiDebug;
            impl_->dxgiInfoQueue = state.dxgiInfoQueue;
            impl_->dxgiDiscardedBaselines = state.dxgiDiscardedBaselines;
            active = true;
        }
    }
    if (!active) {
        if (IsRequired(impl_->policy)) {
            return Result<void>::Err(
                ErrorCode::InvalidState,
                "Required DXGI diagnostics were not activated by the process factory owner",
                ErrorSubsystem::Rendering);
        }
        impl_->dxgiInfoQueue.Reset();
        impl_->dxgiDebug.Reset();
        return Result<void>::Ok();
    }

    impl_->collector->SetFacilityActive(RhiValidationFacility::DxgiDebug);
    return Result<void>::Ok();
}

auto D3D12ValidationDiagnosticsSession::AttachDevice(ID3D12Device& device) -> Result<void> {
    if (impl_ == nullptr || !ValidationEnabled(impl_->policy)) {
        return Result<void>::Ok();
    }

    HRESULT result = device.QueryInterface(IID_PPV_ARGS(impl_->deviceInfoQueue.GetAddressOf()));
    if (FAILED(result)) {
        if (IsRequired(impl_->policy)) {
            return Result<void>::Err(MakeD3D12Error("ID3D12Device::QueryInterface(ID3D12InfoQueue)",
                                                    result, ErrorCode::InvalidData));
        }
        const std::string error =
            D3D12HResultMessage("ID3D12Device::QueryInterface(ID3D12InfoQueue)", result);
        DUCT_LOG_WARN(log::Category{"D3D12"},
                      "Optional D3D12 InfoQueue unavailable; validation messages cannot be "
                      "collected: %s",
                      error.c_str());
        return Result<void>::Ok();
    }

    result = impl_->deviceInfoQueue->SetMessageCountLimit(kD3D12InfoQueueMessageLimit);
    if (FAILED(result)) {
        impl_->deviceInfoQueue.Reset();
        if (IsRequired(impl_->policy)) {
            return Result<void>::Err(MakeD3D12Error("ID3D12InfoQueue::SetMessageCountLimit", result,
                                                    ErrorCode::InvalidData));
        }
        const std::string error =
            D3D12HResultMessage("ID3D12InfoQueue::SetMessageCountLimit", result);
        DUCT_LOG_WARN(log::Category{"D3D12"},
                      "Optional D3D12 InfoQueue could not configure bounded storage: %s",
                      error.c_str());
        return Result<void>::Ok();
    }

    impl_->deviceDiscardedBaseline =
        impl_->deviceInfoQueue->GetNumMessagesDiscardedByMessageCountLimit();
    impl_->collector->SetFacilityActive(RhiValidationFacility::D3D12InfoQueue);
    return Result<void>::Ok();
}

void D3D12ValidationDiagnosticsSession::RecordInfrastructureFailure(
    std::string_view message) noexcept {
    if (impl_ != nullptr) {
        impl_->collector->RecordMessage(RhiValidationMessageSeverity::Error, message);
    }
}

void D3D12ValidationDiagnosticsSession::DrainAndReleaseDeviceMessages() noexcept {
    if (impl_ != nullptr) {
        impl_->DrainDeviceMessages();
    }
}

void D3D12ValidationDiagnosticsSession::FinalizeAfterDeviceTeardown() noexcept {
    if (impl_ == nullptr || impl_->finalized) {
        return;
    }

    if (impl_->deviceInfoQueue != nullptr) {
        impl_->collector->RecordMessage(
            RhiValidationMessageSeverity::Error,
            "D3D12 device InfoQueue remained attached at teardown finalization");
        impl_->DrainDeviceMessages();
    }

    if (impl_->dxgiDebug != nullptr) {
        const HRESULT report = impl_->dxgiDebug->ReportLiveObjects(
            DXGI_DEBUG_ALL, static_cast<DXGI_DEBUG_RLO_FLAGS>(DXGI_DEBUG_RLO_DETAIL |
                                                              DXGI_DEBUG_RLO_IGNORE_INTERNAL));
        if (FAILED(report)) {
            RecordHResultFailureNoexcept(
                *impl_->collector, "IDXGIDebug1::ReportLiveObjects", report,
                "DXGI live-object reporting failed during D3D12 diagnostics finalization");
        }
    }
    impl_->DrainDxgiMessages();
    impl_->dxgiInfoQueue.Reset();
    impl_->dxgiDebug.Reset();
    impl_->collector->Finalize();
    impl_->finalized = true;
    ReleaseSessionLease(impl_->sessionId, impl_->dxgiDiscardedBaselines);
    impl_->sessionId = 0;
}

} // namespace duct::rhi::d3d12
