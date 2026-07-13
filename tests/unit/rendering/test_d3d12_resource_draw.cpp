#include "engine/rendering/d3d12/d3d12_gpu_allocator.h"

#include <gtest/gtest.h>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <d3d12.h>
#include <dxgi1_6.h>
#include <wrl/client.h>

#ifdef GetMessage
#undef GetMessage
#endif

#include <cstdint>
#include <string>
#include <utility>

namespace {

using Microsoft::WRL::ComPtr;

using duct::ErrorCode;
using duct::Result;
using duct::rhi::BufferDesc;
using duct::rhi::BufferUsage;
using duct::rhi::Format;
using duct::rhi::GpuMappingCoherency;
using duct::rhi::GpuMemoryBudgetClass;
using duct::rhi::GpuMemoryDomain;
using duct::rhi::MemoryUsage;
using duct::rhi::RhiBackingBlockDesc;
using duct::rhi::RhiPlacedResourceKind;
using duct::rhi::TextureDesc;
using duct::rhi::TextureDimension;
using duct::rhi::TextureUsage;
using duct::rhi::d3d12::D3D12GpuAllocationDomain;
using duct::rhi::d3d12::D3D12GpuAllocationResourceKind;
using duct::rhi::d3d12::D3D12GpuAllocator;
using duct::rhi::d3d12::D3D12GpuAllocatorInitInfo;
using duct::rhi::d3d12::D3D12GpuResourceAllocation;
using duct::rhi::d3d12::MakeD3D12BufferAllocationCreateInfo;
using duct::rhi::d3d12::MakeD3D12BufferResourceDesc;
using duct::rhi::d3d12::MakeD3D12TextureAllocationCreateInfo;
using duct::rhi::d3d12::MakeD3D12TextureResourceDesc;

[[nodiscard]] auto HResultMessage(const char* operation, HRESULT result) -> std::string {
    return std::string(operation) + " failed with HRESULT=0x" +
           std::to_string(static_cast<unsigned int>(static_cast<unsigned long>(result)));
}

[[nodiscard]] auto CreateWarpAdapterAndDevice()
    -> Result<std::pair<ComPtr<IDXGIAdapter>, ComPtr<ID3D12Device>>> {
    ComPtr<IDXGIFactory6> factory;
    HRESULT result = CreateDXGIFactory2(0, IID_PPV_ARGS(factory.GetAddressOf()));
    if (FAILED(result)) {
        return Result<std::pair<ComPtr<IDXGIAdapter>, ComPtr<ID3D12Device>>>::Err(
            ErrorCode::InvalidData, HResultMessage("CreateDXGIFactory2", result),
            duct::ErrorSubsystem::Rendering);
    }

    ComPtr<IDXGIAdapter> adapter;
    result = factory->EnumWarpAdapter(IID_PPV_ARGS(adapter.GetAddressOf()));
    if (FAILED(result)) {
        return Result<std::pair<ComPtr<IDXGIAdapter>, ComPtr<ID3D12Device>>>::Err(
            ErrorCode::InvalidData, HResultMessage("IDXGIFactory::EnumWarpAdapter", result),
            duct::ErrorSubsystem::Rendering);
    }

    ComPtr<ID3D12Device> device;
    result = D3D12CreateDevice(adapter.Get(), D3D_FEATURE_LEVEL_11_0,
                               IID_PPV_ARGS(device.GetAddressOf()));
    if (FAILED(result)) {
        return Result<std::pair<ComPtr<IDXGIAdapter>, ComPtr<ID3D12Device>>>::Err(
            ErrorCode::InvalidData, HResultMessage("D3D12CreateDevice(WARP)", result),
            duct::ErrorSubsystem::Rendering);
    }
    return Result<std::pair<ComPtr<IDXGIAdapter>, ComPtr<ID3D12Device>>>::Ok(
        {std::move(adapter), std::move(device)});
}

[[nodiscard]] auto CreateWarpAllocator() -> Result<D3D12GpuAllocator> {
    auto deviceResult = CreateWarpAdapterAndDevice();
    if (deviceResult.IsErr()) {
        return Result<D3D12GpuAllocator>::Err(std::move(deviceResult).TakeError());
    }
    auto [adapter, device] = std::move(deviceResult).Unwrap();
    D3D12GpuAllocator allocator;
    auto init = allocator.Init(D3D12GpuAllocatorInitInfo{
        .adapter = adapter.Get(),
        .device = device.Get(),
        .enableDebugLabels = false,
        .enableGpuVirtualAddress = true,
    });
    if (init.IsErr()) {
        return Result<D3D12GpuAllocator>::Err(std::move(init).TakeError());
    }
    return Result<D3D12GpuAllocator>::Ok(std::move(allocator));
}

[[nodiscard]] auto MakeBufferDesc(MemoryUsage memoryUsage = MemoryUsage::GpuOnly) -> BufferDesc {
    return BufferDesc{
        .size = 4096,
        .usage = BufferUsage::Vertex | BufferUsage::TransferDst,
        .memoryUsage = memoryUsage,
        .debugName = "phase3 vertex buffer",
    };
}

[[nodiscard]] auto MakeTexture2DDesc() -> TextureDesc {
    return TextureDesc{
        .width = 16,
        .height = 16,
        .depth = 1,
        .mipLevels = 1,
        .arrayLayers = 1,
        .format = Format::R8G8B8A8_UNorm,
        .dimension = TextureDimension::Texture2D,
        .usage = TextureUsage::Sampled | TextureUsage::TransferDst,
        .samples = 1,
        .debugName = "phase3 texture2d",
    };
}

[[nodiscard]] auto MakeBackingDesc(RhiPlacedResourceKind kinds) -> RhiBackingBlockDesc {
    return RhiBackingBlockDesc{
        .size = 65536,
        .alignment = 65536,
        .requiredResourceSize = 4096,
        .requiredResourceAlignment = 256,
        .memoryTypeBits = 0x1,
        .domain = GpuMemoryDomain::DeviceLocal,
        .allowedResourceKinds = kinds,
        .mappingCoherency = GpuMappingCoherency::NonMappable,
        .budgetClass = GpuMemoryBudgetClass::Default,
        .debugName = "phase3 backing block",
    };
}

} // namespace

TEST(D3D12ResourceDraw, AllocatorCreatesCommittedBufferThroughD3D12MA) {
    auto allocatorResult = CreateWarpAllocator();
    if (allocatorResult.IsErr()) {
        GTEST_SKIP() << allocatorResult.GetError().Message();
    }
    D3D12GpuAllocator allocator = std::move(allocatorResult).Unwrap();

    const BufferDesc buffer = MakeBufferDesc();
    auto createInfo = MakeD3D12BufferAllocationCreateInfo(buffer);
    ASSERT_TRUE(createInfo.IsOk()) << createInfo.GetError().Message();
    auto resourceDesc = MakeD3D12BufferResourceDesc(buffer);
    ASSERT_TRUE(resourceDesc.IsOk()) << resourceDesc.GetError().Message();

    auto resource = allocator.CreateCommittedResource(createInfo.Unwrap(), resourceDesc.Unwrap(),
                                                      D3D12_RESOURCE_STATE_COMMON, nullptr);
    ASSERT_TRUE(resource.IsOk()) << resource.GetError().Message();
    D3D12GpuResourceAllocation allocation = std::move(resource).Unwrap();

    EXPECT_TRUE(allocation.allocation.IsValid());
    ASSERT_NE(allocation.resource.Get(), nullptr);
    EXPECT_EQ(allocation.allocation.GetResourceKind(), D3D12GpuAllocationResourceKind::Buffer);
    EXPECT_EQ(allocation.allocation.GetDomain(), D3D12GpuAllocationDomain::DeviceLocal);
    allocator.Release(allocation);
    EXPECT_EQ(allocator.GetStats().liveAllocationCount, 0u);
}

TEST(D3D12ResourceDraw, AllocatorMapsCpuVisibleUploadAndReadbackMemoryUsage) {
    auto upload = MakeD3D12BufferAllocationCreateInfo(MakeBufferDesc(MemoryUsage::CpuToGpu));
    ASSERT_TRUE(upload.IsOk()) << upload.GetError().Message();
    EXPECT_EQ(upload.Unwrap().domain, D3D12GpuAllocationDomain::Upload);

    auto readback = MakeD3D12BufferAllocationCreateInfo(MakeBufferDesc(MemoryUsage::GpuToCpu));
    ASSERT_TRUE(readback.IsOk()) << readback.GetError().Message();
    EXPECT_EQ(readback.Unwrap().domain, D3D12GpuAllocationDomain::Readback);
}

TEST(D3D12ResourceDraw, AllocatorCreatesBackingAndPlacedResourceThroughD3D12MA) {
    auto allocatorResult = CreateWarpAllocator();
    if (allocatorResult.IsErr()) {
        GTEST_SKIP() << allocatorResult.GetError().Message();
    }
    D3D12GpuAllocator allocator = std::move(allocatorResult).Unwrap();

    auto backing = allocator.AllocateBackingBlock(MakeBackingDesc(RhiPlacedResourceKind::Buffer));
    ASSERT_TRUE(backing.IsOk()) << backing.GetError().Message();
    auto backingAllocation = std::move(backing).Unwrap();

    auto resourceDesc = MakeD3D12BufferResourceDesc(MakeBufferDesc());
    ASSERT_TRUE(resourceDesc.IsOk()) << resourceDesc.GetError().Message();
    auto placed = allocator.CreatePlacedResource(backingAllocation, 0, resourceDesc.Unwrap(),
                                                 D3D12_RESOURCE_STATE_COMMON, nullptr);
    ASSERT_TRUE(placed.IsOk()) << placed.GetError().Message();
    auto placedResource = std::move(placed).Unwrap();
    ASSERT_NE(placedResource.Get(), nullptr);

    placedResource.Reset();
    allocator.Release(backingAllocation);
    EXPECT_EQ(allocator.GetStats().liveAllocationCount, 0u);
}

TEST(D3D12ResourceDraw, TextureDescriptionsFailExplicitlyBeforeNativeCreate) {
    auto validDesc = MakeD3D12TextureResourceDesc(MakeTexture2DDesc());
    ASSERT_TRUE(validDesc.IsOk()) << validDesc.GetError().Message();

    TextureDesc invalidUsage = MakeTexture2DDesc();
    invalidUsage.usage = TextureUsage::Storage;
    auto storageResourceDesc = MakeD3D12TextureResourceDesc(invalidUsage);
    ASSERT_TRUE(storageResourceDesc.IsErr());
    EXPECT_NE(std::string(storageResourceDesc.GetError().Message()).find("Storage"),
              std::string::npos);

    TextureDesc invalidSamples = MakeTexture2DDesc();
    invalidSamples.samples = 2;
    auto multisampleResourceDesc = MakeD3D12TextureResourceDesc(invalidSamples);
    ASSERT_TRUE(multisampleResourceDesc.IsErr());
    EXPECT_NE(std::string(multisampleResourceDesc.GetError().Message()).find("samples must be 1"),
              std::string::npos);

    auto multisampleAllocationInfo = MakeD3D12TextureAllocationCreateInfo(invalidSamples);
    ASSERT_TRUE(multisampleAllocationInfo.IsErr());
    EXPECT_NE(std::string(multisampleAllocationInfo.GetError().Message()).find("samples must be 1"),
              std::string::npos);
}
