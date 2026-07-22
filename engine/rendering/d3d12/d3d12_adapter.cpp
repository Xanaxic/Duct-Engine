#include "d3d12_adapter.h"

#include "d3d12_debug.h"
#include "d3d12_device_lost.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <Windows.h>
#include <d3d12.h>
#include <dxgi1_6.h>
#include <wrl/client.h>

#ifdef GetMessage
#undef GetMessage
#endif

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <string>
#include <tuple>
#include <type_traits>
#include <utility>

namespace duct::rhi::d3d12 {

namespace {

using Microsoft::WRL::ComPtr;

[[nodiscard]] auto WideToUtf8(const WCHAR* text) -> std::string {
    if (text == nullptr || text[0] == L'\0') {
        return "Unnamed D3D12 adapter";
    }

    const int requiredBytes =
        WideCharToMultiByte(CP_UTF8, 0, text, -1, nullptr, 0, nullptr, nullptr);
    if (requiredBytes <= 1) {
        return "Unnamed D3D12 adapter";
    }

    std::string output(static_cast<std::size_t>(requiredBytes), '\0');
    const int writtenBytes =
        WideCharToMultiByte(CP_UTF8, 0, text, -1, output.data(), requiredBytes, nullptr, nullptr);
    if (writtenBytes <= 1) {
        return "Unnamed D3D12 adapter";
    }
    if (!output.empty() && output.back() == '\0') {
        output.pop_back();
    }
    return output;
}

[[nodiscard]] auto CreateFactory() -> Result<ComPtr<IDXGIFactory6>> {
    ComPtr<IDXGIFactory6> factory;
    const HRESULT result = CreateDXGIFactory2(0, IID_PPV_ARGS(factory.GetAddressOf()));
    if (FAILED(result)) {
        return Result<ComPtr<IDXGIFactory6>>::Err(
            MakeD3D12Error("CreateDXGIFactory2", result, ErrorCode::InvalidData));
    }
    return Result<ComPtr<IDXGIFactory6>>::Ok(std::move(factory));
}

[[nodiscard]] auto QueryAdapterType(ID3D12Device* device, bool softwareAdapter) -> AdapterType {
    if (softwareAdapter) {
        return AdapterType::Software;
    }
    if (device == nullptr) {
        return AdapterType::Other;
    }

    D3D12_FEATURE_DATA_ARCHITECTURE1 architecture{};
    architecture.NodeIndex = 0;
    const HRESULT architectureResult = device->CheckFeatureSupport(
        D3D12_FEATURE_ARCHITECTURE1, &architecture, sizeof(architecture));
    if (FAILED(architectureResult)) {
        return AdapterType::Other;
    }
    return architecture.UMA == TRUE ? AdapterType::IntegratedGpu : AdapterType::DiscreteGpu;
}

[[nodiscard]] auto BuildAdapterInfo(IDXGIAdapter1& adapter, std::uint32_t ordinal)
    -> Result<AdapterInfo> {
    DXGI_ADAPTER_DESC1 desc{};
    const HRESULT descResult = adapter.GetDesc1(&desc);
    if (FAILED(descResult)) {
        return Result<AdapterInfo>::Err(
            MakeD3D12Error("IDXGIAdapter1::GetDesc1", descResult, ErrorCode::InvalidData));
    }

    const bool softwareAdapter = (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) != 0;
    ComPtr<ID3D12Device> probeDevice;
    HRESULT probeResult = E_FAIL;
    if (softwareAdapter) {
        probeResult =
            D3D12CreateDevice(&adapter, D3D_FEATURE_LEVEL_11_0, __uuidof(ID3D12Device), nullptr);
    } else {
        probeResult = D3D12CreateDevice(&adapter, D3D_FEATURE_LEVEL_11_0,
                                        IID_PPV_ARGS(probeDevice.GetAddressOf()));
    }
    const bool supportsD3D12 = SUCCEEDED(probeResult);

    AdapterInfo info{};
    info.name = WideToUtf8(desc.Description);
    info.dedicatedMemoryBytes = static_cast<std::uint64_t>(desc.DedicatedVideoMemory);
    info.runtimeOrdinal = ordinal;
    info.maxTexture2DDimension = D3D12_REQ_TEXTURE2D_U_OR_V_DIMENSION;
    info.vendorId = desc.VendorId;
    info.deviceId = desc.DeviceId;
    info.backend = Backend::D3D12;
    info.type = QueryAdapterType(probeDevice.Get(), softwareAdapter);
    info.supportsRequiredFeatures = supportsD3D12;

    using AdapterLuidStorage =
        std::remove_cvref_t<decltype(std::declval<AdapterInfo>().adapterLuid)>;
    static_assert(sizeof(LUID) == std::tuple_size_v<AdapterLuidStorage>);
    std::memcpy(info.adapterLuid.data(), &desc.AdapterLuid, info.adapterLuid.size());
    info.hasAdapterLuid = true;
    return Result<AdapterInfo>::Ok(std::move(info));
}

[[nodiscard]] auto AdapterIdentityMatches(const AdapterInfo& requested,
                                          const AdapterInfo& candidate) noexcept -> bool {
    if (requested.backend != Backend::D3D12 || candidate.backend != Backend::D3D12) {
        return false;
    }
    if (requested.hasAdapterLuid && candidate.hasAdapterLuid) {
        return requested.adapterLuid == candidate.adapterLuid;
    }
    return requested.vendorId == candidate.vendorId && requested.deviceId == candidate.deviceId &&
           requested.runtimeOrdinal == candidate.runtimeOrdinal;
}

[[nodiscard]] auto ContainsAdapterLuid(const std::vector<AdapterInfo>& adapters,
                                       const AdapterInfo& candidate) noexcept -> bool {
    if (!candidate.hasAdapterLuid) {
        return false;
    }
    return std::any_of(adapters.begin(), adapters.end(), [&candidate](const AdapterInfo& adapter) {
        return adapter.hasAdapterLuid && adapter.adapterLuid == candidate.adapterLuid;
    });
}

[[nodiscard]] auto AddAdapter(IDXGIAdapter1& adapter, std::uint32_t ordinal,
                              std::vector<AdapterInfo>& adapters) -> Result<void> {
    auto infoResult = BuildAdapterInfo(adapter, ordinal);
    if (infoResult.IsErr()) {
        return Result<void>::Err(std::move(infoResult).TakeError());
    }

    AdapterInfo info = std::move(infoResult).Unwrap();
    if (!ContainsAdapterLuid(adapters, info)) {
        adapters.push_back(std::move(info));
    }
    return Result<void>::Ok();
}

} // namespace

auto EnumerateAdapterInfos(const RHIConfig& config) -> Result<std::vector<AdapterInfo>> {
    auto diagnostics = ConfigureD3D12PreDeviceDiagnostics(config);
    if (diagnostics.IsErr()) {
        return Result<std::vector<AdapterInfo>>::Err(std::move(diagnostics).TakeError());
    }
    auto factoryResult = CreateFactory();
    if (factoryResult.IsErr()) {
        return Result<std::vector<AdapterInfo>>::Err(std::move(factoryResult).TakeError());
    }

    ComPtr<IDXGIFactory6> factory = std::move(factoryResult).Unwrap();
    std::vector<AdapterInfo> adapters;

    for (UINT index = 0;; ++index) {
        ComPtr<IDXGIAdapter1> adapter;
        const HRESULT enumResult = factory->EnumAdapters1(index, adapter.GetAddressOf());
        if (enumResult == DXGI_ERROR_NOT_FOUND) {
            break;
        }
        if (FAILED(enumResult)) {
            return Result<std::vector<AdapterInfo>>::Err(
                MakeD3D12Error("IDXGIFactory::EnumAdapters1", enumResult, ErrorCode::InvalidData));
        }

        auto addResult =
            AddAdapter(*adapter.Get(), static_cast<std::uint32_t>(adapters.size()), adapters);
        if (addResult.IsErr()) {
            return Result<std::vector<AdapterInfo>>::Err(std::move(addResult).TakeError());
        }
    }

    ComPtr<IDXGIAdapter1> warpAdapter;
    const HRESULT warpResult = factory->EnumWarpAdapter(IID_PPV_ARGS(warpAdapter.GetAddressOf()));
    if (SUCCEEDED(warpResult)) {
        auto addResult =
            AddAdapter(*warpAdapter.Get(), static_cast<std::uint32_t>(adapters.size()), adapters);
        if (addResult.IsErr()) {
            return Result<std::vector<AdapterInfo>>::Err(std::move(addResult).TakeError());
        }
    }

    if (adapters.empty()) {
        Error error{ErrorCode::InvalidData,
                    "D3D12 adapter enumeration found no DXGI adapters or WARP adapter",
                    duct::ErrorSubsystem::Rendering};
        if (FAILED(warpResult)) {
            error = std::move(error).WithRelated(MakeD3D12Error(
                "IDXGIFactory::EnumWarpAdapter", warpResult, ErrorCode::InvalidData));
        }
        return Result<std::vector<AdapterInfo>>::Err(std::move(error));
    }
    return Result<std::vector<AdapterInfo>>::Ok(std::move(adapters));
}

auto AdapterSupportsPresentation(const AdapterInfo& adapter) -> Result<bool> {
    if (adapter.backend != Backend::D3D12) {
        return Result<bool>::Err(ErrorCode::InvalidData,
                                 "D3D12 presentation query received a non-D3D12 adapter",
                                 duct::ErrorSubsystem::Rendering);
    }

    auto resolvedResult = FindAdapterWithInfo(adapter);
    if (resolvedResult.IsErr()) {
        return Result<bool>::Err(std::move(resolvedResult).TakeError());
    }
    return Result<bool>::Ok(resolvedResult.Unwrap().info.supportsRequiredFeatures);
}

auto ValidateSelectedAdapter(const AdapterInfo& adapter) -> Result<void> {
    auto adapterResult = FindAdapter(adapter);
    if (adapterResult.IsErr()) {
        return Result<void>::Err(std::move(adapterResult).TakeError());
    }
    return Result<void>::Ok();
}

auto FindAdapter(const AdapterInfo& adapter) -> Result<ComPtr<IDXGIAdapter1>> {
    if (adapter.backend != Backend::D3D12) {
        return Result<ComPtr<IDXGIAdapter1>>::Err(
            ErrorCode::InvalidData, "D3D12 device creation received a non-D3D12 adapter",
            duct::ErrorSubsystem::Rendering);
    }

    auto resolvedResult = FindAdapterWithInfo(adapter);
    if (resolvedResult.IsErr()) {
        return Result<ComPtr<IDXGIAdapter1>>::Err(std::move(resolvedResult).TakeError());
    }

    ResolvedD3D12Adapter resolved = std::move(resolvedResult).Unwrap();
    if (!resolved.info.supportsRequiredFeatures) {
        return Result<ComPtr<IDXGIAdapter1>>::Err(
            ErrorCode::InvalidData,
            "Selected D3D12 adapter does not support required D3D12 features",
            duct::ErrorSubsystem::Rendering);
    }
    return Result<ComPtr<IDXGIAdapter1>>::Ok(std::move(resolved.adapter));
}

auto FindAdapterWithInfo(const AdapterInfo& adapter) -> Result<ResolvedD3D12Adapter> {
    if (adapter.backend != Backend::D3D12) {
        return Result<ResolvedD3D12Adapter>::Err(
            ErrorCode::InvalidData, "D3D12 adapter resolve received a non-D3D12 adapter",
            duct::ErrorSubsystem::Rendering);
    }

    auto factoryResult = CreateFactory();
    if (factoryResult.IsErr()) {
        return Result<ResolvedD3D12Adapter>::Err(std::move(factoryResult).TakeError());
    }

    ComPtr<IDXGIFactory6> factory = std::move(factoryResult).Unwrap();
    std::vector<AdapterInfo> seenAdapters;

    for (UINT index = 0;; ++index) {
        ComPtr<IDXGIAdapter1> candidateAdapter;
        const HRESULT enumResult = factory->EnumAdapters1(index, candidateAdapter.GetAddressOf());
        if (enumResult == DXGI_ERROR_NOT_FOUND) {
            break;
        }
        if (FAILED(enumResult)) {
            return Result<ResolvedD3D12Adapter>::Err(
                MakeD3D12Error("IDXGIFactory::EnumAdapters1", enumResult, ErrorCode::InvalidData));
        }

        auto candidateResult = BuildAdapterInfo(*candidateAdapter.Get(),
                                                static_cast<std::uint32_t>(seenAdapters.size()));
        if (candidateResult.IsErr()) {
            return Result<ResolvedD3D12Adapter>::Err(std::move(candidateResult).TakeError());
        }
        AdapterInfo candidate = std::move(candidateResult).Unwrap();
        if (ContainsAdapterLuid(seenAdapters, candidate)) {
            continue;
        }
        seenAdapters.push_back(candidate);

        if (AdapterIdentityMatches(adapter, candidate)) {
            return Result<ResolvedD3D12Adapter>::Ok(ResolvedD3D12Adapter{
                .adapter = std::move(candidateAdapter),
                .info = std::move(candidate),
            });
        }
    }

    ComPtr<IDXGIAdapter1> warpAdapter;
    const HRESULT warpResult = factory->EnumWarpAdapter(IID_PPV_ARGS(warpAdapter.GetAddressOf()));
    if (SUCCEEDED(warpResult)) {
        auto candidateResult =
            BuildAdapterInfo(*warpAdapter.Get(), static_cast<std::uint32_t>(seenAdapters.size()));
        if (candidateResult.IsErr()) {
            return Result<ResolvedD3D12Adapter>::Err(std::move(candidateResult).TakeError());
        }
        AdapterInfo candidate = std::move(candidateResult).Unwrap();
        if (!ContainsAdapterLuid(seenAdapters, candidate) &&
            AdapterIdentityMatches(adapter, candidate)) {
            return Result<ResolvedD3D12Adapter>::Ok(ResolvedD3D12Adapter{
                .adapter = std::move(warpAdapter),
                .info = std::move(candidate),
            });
        }
    }

    Error error{ErrorCode::InvalidData,
                "Selected D3D12 adapter was not found during adapter resolve",
                duct::ErrorSubsystem::Rendering};
    if (FAILED(warpResult)) {
        error = std::move(error).WithRelated(
            MakeD3D12Error("IDXGIFactory::EnumWarpAdapter", warpResult, ErrorCode::InvalidData));
    }
    return Result<ResolvedD3D12Adapter>::Err(std::move(error));
}

} // namespace duct::rhi::d3d12
