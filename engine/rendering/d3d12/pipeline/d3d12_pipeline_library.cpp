#include "d3d12_pipeline_library.h"

#include "engine/core/log/log.h"

#include <chrono>
#include <type_traits>

namespace duct::rhi::d3d12 {
namespace {

using Clock = std::chrono::steady_clock;
using NativePso = Microsoft::WRL::ComPtr<ID3D12PipelineState>;
constexpr log::Category kLogCategory{"D3D12PipelineCache"};

void RecordTime(std::uint64_t& total, PipelineCacheStats& stats, Clock::time_point begin) {
    const auto elapsed = static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - begin).count());
    total += elapsed;
    stats.slowestNativeNs = std::max(stats.slowestNativeNs, elapsed);
}

auto Name(PipelineRecipeSignature signature, PipelineDomain domain) -> std::wstring {
    const auto hex = core::FormatSha256Hex({signature.bytes});
    std::wstring name = domain == PipelineDomain::Graphics ? L"G-" : L"C-";
    name.append(hex.begin(), hex.end());
    return name;
}

} // namespace

auto PipelineLibrary::Initialize(ID3D12Device1& device, DeviceLostTracker& lost,
                                 const PipelineCacheIdentity& identity, PipelineCacheSeed seed)
    -> Result<PipelineCacheInitReport> {
    const std::lock_guard lock(mutex_);
    using InitResult = Result<PipelineCacheInitReport>;
    if (initialized_ || attemptedCreation_ || exported_)
        return InitResult::Err(ErrorCode::InvalidState,
                               "D3D12 pipeline cache must initialize once before PSO creation",
                               ErrorSubsystem::Rendering);
    initialized_ = true;
    PipelineCacheInitReport report;
    if (!identity.persistent) {
        report.discardReason = identity.unavailableReason;
        return InitResult::Ok(std::move(report));
    }
    profile_ = identity.backendProfileDigest;
    if (seed.nativeBlob.size() > kPipelineCacheBlobLimit ||
        seed.directory.size() > kPipelineCacheKeyLimit ||
        !IsPipelineCacheDirectoryOrdered(seed.directory) ||
        (seed.nativeBlob.empty() && !seed.directory.empty())) {
        report.discardReason = "invalid D3D12 pipeline library seed";
        seed = {};
    }
    report.seedBytes = seed.nativeBlob.size();
    seed_ = std::move(seed.nativeBlob);
    auto hr = device.CreatePipelineLibrary(seed_.empty() ? nullptr : seed_.data(), seed_.size(),
                                           IID_PPV_ARGS(library_.ReleaseAndGetAddressOf()));
    if (!seed_.empty() && (hr == D3D12_ERROR_ADAPTER_NOT_FOUND ||
                           hr == D3D12_ERROR_DRIVER_VERSION_MISMATCH || hr == E_INVALIDARG)) {
        report.discardReason =
            std::string(MakeError(lost, "CreatePipelineLibrary(seed)", hr, &device).Message());
        library_.Reset();
        seed_.clear();
        seed.directory.clear();
        hr = device.CreatePipelineLibrary(nullptr, 0,
                                          IID_PPV_ARGS(library_.ReleaseAndGetAddressOf()));
    }
    if (FAILED(hr)) {
        auto error = MakeError(lost, "CreatePipelineLibrary", hr, &device);
        if (error.Code() == ErrorCode::DeviceLost)
            return InitResult::Err(std::move(error));
        report.discardReason = std::string(error.Message());
        return InitResult::Ok(std::move(report));
    }
    directory_.insert(seed.directory.begin(), seed.directory.end());
    seedDirectory_ = std::move(seed.directory);
    stats_.seededRecipes = seedDirectory_.size();
    report.available = true;
    report.nativeSeedAccepted = !seed_.empty();
    return InitResult::Ok(std::move(report));
}

template <typename Desc>
auto PipelineLibrary::CreateNative(ID3D12Device& device, DeviceLostTracker& lost, const Desc& desc,
                                   PipelineRecipeSignature signature, PipelineDomain domain,
                                   rhi::detail::PipelineCreationMode mode) -> Result<NativePso> {
    const std::lock_guard lock(mutex_);
    if (exported_)
        return Result<NativePso>::Err(ErrorCode::InvalidState,
                                      "D3D12 PSO creation after pipeline cache export",
                                      ErrorSubsystem::Rendering);
    attemptedCreation_ = true;
    constexpr bool graphics = std::is_same_v<Desc, D3D12_GRAPHICS_PIPELINE_STATE_DESC>;
    const bool prewarm = mode == rhi::detail::PipelineCreationMode::PrewarmIfSeen;
    const bool seen = std::ranges::binary_search(seedDirectory_, signature);
    if (prewarm) {
        ++stats_.prewarmCandidates;
        if (!HasLibrary() || !seen)
            return Result<NativePso>::Ok({});
        ++stats_.prewarmAttempted;
    }
    const auto name = HasLibrary() ? Name(signature, domain) : std::wstring{};
    const auto load = [&](NativePso& pso) {
        const auto begin = Clock::now();
        HRESULT hr;
        if constexpr (graphics)
            hr = library_->LoadGraphicsPipeline(name.c_str(), &desc,
                                                IID_PPV_ARGS(pso.ReleaseAndGetAddressOf()));
        else
            hr = library_->LoadComputePipeline(name.c_str(), &desc,
                                               IID_PPV_ARGS(pso.ReleaseAndGetAddressOf()));
        const auto preceding = stats_.nativeLoadNs;
        RecordTime(stats_.nativeLoadNs, stats_, begin);
        if (prewarm)
            stats_.prewarmNs += stats_.nativeLoadNs - preceding;
        return hr;
    };
    NativePso pso;
    if (HasLibrary() && directory_.contains(signature)) {
        const auto hr = load(pso);
        if (SUCCEEDED(hr)) {
            ++stats_.confirmedHits;
            ++(graphics ? stats_.graphicsHits : stats_.computeHits);
            if (seen)
                ++(graphics ? stats_.graphicsSeedHits : stats_.computeSeedHits);
            if (prewarm)
                ++stats_.prewarmedPipelines;
            return Result<NativePso>::Ok(std::move(pso));
        }
        auto error = MakeError(lost, "LoadPipeline", hr, &device);
        if (error.Code() == ErrorCode::DeviceLost)
            return Result<NativePso>::Err(std::move(error));
        if (prewarm)
            return Result<NativePso>::Ok({});
        if (hr != E_INVALIDARG) {
            healthy_ = false;
            DUCT_LOG_WARN(kLogCategory, "Load failed: %s", std::string(error.Message()).c_str());
        }
    }
    if (HasLibrary())
        ++stats_.misses;
    const auto begin = Clock::now();
    HRESULT created;
    if constexpr (graphics)
        created = device.CreateGraphicsPipelineState(&desc, IID_PPV_ARGS(pso.GetAddressOf()));
    else
        created = device.CreateComputePipelineState(&desc, IID_PPV_ARGS(pso.GetAddressOf()));
    RecordTime(stats_.nativeCreateNs, stats_, begin);
    if (FAILED(created))
        return Result<NativePso>::Err(
            MakeError(lost, graphics ? "CreateGraphicsPipelineState" : "CreateComputePipelineState",
                      created, &device, ErrorCode::PipelineCreationFailed));
    if (!HasLibrary())
        return Result<NativePso>::Ok(std::move(pso));
    if (directory_.size() == kPipelineCacheKeyLimit && !directory_.contains(signature)) {
        healthy_ = false;
        DUCT_LOG_WARN(kLogCategory, "Pipeline recipe directory capacity reached");
        return Result<NativePso>::Ok(std::move(pso));
    }
    const auto stored = library_->StorePipeline(name.c_str(), pso.Get());
    if (SUCCEEDED(stored)) {
        directory_.insert(signature);
        dirty_ = true;
        return Result<NativePso>::Ok(std::move(pso));
    }
    auto error = MakeError(lost, "StorePipeline", stored, &device);
    if (error.Code() == ErrorCode::DeviceLost)
        return Result<NativePso>::Err(std::move(error));
    if (stored == E_INVALIDARG) {
        NativePso duplicate;
        const auto loaded = load(duplicate);
        if (SUCCEEDED(loaded)) {
            ++stats_.duplicateStores;
            directory_.insert(signature);
            return Result<NativePso>::Ok(std::move(pso));
        }
        auto duplicateError =
            MakeError(lost, "LoadPipeline after duplicate store", loaded, &device);
        if (duplicateError.Code() == ErrorCode::DeviceLost)
            return Result<NativePso>::Err(std::move(duplicateError));
        ++stats_.recipeMismatches;
        DUCT_LOG_ERROR(kLogCategory, "NameOrRecipeMismatch");
    } else {
        DUCT_LOG_WARN(kLogCategory, "Store failed: %s", std::string(error.Message()).c_str());
    }
    healthy_ = false;
    return Result<NativePso>::Ok(std::move(pso));
}

auto PipelineLibrary::Create(ID3D12Device& device, DeviceLostTracker& lost,
                             const D3D12_GRAPHICS_PIPELINE_STATE_DESC& desc,
                             PipelineRecipeSignature signature,
                             rhi::detail::PipelineCreationMode mode) -> Result<NativePso> {
    return CreateNative(device, lost, desc, signature, PipelineDomain::Graphics, mode);
}

auto PipelineLibrary::Create(ID3D12Device& device, DeviceLostTracker& lost,
                             const D3D12_COMPUTE_PIPELINE_STATE_DESC& desc,
                             PipelineRecipeSignature signature,
                             rhi::detail::PipelineCreationMode mode) -> Result<NativePso> {
    return CreateNative(device, lost, desc, signature, PipelineDomain::Compute, mode);
}

auto PipelineLibrary::Stats() const noexcept -> PipelineCacheStats {
    const std::lock_guard lock(mutex_);
    return stats_;
}

void PipelineLibrary::ObserveBind(bool& prewarmed) noexcept {
    if (prewarmed) {
        const std::lock_guard lock(mutex_);
        ++stats_.prewarmedThenUsed;
        prewarmed = false;
    }
}
auto PipelineLibrary::Export(DeviceLostTracker& lost, ID3D12Device& device)
    -> Result<PipelineCacheExport> {
    const std::lock_guard lock(mutex_);
    if (exported_)
        return Result<PipelineCacheExport>::Err(ErrorCode::InvalidState,
                                                "D3D12 pipeline cache already exported",
                                                ErrorSubsystem::Rendering);
    exported_ = true;
    if (!HasLibrary() || !dirty_)
        return Result<PipelineCacheExport>::Ok({});
    const auto bytes = library_->GetSerializedSize();
    if (bytes == 0 || bytes > kPipelineCacheBlobLimit)
        return Result<PipelineCacheExport>::Err(ErrorCode::InvalidData,
                                                "D3D12 serialized library exceeds cache limits",
                                                ErrorSubsystem::Rendering);
    PipelineCacheExport output;
    output.data.nativeBlob.resize(bytes);
    const auto hr = library_->Serialize(output.data.nativeBlob.data(), bytes);
    if (FAILED(hr))
        return Result<PipelineCacheExport>::Err(
            MakeError(lost, "SerializePipelineLibrary", hr, &device));
    output.data.directory.assign(directory_.begin(), directory_.end());
    return Result<PipelineCacheExport>::Ok(std::move(output));
}

void PipelineLibrary::Shutdown() noexcept {
    library_.Reset();
    seed_ = {};
}

} // namespace duct::rhi::d3d12
