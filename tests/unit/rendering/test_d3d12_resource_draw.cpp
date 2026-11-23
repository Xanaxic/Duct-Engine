#include "engine/rendering/d3d12/d3d12_gpu_allocator.h"

#include <gtest/gtest.h>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <directx/d3d12.h>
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
using duct::rhi::BackingBlockDesc;
using duct::rhi::BufferDesc;
using duct::rhi::BufferUsage;
using duct::rhi::Format;
using duct::rhi::GpuAllocationDomain;
using duct::rhi::GpuAllocationResourceKind;
using duct::rhi::GpuMappingCoherency;
using duct::rhi::GpuMemoryBudgetClass;
using duct::rhi::GpuMemoryDomain;
using duct::rhi::MemoryUsage;
using duct::rhi::PlacedResourceKind;
using duct::rhi::TextureDesc;
using duct::rhi::TextureDimension;
using duct::rhi::TextureUsage;
using duct::rhi::d3d12::GpuAllocator;
using duct::rhi::d3d12::GpuAllocatorInitInfo;
using duct::rhi::d3d12::GpuResourceAllocation;
using duct::rhi::d3d12::MakeBufferAllocationCreateInfo;
using duct::rhi::d3d12::MakeBufferResourceDesc;
using duct::rhi::d3d12::MakeTextureAllocationCreateInfo;
using duct::rhi::d3d12::MakeTextureResourceDesc;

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

[[nodiscard]] auto CreateWarpAllocator() -> Result<GpuAllocator> {
    auto deviceResult = CreateWarpAdapterAndDevice();
    if (deviceResult.IsErr()) {
        return Result<GpuAllocator>::Err(std::move(deviceResult).TakeError());
    }
    auto [adapter, device] = std::move(deviceResult).Unwrap();
    GpuAllocator allocator;
    auto init = allocator.Init(GpuAllocatorInitInfo{
        .adapter = adapter.Get(),
        .device = device.Get(),
        .enableDebugLabels = false,
        .enableGpuVirtualAddress = true,
    });
    if (init.IsErr()) {
        return Result<GpuAllocator>::Err(std::move(init).TakeError());
    }
    return Result<GpuAllocator>::Ok(std::move(allocator));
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

[[nodiscard]] auto MakeBackingDesc(PlacedResourceKind kinds) -> BackingBlockDesc {
    return BackingBlockDesc{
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
    GpuAllocator allocator = std::move(allocatorResult).Unwrap();

    const BufferDesc buffer = MakeBufferDesc();
    auto createInfo = MakeBufferAllocationCreateInfo(buffer);
    ASSERT_TRUE(createInfo.IsOk()) << createInfo.GetError().Message();
    auto resourceDesc = MakeBufferResourceDesc(buffer);
    ASSERT_TRUE(resourceDesc.IsOk()) << resourceDesc.GetError().Message();

    auto resource = allocator.CreateCommittedResource(createInfo.Unwrap(), resourceDesc.Unwrap(),
                                                      D3D12_RESOURCE_STATE_COMMON, nullptr);
    ASSERT_TRUE(resource.IsOk()) << resource.GetError().Message();
    GpuResourceAllocation allocation = std::move(resource).Unwrap();

    EXPECT_TRUE(allocation.allocation.IsValid());
    ASSERT_NE(allocation.resource.Get(), nullptr);
    EXPECT_EQ(allocation.allocation.GetResourceKind(), GpuAllocationResourceKind::Buffer);
    EXPECT_EQ(allocation.allocation.GetDomain(), GpuAllocationDomain::DeviceLocal);
    allocator.Release(allocation);
    EXPECT_EQ(allocator.GetStats().liveAllocationCount, 0u);
}

TEST(D3D12ResourceDraw, AllocatorMapsCpuVisibleUploadAndReadbackMemoryUsage) {
    auto upload = MakeBufferAllocationCreateInfo(MakeBufferDesc(MemoryUsage::CpuToGpu));
    ASSERT_TRUE(upload.IsOk()) << upload.GetError().Message();
    EXPECT_EQ(upload.Unwrap().domain, GpuAllocationDomain::Upload);

    auto readback = MakeBufferAllocationCreateInfo(MakeBufferDesc(MemoryUsage::GpuToCpu));
    ASSERT_TRUE(readback.IsOk()) << readback.GetError().Message();
    EXPECT_EQ(readback.Unwrap().domain, GpuAllocationDomain::Readback);
}

TEST(D3D12ResourceDraw, AllocatorCreatesBackingAndPlacedResourceThroughD3D12MA) {
    auto allocatorResult = CreateWarpAllocator();
    if (allocatorResult.IsErr()) {
        GTEST_SKIP() << allocatorResult.GetError().Message();
    }
    GpuAllocator allocator = std::move(allocatorResult).Unwrap();

    auto backing = allocator.AllocateBackingBlock(MakeBackingDesc(PlacedResourceKind::Buffer));
    ASSERT_TRUE(backing.IsOk()) << backing.GetError().Message();
    auto backingAllocation = std::move(backing).Unwrap();

    auto resourceDesc = MakeBufferResourceDesc(MakeBufferDesc());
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
    auto validDesc = MakeTextureResourceDesc(MakeTexture2DDesc());
    ASSERT_TRUE(validDesc.IsOk()) << validDesc.GetError().Message();

    TextureDesc storage = MakeTexture2DDesc();
    storage.usage = TextureUsage::Storage;
    auto storageResourceDesc = MakeTextureResourceDesc(storage);
    ASSERT_TRUE(storageResourceDesc.IsOk()) << storageResourceDesc.GetError().Message();
    EXPECT_EQ(storageResourceDesc.Unwrap().Flags, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);

    TextureDesc invalidUsage = storage;
    invalidUsage.format = Format::R8G8B8A8_SRGB;
    auto srgbStorageResourceDesc = MakeTextureResourceDesc(invalidUsage);
    ASSERT_TRUE(srgbStorageResourceDesc.IsErr());
    EXPECT_NE(std::string(srgbStorageResourceDesc.GetError().Message()).find("Storage"),
              std::string::npos);

    TextureDesc invalidSamples = MakeTexture2DDesc();
    invalidSamples.samples = 2;
    auto multisampleResourceDesc = MakeTextureResourceDesc(invalidSamples);
    ASSERT_TRUE(multisampleResourceDesc.IsErr());
    EXPECT_NE(std::string(multisampleResourceDesc.GetError().Message()).find("samples must be 1"),
              std::string::npos);

    auto multisampleAllocationInfo = MakeTextureAllocationCreateInfo(invalidSamples);
    ASSERT_TRUE(multisampleAllocationInfo.IsErr());
    EXPECT_NE(std::string(multisampleAllocationInfo.GetError().Message()).find("samples must be 1"),
              std::string::npos);
}
