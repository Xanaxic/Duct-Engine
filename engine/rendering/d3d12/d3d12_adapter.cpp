#include "d3d12_adapter.h"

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
#include <cstdio>
#include <cstring>
#include <string>
#include <tuple>
#include <type_traits>
#include <utility>

namespace duct::rhi::d3d12 {

namespace {

using Microsoft::WRL::ComPtr;

[[nodiscard]] auto HResultMessage(const char* operation, HRESULT result) -> std::string {
    char buffer[160]{};
    std::snprintf(buffer, sizeof(buffer), "%s failed (HRESULT=0x%08X)", operation,
                  static_cast<unsigned int>(static_cast<unsigned long>(result)));
    return std::string(buffer);
}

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
    const int writtenBytes = WideCharToMultiByte(CP_UTF8, 0, text, -1, output.data(),
                                                 requiredBytes, nullptr, nullptr);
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
        return Result<ComPtr<IDXGIFactory6>>::Err(ErrorCode::InvalidData,
                                                  HResultMessage("CreateDXGIFactory2", result));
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
        return Result<AdapterInfo>::Err(ErrorCode::InvalidData,
                                        HResultMessage("IDXGIAdapter1::GetDesc1", descResult));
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
        return Result<void>::Err(infoResult.GetError(), std::string(infoResult.GetMessage()));
    }

    AdapterInfo info = std::move(infoResult).Unwrap();
    if (!ContainsAdapterLuid(adapters, info)) {
        adapters.push_back(std::move(info));
    }
    return Result<void>::Ok();
}

} // namespace

auto EnumerateAdapterInfos() -> Result<std::vector<AdapterInfo>> {
    auto factoryResult = CreateFactory();
    if (factoryResult.IsErr()) {
        return Result<std::vector<AdapterInfo>>::Err(factoryResult.GetError(),
                                                     std::string(factoryResult.GetMessage()));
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
                ErrorCode::InvalidData,
                HResultMessage("IDXGIFactory::EnumAdapters1", enumResult));
        }

        auto addResult =
            AddAdapter(*adapter.Get(), static_cast<std::uint32_t>(adapters.size()), adapters);
        if (addResult.IsErr()) {
            return Result<std::vector<AdapterInfo>>::Err(addResult.GetError(),
                                                         std::string(addResult.GetMessage()));
        }
    }

    ComPtr<IDXGIAdapter1> warpAdapter;
    const HRESULT warpResult = factory->EnumWarpAdapter(IID_PPV_ARGS(warpAdapter.GetAddressOf()));
    if (SUCCEEDED(warpResult)) {
        auto addResult = AddAdapter(*warpAdapter.Get(), static_cast<std::uint32_t>(adapters.size()),
                                    adapters);
        if (addResult.IsErr()) {
            return Result<std::vector<AdapterInfo>>::Err(addResult.GetError(),
                                                         std::string(addResult.GetMessage()));
        }
    }

    if (adapters.empty()) {
        return Result<std::vector<AdapterInfo>>::Err(
            ErrorCode::InvalidData,
            "D3D12 adapter enumeration found no DXGI adapters or WARP adapter");
    }
    return Result<std::vector<AdapterInfo>>::Ok(std::move(adapters));
}

auto AdapterSupportsPresentation(const AdapterInfo& adapter) -> Result<bool> {
    if (adapter.backend != Backend::D3D12) {
        return Result<bool>::Err(ErrorCode::InvalidData,
                                 "D3D12 presentation query received a non-D3D12 adapter");
    }

    auto resolvedResult = FindAdapterWithInfo(adapter);
    if (resolvedResult.IsErr()) {
        return Result<bool>::Err(resolvedResult.GetError(),
                                 std::string(resolvedResult.GetMessage()));
    }
    return Result<bool>::Ok(resolvedResult.Unwrap().info.supportsRequiredFeatures);
}

auto ValidateSelectedAdapter(const AdapterInfo& adapter) -> Result<void> {
    auto adapterResult = FindAdapter(adapter);
    if (adapterResult.IsErr()) {
        return Result<void>::Err(adapterResult.GetError(),
                                 std::string(adapterResult.GetMessage()));
    }
    return Result<void>::Ok();
}

auto FindAdapter(const AdapterInfo& adapter) -> Result<ComPtr<IDXGIAdapter1>> {
    if (adapter.backend != Backend::D3D12) {
        return Result<ComPtr<IDXGIAdapter1>>::Err(
            ErrorCode::InvalidData, "D3D12 device creation received a non-D3D12 adapter");
    }

    auto resolvedResult = FindAdapterWithInfo(adapter);
    if (resolvedResult.IsErr()) {
        return Result<ComPtr<IDXGIAdapter1>>::Err(resolvedResult.GetError(),
                                                  std::string(resolvedResult.GetMessage()));
    }

    ResolvedD3D12Adapter resolved = std::move(resolvedResult).Unwrap();
    if (!resolved.info.supportsRequiredFeatures) {
        return Result<ComPtr<IDXGIAdapter1>>::Err(
            ErrorCode::InvalidData,
            "Selected D3D12 adapter does not support required D3D12 features");
    }
    return Result<ComPtr<IDXGIAdapter1>>::Ok(std::move(resolved.adapter));
}

auto FindAdapterWithInfo(const AdapterInfo& adapter) -> Result<ResolvedD3D12Adapter> {
    if (adapter.backend != Backend::D3D12) {
        return Result<ResolvedD3D12Adapter>::Err(
            ErrorCode::InvalidData, "D3D12 adapter resolve received a non-D3D12 adapter");
    }

    auto factoryResult = CreateFactory();
    if (factoryResult.IsErr()) {
        return Result<ResolvedD3D12Adapter>::Err(factoryResult.GetError(),
                                                 std::string(factoryResult.GetMessage()));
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
                ErrorCode::InvalidData,
                HResultMessage("IDXGIFactory::EnumAdapters1", enumResult));
        }

        auto candidateResult = BuildAdapterInfo(
            *candidateAdapter.Get(), static_cast<std::uint32_t>(seenAdapters.size()));
        if (candidateResult.IsErr()) {
            return Result<ResolvedD3D12Adapter>::Err(
                candidateResult.GetError(), std::string(candidateResult.GetMessage()));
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
            return Result<ResolvedD3D12Adapter>::Err(
                candidateResult.GetError(), std::string(candidateResult.GetMessage()));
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

    return Result<ResolvedD3D12Adapter>::Err(
        ErrorCode::InvalidData, "Selected D3D12 adapter was not found during adapter resolve");
}

} // namespace duct::rhi::d3d12
