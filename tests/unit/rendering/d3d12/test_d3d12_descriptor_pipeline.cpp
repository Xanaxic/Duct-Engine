#include "engine/rendering/d3d12/d3d12_adapter.h"
#include "engine/rendering/d3d12/d3d12_descriptor_storage.h"
#include "engine/rendering/d3d12/d3d12_pipeline.h"
#include "engine/rendering/d3d12/d3d12_resource_registry.h"
#include "engine/rendering/d3d12/d3d12_root_signature.h"
#include "engine/rendering/d3d12/d3d12_shader.h"
#include "engine/rendering/shader_system/shader_library.h"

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
#ifdef CreateWindow
#undef CreateWindow
#endif

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

TEST(D3D12InlineRayQuery, RequiresDxrTierElevenAndShaderModelSixFive) {
    using duct::rhi::d3d12::SupportsInlineRayQuery;
    EXPECT_FALSE(SupportsInlineRayQuery(D3D12_RAYTRACING_TIER_1_0, D3D_SHADER_MODEL_6_5));
    EXPECT_FALSE(SupportsInlineRayQuery(D3D12_RAYTRACING_TIER_1_1, D3D_SHADER_MODEL_6_4));
    EXPECT_TRUE(SupportsInlineRayQuery(D3D12_RAYTRACING_TIER_1_1, D3D_SHADER_MODEL_6_5));
}

using Microsoft::WRL::ComPtr;

using duct::ErrorCode;
using duct::Result;
using duct::rhi::BindGroupLayoutDesc;
using duct::rhi::BindGroupLayoutEntry;
using duct::rhi::BindingType;
using duct::rhi::BlendFactor;
using duct::rhi::BlendOp;
using duct::rhi::CompareOp;
using duct::rhi::Format;
using duct::rhi::PushConstantRange;
using duct::rhi::ShaderBytecodeFormat;
using duct::rhi::ShaderModuleDesc;
using duct::rhi::ShaderStage;
using duct::rhi::ShaderStageMask;
using duct::rhi::VertexAttributeDesc;
using duct::rhi::VertexBufferLayoutDesc;
using duct::rhi::VertexFormat;
using duct::rhi::d3d12::BuildRootSignaturePlan;
using duct::rhi::d3d12::DescriptorAllocation;
using duct::rhi::d3d12::DescriptorHeapKind;
using duct::rhi::d3d12::DescriptorStorage;
using duct::rhi::d3d12::DescriptorStorageBudget;
using duct::rhi::d3d12::DescriptorTablePlan;
using duct::rhi::d3d12::GraphicsPipeline;
using duct::rhi::d3d12::GraphicsPipelineDesc;
using duct::rhi::d3d12::RootSignature;
using duct::rhi::d3d12::RootSignatureDesc;
using duct::rhi::d3d12::RootSignaturePlan;
using duct::rhi::d3d12::ShaderModule;
using duct::rhi::d3d12::ShaderReflection;
using duct::rhi::d3d12::ShaderResourceBinding;
using duct::rhi::d3d12::ShaderResourceKind;
using duct::rhi::d3d12::ValidateBindlessTier;
using duct::rhi::d3d12::ValidateRootSignatureCompatibility;

[[nodiscard]] auto HResultMessage(const char* operation, HRESULT result) -> std::string {
    char buffer[176]{};
    std::snprintf(buffer, sizeof(buffer), "%s failed (HRESULT=0x%08X)", operation,
                  static_cast<unsigned int>(static_cast<unsigned long>(result)));
    return std::string(buffer);
}

[[nodiscard]] auto FixturePath(const char* name) -> std::filesystem::path {
    return std::filesystem::path(DUCT_D3D12_FIXTURE_DIR) / name;
}

[[nodiscard]] auto ReadFixture(const char* name) -> std::vector<std::byte> {
    const std::filesystem::path path = FixturePath(name);
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file) {
        ADD_FAILURE() << "Failed to open fixture: " << path.string();
        return {};
    }

    const std::streamsize size = file.tellg();
    if (size < 0) {
        ADD_FAILURE() << "Failed to read fixture size: " << path.string();
        return {};
    }

    std::vector<std::byte> data(static_cast<std::size_t>(size));
    file.seekg(0, std::ios::beg);
    file.read(reinterpret_cast<char*>(data.data()), size);
    if (!file) {
        ADD_FAILURE() << "Failed to read fixture: " << path.string();
        return {};
    }
    return data;
}

[[nodiscard]] auto MakeShaderDesc(std::span<const std::byte> bytecode, ShaderStage stage,
                                  const char* entryPoint) -> ShaderModuleDesc {
    ShaderModuleDesc desc;
    desc.format = ShaderBytecodeFormat::Dxil;
    desc.stage = stage;
    desc.bytecode = bytecode;
    desc.entryPoint = entryPoint;
    return desc;
}

[[nodiscard]] auto IsMissingDxCompiler(std::string_view message) -> bool {
    return message.find("dxcompiler.dll") != std::string_view::npos;
}

[[nodiscard]] auto CreateWarpDevice() -> Result<ComPtr<ID3D12Device>> {
    ComPtr<IDXGIFactory6> factory;
    HRESULT result = CreateDXGIFactory2(0, IID_PPV_ARGS(factory.GetAddressOf()));
    if (FAILED(result)) {
        return Result<ComPtr<ID3D12Device>>::Err(ErrorCode::InvalidData,
                                                 HResultMessage("CreateDXGIFactory2", result),
                                                 duct::ErrorSubsystem::Rendering);
    }

    ComPtr<IDXGIAdapter> adapter;
    result = factory->EnumWarpAdapter(IID_PPV_ARGS(adapter.GetAddressOf()));
    if (FAILED(result)) {
        return Result<ComPtr<ID3D12Device>>::Err(
            ErrorCode::InvalidData, HResultMessage("IDXGIFactory::EnumWarpAdapter", result),
            duct::ErrorSubsystem::Rendering);
    }

    ComPtr<ID3D12Device> device;
    result = D3D12CreateDevice(adapter.Get(), D3D_FEATURE_LEVEL_11_0,
                               IID_PPV_ARGS(device.GetAddressOf()));
    if (FAILED(result)) {
        return Result<ComPtr<ID3D12Device>>::Err(ErrorCode::InvalidData,
                                                 HResultMessage("D3D12CreateDevice(WARP)", result),
                                                 duct::ErrorSubsystem::Rendering);
    }
    return Result<ComPtr<ID3D12Device>>::Ok(std::move(device));
}

[[nodiscard]] auto LoadShader(const char* fixture, ShaderStage stage, const char* entryPoint)
    -> Result<ShaderModule> {
    const std::vector<std::byte> bytecode = ReadFixture(fixture);
    if (bytecode.empty()) {
        return Result<ShaderModule>::Err(ErrorCode::InvalidData, "D3D12 shader fixture is empty",
                                         duct::ErrorSubsystem::Rendering);
    }
    return ShaderModule::Create(MakeShaderDesc(bytecode, stage, entryPoint));
}

[[nodiscard]] auto MakeFixtureLayoutEntries() -> std::array<BindGroupLayoutEntry, 2> {
    return {
        BindGroupLayoutEntry{0, BindingType::UniformBuffer, ShaderStageMask::Fragment, 1},
        BindGroupLayoutEntry{1, BindingType::CombinedImageSampler, ShaderStageMask::Fragment, 1},
    };
}

[[nodiscard]] auto FindTable(const RootSignaturePlan& plan, bool sampler, std::uint32_t binding)
    -> const DescriptorTablePlan* {
    for (const auto& root : plan.tables) {
        const auto& table = (*root.group)[root.groupTableIndex];
        if (table.sampler == sampler && std::ranges::any_of(table.bindings, [=](const auto& entry) {
                return entry.binding == binding;
            }))
            return &table;
    }
    return nullptr;
}

[[nodiscard]] auto BuildFixtureRootSignatureDesc(const BindGroupLayoutDesc& layout,
                                                 std::span<const ShaderReflection> reflections = {})
    -> RootSignatureDesc {
    RootSignatureDesc desc;
    desc.bindGroupLayouts = std::span<const BindGroupLayoutDesc>(&layout, 1);
    desc.shaderReflections = reflections;
    desc.debugName = "d3d12 fixture root signature";
    return desc;
}

[[nodiscard]] auto
BuildPushConstantRootSignatureDesc(std::span<const PushConstantRange> pushConstantRanges)
    -> RootSignatureDesc {
    RootSignatureDesc desc;
    desc.pushConstantRanges = pushConstantRanges;
    desc.debugName = "d3d12 push constant root signature";
    return desc;
}

[[nodiscard]] auto MakeResourceReflection(ShaderStageMask stages) -> ShaderReflection {
    ShaderReflection reflection;
    reflection.stage = ShaderStage::Fragment;
    reflection.entryPoint = "PSMain";
    reflection.resources.push_back(ShaderResourceBinding{
        .name = "FrameConstants",
        .kind = ShaderResourceKind::ConstantBuffer,
        .bindPoint = 0,
        .space = 0,
        .count = 1,
        .stages = stages,
    });
    return reflection;
}

} // namespace

TEST(D3D12DescriptorStorage, BoundedHeapsRejectExhaustionAndReuseAfterFence) {
    auto deviceResult = CreateWarpDevice();
    if (deviceResult.IsErr()) {
        GTEST_SKIP() << deviceResult.GetError().Message();
    }
    ComPtr<ID3D12Device> device = std::move(deviceResult).Unwrap();

    auto storageResult = DescriptorStorage::Create(*device.Get(), DescriptorStorageBudget{2, 1});
    ASSERT_TRUE(storageResult.IsOk()) << storageResult.GetError().Message();
    DescriptorStorage storage = std::move(storageResult).Unwrap();

    auto firstResult = storage.Allocate(DescriptorHeapKind::View);
    ASSERT_TRUE(firstResult.IsOk()) << firstResult.GetError().Message();
    const DescriptorAllocation first = firstResult.Unwrap();
    EXPECT_TRUE(storage.IsLive(first));

    auto secondResult = storage.Allocate(DescriptorHeapKind::View);
    ASSERT_TRUE(secondResult.IsOk()) << secondResult.GetError().Message();
    const DescriptorAllocation second = secondResult.Unwrap();
    EXPECT_TRUE(storage.IsLive(second));
    EXPECT_EQ(storage.LiveCount(DescriptorHeapKind::View), 2u);
    EXPECT_EQ(storage.FreeCount(DescriptorHeapKind::View), 0u);

    auto exhausted = storage.Allocate(DescriptorHeapKind::View);
    ASSERT_TRUE(exhausted.IsErr());
    EXPECT_EQ(exhausted.GetError().Code(), ErrorCode::DescriptorPoolExhausted);

    auto retire = storage.Retire(first, 10);
    ASSERT_TRUE(retire.IsOk()) << retire.GetError().Message();
    EXPECT_FALSE(storage.IsLive(first));
    EXPECT_EQ(storage.LiveCount(DescriptorHeapKind::View), 1u);

    storage.ReleaseCompleted(9);
    exhausted = storage.Allocate(DescriptorHeapKind::View);
    ASSERT_TRUE(exhausted.IsErr());
    EXPECT_EQ(exhausted.GetError().Code(), ErrorCode::DescriptorPoolExhausted);

    storage.ReleaseCompleted(10);
    auto reusedResult = storage.Allocate(DescriptorHeapKind::View);
    ASSERT_TRUE(reusedResult.IsOk()) << reusedResult.GetError().Message();
    const DescriptorAllocation reused = reusedResult.Unwrap();
    EXPECT_EQ(reused.index, first.index);
    EXPECT_NE(reused.generation, first.generation);
    EXPECT_TRUE(storage.IsLive(reused));
    EXPECT_FALSE(storage.IsLive(first));

    auto staleRetire = storage.Retire(first, 11);
    ASSERT_TRUE(staleRetire.IsErr());
    EXPECT_EQ(staleRetire.GetError().Code(), ErrorCode::InvalidData);

    auto sampler = storage.Allocate(DescriptorHeapKind::Sampler);
    ASSERT_TRUE(sampler.IsOk()) << sampler.GetError().Message();
    auto samplerExhausted = storage.Allocate(DescriptorHeapKind::Sampler);
    ASSERT_TRUE(samplerExhausted.IsErr());
    EXPECT_EQ(samplerExhausted.GetError().Code(), ErrorCode::DescriptorPoolExhausted);
}

TEST(D3D12DescriptorStorage, ArrayRangeIsContiguousAndRetiresEveryElement) {
    auto device = CreateWarpDevice();
    ASSERT_TRUE(device.IsOk()) << device.GetError().Message();
    auto created = DescriptorStorage::Create(*device.Unwrap().Get(), DescriptorStorageBudget{8, 8});
    ASSERT_TRUE(created.IsOk());
    auto storage = std::move(created).Unwrap();
    auto range = storage.AllocateRange(DescriptorHeapKind::View, 4);
    ASSERT_TRUE(range.IsOk());
    const auto handles = range.Unwrap();
    ASSERT_EQ(handles.size(), 4U);
    for (std::size_t i = 0; i < handles.size(); ++i) {
        EXPECT_EQ(handles[i].index, handles[0].index + i);
        EXPECT_TRUE(storage.Retire(handles[i], 7).IsOk());
    }
    storage.ReleaseCompleted(6);
    EXPECT_EQ(storage.FreeCount(DescriptorHeapKind::View), 4U);
    storage.ReleaseCompleted(7);
    EXPECT_EQ(storage.FreeCount(DescriptorHeapKind::View), 8U);
    for (const auto handle : handles)
        EXPECT_FALSE(storage.IsLive(handle));
}

TEST(D3D12DescriptorStorage, SharedSamplerTableRetiresAfterEveryOwnerAndItsLatestFence) {
    auto device = CreateWarpDevice();
    ASSERT_TRUE(device.IsOk()) << device.GetError().Message();
    auto created = DescriptorStorage::Create(*device.Unwrap().Get(), DescriptorStorageBudget{1, 2});
    ASSERT_TRUE(created.IsOk());
    auto storage = std::move(created).Unwrap();
    D3D12_SAMPLER_DESC state{};
    state.Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
    state.AddressU = state.AddressV = state.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    state.MaxAnisotropy = 1;
    state.ComparisonFunc = D3D12_COMPARISON_FUNC_ALWAYS;
    state.MaxLOD = 1;
    const std::array states{state, state};
    auto acquired = storage.AcquireSamplerTable(*device.Unwrap().Get(), states);
    ASSERT_TRUE(acquired.IsOk());
    auto first = std::move(acquired).Unwrap();
    auto repeated = storage.AcquireSamplerTable(*device.Unwrap().Get(), states);
    ASSERT_TRUE(repeated.IsOk());
    auto second = std::move(repeated).Unwrap();
    EXPECT_EQ(first.get(), second.get());
    const auto descriptors = first->descriptors;
    EXPECT_EQ(descriptors[1].index, descriptors[0].index + 1);
    storage.ReleaseSamplerTable(first, 5);
    EXPECT_EQ(storage.FreeCount(DescriptorHeapKind::Sampler), 0U);
    storage.ReleaseSamplerTable(second, 7);
    storage.ReleaseCompleted(6);
    EXPECT_EQ(storage.FreeCount(DescriptorHeapKind::Sampler), 0U);
    storage.ReleaseCompleted(7);
    EXPECT_EQ(storage.FreeCount(DescriptorHeapKind::Sampler), 2U);
    for (const auto descriptor : descriptors)
        EXPECT_FALSE(storage.IsLive(descriptor));
}

TEST(D3D12DescriptorStorage, FragmentedHeapRejectsRangeWithoutConsumingFreeSlots) {
    auto device = CreateWarpDevice();
    ASSERT_TRUE(device.IsOk()) << device.GetError().Message();
    auto created = DescriptorStorage::Create(*device.Unwrap().Get(), DescriptorStorageBudget{4, 4});
    ASSERT_TRUE(created.IsOk());
    auto storage = std::move(created).Unwrap();
    auto allocated = storage.AllocateRange(DescriptorHeapKind::Sampler, 4);
    ASSERT_TRUE(allocated.IsOk());
    const auto handles = allocated.Unwrap();
    ASSERT_TRUE(storage.ReleaseUnreferenced(handles[0]).IsOk());
    ASSERT_TRUE(storage.ReleaseUnreferenced(handles[2]).IsOk());
    const auto rejected = storage.AllocateRange(DescriptorHeapKind::Sampler, 2);
    ASSERT_TRUE(rejected.IsErr());
    EXPECT_EQ(rejected.GetError().Code(), ErrorCode::DescriptorPoolExhausted);
    const auto message = rejected.GetError().Message();
    for (const auto field :
         {"type=SAMPLER", "capacity=4", "highWater=4", "requested=2", "free=2", "largestRange=1"}) {
        EXPECT_NE(message.find(field), std::string_view::npos) << message;
    }
    EXPECT_EQ(storage.FreeCount(DescriptorHeapKind::Sampler), 2U);
    ASSERT_TRUE(storage.ReleaseUnreferenced(handles[1]).IsOk());
    const auto contiguous = storage.AllocateRange(DescriptorHeapKind::Sampler, 3);
    ASSERT_TRUE(contiguous.IsOk());
    EXPECT_EQ(contiguous.Unwrap()[0].index, 0U);
    EXPECT_EQ(contiguous.Unwrap()[2].index, 2U);
    EXPECT_NE(contiguous.Unwrap()[0].generation, handles[0].generation);
}

TEST(D3D12DescriptorStorage, RejectsZeroDescriptorBudgets) {
    auto deviceResult = CreateWarpDevice();
    if (deviceResult.IsErr()) {
        GTEST_SKIP() << deviceResult.GetError().Message();
    }
    ComPtr<ID3D12Device> device = std::move(deviceResult).Unwrap();

    auto zeroView = DescriptorStorage::Create(*device.Get(), DescriptorStorageBudget{0, 1});
    ASSERT_TRUE(zeroView.IsErr());
    EXPECT_EQ(zeroView.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_NE(zeroView.GetError().Message().find("viewDescriptors must be > 0"),
              std::string_view::npos);

    auto zeroSampler = DescriptorStorage::Create(*device.Get(), DescriptorStorageBudget{1, 0});
    ASSERT_TRUE(zeroSampler.IsErr());
    EXPECT_EQ(zeroSampler.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_NE(zeroSampler.GetError().Message().find("samplerDescriptors must be > 0"),
              std::string_view::npos);
}

TEST(D3D12DescriptorStorage, ReleaseUnreferencedReusesLiveAllocationAndRejectsInvalidState) {
    auto deviceResult = CreateWarpDevice();
    if (deviceResult.IsErr()) {
        GTEST_SKIP() << deviceResult.GetError().Message();
    }
    ComPtr<ID3D12Device> device = std::move(deviceResult).Unwrap();

    auto storageResult = DescriptorStorage::Create(*device.Get(), DescriptorStorageBudget{1, 1});
    ASSERT_TRUE(storageResult.IsOk()) << storageResult.GetError().Message();
    DescriptorStorage storage = std::move(storageResult).Unwrap();

    auto allocationResult = storage.Allocate(DescriptorHeapKind::View);
    ASSERT_TRUE(allocationResult.IsOk()) << allocationResult.GetError().Message();
    const DescriptorAllocation allocation = allocationResult.Unwrap();
    EXPECT_TRUE(storage.IsLive(allocation));

    auto release = storage.ReleaseUnreferenced(allocation);
    ASSERT_TRUE(release.IsOk()) << release.GetError().Message();
    EXPECT_FALSE(storage.IsLive(allocation));
    EXPECT_EQ(storage.LiveCount(DescriptorHeapKind::View), 0u);

    auto reusedResult = storage.Allocate(DescriptorHeapKind::View);
    ASSERT_TRUE(reusedResult.IsOk()) << reusedResult.GetError().Message();
    const DescriptorAllocation reused = reusedResult.Unwrap();
    EXPECT_EQ(reused.index, allocation.index);
    EXPECT_NE(reused.generation, allocation.generation);
    EXPECT_TRUE(storage.IsLive(reused));
    EXPECT_FALSE(storage.IsLive(allocation));

    auto staleRelease = storage.ReleaseUnreferenced(allocation);
    ASSERT_TRUE(staleRelease.IsErr());
    EXPECT_EQ(staleRelease.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_NE(staleRelease.GetError().Message().find("stale generation"), std::string_view::npos);

    auto retire = storage.Retire(reused, 14);
    ASSERT_TRUE(retire.IsOk()) << retire.GetError().Message();
    auto retiredRelease = storage.ReleaseUnreferenced(reused);
    ASSERT_TRUE(retiredRelease.IsErr());
    EXPECT_EQ(retiredRelease.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_NE(retiredRelease.GetError().Message().find("Retire(non-zero fenceValue)"),
              std::string_view::npos);
}

TEST(D3D12DescriptorStorage, UnknownHeapKindFailsExplicitly) {
    auto deviceResult = CreateWarpDevice();
    if (deviceResult.IsErr()) {
        GTEST_SKIP() << deviceResult.GetError().Message();
    }
    ComPtr<ID3D12Device> device = std::move(deviceResult).Unwrap();

    auto storageResult = DescriptorStorage::Create(*device.Get(), DescriptorStorageBudget{1, 1});
    ASSERT_TRUE(storageResult.IsOk()) << storageResult.GetError().Message();
    DescriptorStorage storage = std::move(storageResult).Unwrap();

    constexpr DescriptorHeapKind kInvalidKind = static_cast<DescriptorHeapKind>(255);
    auto allocation = storage.Allocate(kInvalidKind);
    ASSERT_TRUE(allocation.IsErr());
    EXPECT_EQ(allocation.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_NE(allocation.GetError().Message().find("unknown descriptor heap kind"),
              std::string_view::npos);

    DescriptorAllocation invalidAllocation{};
    invalidAllocation.kind = kInvalidKind;
    invalidAllocation.generation = 1;

    auto release = storage.ReleaseUnreferenced(invalidAllocation);
    ASSERT_TRUE(release.IsErr());
    EXPECT_EQ(release.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_NE(release.GetError().Message().find("unknown descriptor heap kind"),
              std::string_view::npos);

    auto retire = storage.Retire(invalidAllocation, 3);
    ASSERT_TRUE(retire.IsErr());
    EXPECT_EQ(retire.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_NE(retire.GetError().Message().find("unknown descriptor heap kind"),
              std::string_view::npos);
}

TEST(D3D12DescriptorStorage, RejectsFenceValueZeroOnRetire) {
    auto deviceResult = CreateWarpDevice();
    if (deviceResult.IsErr()) {
        GTEST_SKIP() << deviceResult.GetError().Message();
    }
    ComPtr<ID3D12Device> device = std::move(deviceResult).Unwrap();

    auto storageResult = DescriptorStorage::Create(*device.Get(), DescriptorStorageBudget{1, 1});
    ASSERT_TRUE(storageResult.IsOk()) << storageResult.GetError().Message();
    DescriptorStorage storage = std::move(storageResult).Unwrap();

    auto allocationResult = storage.Allocate(DescriptorHeapKind::View);
    ASSERT_TRUE(allocationResult.IsOk()) << allocationResult.GetError().Message();
    const DescriptorAllocation allocation = allocationResult.Unwrap();

    auto retire = storage.Retire(allocation, 0);
    ASSERT_TRUE(retire.IsErr());
    EXPECT_EQ(retire.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_NE(retire.GetError().Message().find("fence value"), std::string_view::npos);
    EXPECT_TRUE(storage.IsLive(allocation));
}

TEST(D3D12DescriptorStorage, ExhaustionReportsHeapCapacityAndHighWater) {
    auto deviceResult = CreateWarpDevice();
    if (deviceResult.IsErr()) {
        GTEST_SKIP() << deviceResult.GetError().Message();
    }
    ComPtr<ID3D12Device> device = std::move(deviceResult).Unwrap();

    auto storageResult = DescriptorStorage::Create(*device.Get(), DescriptorStorageBudget{1, 1});
    ASSERT_TRUE(storageResult.IsOk()) << storageResult.GetError().Message();
    DescriptorStorage storage = std::move(storageResult).Unwrap();

    ASSERT_TRUE(storage.Allocate(DescriptorHeapKind::View).IsOk());
    auto exhausted = storage.Allocate(DescriptorHeapKind::View);

    ASSERT_TRUE(exhausted.IsErr());
    EXPECT_EQ(exhausted.GetError().Code(), ErrorCode::DescriptorPoolExhausted);
    const std::string message{exhausted.GetError().Message()};
    EXPECT_NE(message.find("type=CBV/SRV/UAV"), std::string::npos);
    EXPECT_NE(message.find("capacity=1"), std::string::npos);
    EXPECT_NE(message.find("highWater=1"), std::string::npos);
}

TEST(D3D12DescriptorStorage, IndexedMaterialVersionsReserveNativeHeapTailsOnly) {
    auto device = CreateWarpDevice();
    ASSERT_TRUE(device.IsOk()) << device.GetError().Message();
    for (const auto versions : {2U, 4U}) {
        auto made = DescriptorStorage::Create(*device.Unwrap().Get(),
                                              DescriptorStorageBudget{.indexedVersions = versions});
        ASSERT_TRUE(made.IsOk()) << made.GetError().Message();
        auto& storage = made.Unwrap();
        const auto counters = storage.CaptureDescriptorHeapDiagnostics();
        EXPECT_EQ(counters.viewDescriptors.capacity, 4096U);
        EXPECT_EQ(counters.samplerDescriptors.capacity, 1024U);
        EXPECT_EQ(counters.indexedViewReservation, 4097U * versions);
        EXPECT_EQ(counters.indexedSamplerReservation, 256U * versions);
        EXPECT_EQ(counters.nativeViewCapacity, 4096U + 4097U * versions);
        EXPECT_EQ(counters.nativeSamplerCapacity, 1024U + 256U * versions);
        EXPECT_TRUE(storage.ClaimIndexedVersion(versions).IsErr());
        ASSERT_TRUE(storage.ClaimIndexedVersion(versions - 1).IsOk());
        EXPECT_TRUE(storage.ClaimIndexedVersion(versions - 1).IsErr());
        EXPECT_EQ(storage.IndexedDescriptor(DescriptorHeapKind::View, versions - 1, 4096).index,
                  counters.nativeViewCapacity - 1);
        EXPECT_EQ(storage.IndexedDescriptor(DescriptorHeapKind::Sampler, versions - 1, 255).index,
                  counters.nativeSamplerCapacity - 1);
        storage.ReleaseIndexedVersion(versions - 1, 7);
        storage.ReleaseCompleted(6);
        EXPECT_TRUE(storage.ClaimIndexedVersion(versions - 1).IsErr());
        storage.ReleaseCompleted(7);
        EXPECT_TRUE(storage.ClaimIndexedVersion(versions - 1).IsOk());
    }
    const auto tooMany = DescriptorStorage::Create(*device.Unwrap().Get(),
                                                   DescriptorStorageBudget{.indexedVersions = 5});
    ASSERT_TRUE(tooMany.IsErr());
    EXPECT_EQ(tooMany.GetError().Code(), ErrorCode::InvalidData);
}

TEST(D3D12DescriptorStorage, DescriptorDiagnosticsReportCapacityLiveHighWaterAndFree) {
    auto deviceResult = CreateWarpDevice();
    if (deviceResult.IsErr()) {
        GTEST_SKIP() << deviceResult.GetError().Message();
    }
    ComPtr<ID3D12Device> device = std::move(deviceResult).Unwrap();

    auto storageResult = DescriptorStorage::Create(*device.Get(), DescriptorStorageBudget{2, 1});
    ASSERT_TRUE(storageResult.IsOk()) << storageResult.GetError().Message();
    DescriptorStorage storage = std::move(storageResult).Unwrap();

    auto initial = storage.CaptureDescriptorHeapDiagnostics();
    ASSERT_TRUE(initial.supported);
    EXPECT_EQ(initial.viewDescriptors.capacity, 2u);
    EXPECT_EQ(initial.viewDescriptors.liveCount, 0u);
    EXPECT_EQ(initial.viewDescriptors.highWaterMark, 0u);
    EXPECT_EQ(initial.viewDescriptors.freeCount, 2u);
    EXPECT_EQ(initial.samplerDescriptors.capacity, 1u);
    EXPECT_EQ(initial.samplerDescriptors.freeCount, 1u);

    auto firstView = storage.Allocate(DescriptorHeapKind::View);
    ASSERT_TRUE(firstView.IsOk()) << firstView.GetError().Message();
    auto secondView = storage.Allocate(DescriptorHeapKind::View);
    ASSERT_TRUE(secondView.IsOk()) << secondView.GetError().Message();
    auto sampler = storage.Allocate(DescriptorHeapKind::Sampler);
    ASSERT_TRUE(sampler.IsOk()) << sampler.GetError().Message();

    auto full = storage.CaptureDescriptorHeapDiagnostics();
    EXPECT_EQ(full.viewDescriptors.liveCount, 2u);
    EXPECT_EQ(full.viewDescriptors.highWaterMark, 2u);
    EXPECT_EQ(full.viewDescriptors.freeCount, 0u);
    EXPECT_EQ(full.samplerDescriptors.liveCount, 1u);
    EXPECT_EQ(full.samplerDescriptors.highWaterMark, 1u);
    EXPECT_EQ(full.samplerDescriptors.freeCount, 0u);

    auto retire = storage.Retire(firstView.Unwrap(), 3);
    ASSERT_TRUE(retire.IsOk()) << retire.GetError().Message();
    auto retired = storage.CaptureDescriptorHeapDiagnostics();
    EXPECT_EQ(retired.viewDescriptors.liveCount, 1u);
    EXPECT_EQ(retired.viewDescriptors.highWaterMark, 2u);
    EXPECT_EQ(retired.viewDescriptors.freeCount, 0u);

    storage.ReleaseCompleted(3);
    auto released = storage.CaptureDescriptorHeapDiagnostics();
    EXPECT_EQ(released.viewDescriptors.liveCount, 1u);
    EXPECT_EQ(released.viewDescriptors.highWaterMark, 2u);
    EXPECT_EQ(released.viewDescriptors.freeCount, 1u);
}

TEST(D3D12DescriptorStorage, BindlessMaterialSceneTablesRequireResourceBindingTier3) {
    auto result = ValidateBindlessTier(D3D12_RESOURCE_BINDING_TIER_2, "BindlessSampledTextures");

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_NE(result.GetError().Message().find("Resource Binding Tier 3"), std::string_view::npos);
    EXPECT_NE(result.GetError().Message().find("BindlessSampledTextures"), std::string_view::npos);
}

TEST(D3D12RootSignature, PlansCbvSrvAndSamplerTablesFromRhiLayout) {
    auto vertexShaderResult =
        LoadShader("d1_shader_reflection.vs.dxil", ShaderStage::Vertex, "VSMain");
    if (vertexShaderResult.IsErr() &&
        IsMissingDxCompiler(vertexShaderResult.GetError().Message())) {
        GTEST_SKIP() << vertexShaderResult.GetError().Message();
    }
    ASSERT_TRUE(vertexShaderResult.IsOk()) << vertexShaderResult.GetError().Message();
    const ShaderModule vertexShader = std::move(vertexShaderResult).Unwrap();

    auto pixelShaderResult =
        LoadShader("d1_shader_reflection.ps.dxil", ShaderStage::Fragment, "PSMain");
    if (pixelShaderResult.IsErr() && IsMissingDxCompiler(pixelShaderResult.GetError().Message())) {
        GTEST_SKIP() << pixelShaderResult.GetError().Message();
    }
    ASSERT_TRUE(pixelShaderResult.IsOk()) << pixelShaderResult.GetError().Message();
    const ShaderModule pixelShader = std::move(pixelShaderResult).Unwrap();

    const auto entries = MakeFixtureLayoutEntries();
    const BindGroupLayoutDesc layout{std::span<const BindGroupLayoutEntry>(entries),
                                     "d3d12 fixture layout"};
    const std::array<ShaderReflection, 2> reflections{
        vertexShader.Reflection(),
        pixelShader.Reflection(),
    };

    auto planResult = BuildRootSignaturePlan(
        BuildFixtureRootSignatureDesc(layout, std::span<const ShaderReflection>(reflections)));
    ASSERT_TRUE(planResult.IsOk()) << planResult.GetError().Message();
    const RootSignaturePlan plan = std::move(planResult).Unwrap();

    EXPECT_EQ(plan.tables.size(), 2u);
    EXPECT_EQ(plan.rootDwordCost, 2u);
    EXPECT_EQ(plan.maxBindGroups, 1u);
    EXPECT_EQ(plan.maxPushConstantBytes, 0u);

    const auto* view = FindTable(plan, false, 0);
    ASSERT_NE(view, nullptr);
    EXPECT_EQ(view, FindTable(plan, false, 1));
    EXPECT_EQ(view->descriptorCount, 2U);
    const auto* sampler = FindTable(plan, true, 1);
    ASSERT_NE(sampler, nullptr);
    EXPECT_EQ(sampler->descriptorCount, 1U);
}

TEST(D3D12RootSignature, PacksSamplerRegistersWithoutFillingStructuredSrvGap) {
    constexpr auto pixel = ShaderStageMask::Fragment;
    constexpr auto both = ShaderStageMask::Vertex | pixel;
    using Type = BindingType;
    std::array entries{
        BindGroupLayoutEntry{.binding = 3, .type = Type::CombinedImageSampler, .stages = pixel},
        BindGroupLayoutEntry{.binding = 0, .type = Type::UniformBuffer, .stages = both},
        BindGroupLayoutEntry{.binding = 6, .type = Type::CombinedImageSampler, .stages = pixel},
        BindGroupLayoutEntry{.binding = 4, .type = Type::CombinedImageSampler, .stages = pixel},
        BindGroupLayoutEntry{.binding = 5, .type = Type::ReadOnlyStorageBuffer, .stages = pixel},
        BindGroupLayoutEntry{.binding = 1, .type = Type::UniformBuffer, .stages = pixel},
        BindGroupLayoutEntry{.binding = 2, .type = Type::CombinedImageSampler, .stages = pixel},
    };
    const BindGroupLayoutDesc frame{.bindings = entries};
    auto plan = BuildRootSignaturePlan({.bindGroupLayouts = std::span{&frame, 1}});
    ASSERT_TRUE(plan.IsOk()) << plan.GetError().Message();
    EXPECT_EQ(plan.Unwrap().rootDwordCost, 3U);
    const auto* view = FindTable(plan.Unwrap(), false, 2);
    ASSERT_NE(view, nullptr);
    EXPECT_EQ(view->descriptorCount, 6U);
    const auto* sampler = FindTable(plan.Unwrap(), true, 2);
    ASSERT_NE(sampler, nullptr);
    EXPECT_EQ(sampler->descriptorCount, 4U);
    EXPECT_EQ(sampler, FindTable(plan.Unwrap(), true, 6));
    EXPECT_EQ(FindTable(plan.Unwrap(), true, 5), nullptr);

    entries[3].stages = both;
    auto separate = BuildRootSignaturePlan({.bindGroupLayouts = std::span{&frame, 1}});
    ASSERT_TRUE(separate.IsOk()) << separate.GetError().Message();
    EXPECT_EQ(separate.Unwrap().rootDwordCost, 4U);
}

TEST(D3D12RootSignature, GroupsMixedComputeViewsAndKeepsSamplerSeparate) {
    using Type = BindingType;
    constexpr auto cs = ShaderStageMask::Compute;
    const std::array entries{
        BindGroupLayoutEntry{.binding = 0, .type = Type::UniformBuffer, .stages = cs},
        BindGroupLayoutEntry{.binding = 2, .type = Type::StorageBuffer, .stages = cs, .count = 2},
        BindGroupLayoutEntry{.binding = 6, .type = Type::CombinedImageSampler, .stages = cs},
    };
    const BindGroupLayoutDesc layout{.bindings = entries};
    auto plan = BuildRootSignaturePlan({.bindGroupLayouts = std::span{&layout, 1}});
    ASSERT_TRUE(plan.IsOk()) << plan.GetError().Message();
    EXPECT_EQ(plan.Unwrap().rootDwordCost, 2U);
}

TEST(D3D12RootSignature, ForwardPackageFitsWithAoAndOneMoreShadowAtlas) {
    namespace shader = duct::shader;
    const auto library = shader::Library::LoadFromPackageRoot(DUCT_TEST_SHADER_PACKAGES);
    ASSERT_TRUE(library.IsOk()) << library.GetError().Message();
    constexpr std::array<std::string_view, 4> names{"Frame", "SceneResources", "Environment",
                                                    "Shadow"};
    const auto baseline = library.Unwrap().FindVariantStage(
        {.shader = {"scene_renderer.forward"}, .variant = "standard_pbr", .entryPoint = {"main"}},
        shader::Stage::Vertex, duct::rhi::Backend::D3D12);
    ASSERT_TRUE(baseline.IsOk()) << baseline.GetError().Message();
    const auto& vertexPush = baseline.Unwrap().reflection.pushConstants.front();
    const std::array pushes{
        PushConstantRange{
            .stages = vertexPush.stages, .offset = vertexPush.offset, .size = vertexPush.size},
        PushConstantRange{.stages = ShaderStageMask::Fragment, .offset = 64, .size = 48},
    };
    std::size_t checked = 0;
    std::size_t froxelVariants = 0, worstVariants = 0;
    for (const auto& pkg : library.Unwrap().Packages()) {
        if (pkg.id.value != "scene_renderer.forward" || pkg.stage != shader::Stage::Fragment ||
            pkg.bytecode.format != ShaderBytecodeFormat::Dxil)
            continue;
        SCOPED_TRACE(pkg.variant);
        EXPECT_TRUE(shader::HasSceneResourcesAbi(pkg.reflection.resources));
        ++checked;
        std::array<std::vector<BindGroupLayoutEntry>, names.size()> entries;
        for (const auto& res : pkg.reflection.resources) {
            const auto it = std::ranges::find(names, res.group.value);
            ASSERT_NE(it, names.end());
            entries[it - names.begin()].push_back({.binding = res.slot,
                                                   .type = res.type,
                                                   .stages = res.stages,
                                                   .count = res.count,
                                                   .sampledView = res.sampledView});
        }
        std::vector<BindGroupLayoutDesc> groups;
        for (std::size_t i = 0; i < entries.size(); ++i) {
            if (!entries[i].empty())
                groups.push_back({.bindings = entries[i],
                                  .mode = i == 1 ? duct::rhi::DescriptorLayoutMode::Indexed
                                                 : duct::rhi::DescriptorLayoutMode::Conventional});
        }
        const auto plan = BuildRootSignaturePlan(
            {.bindGroupLayouts = groups, .pushConstantRanges = std::span{pushes}.first(1)});
        ASSERT_TRUE(plan.IsOk()) << plan.GetError().Message();
        EXPECT_LE(plan.Unwrap().rootDwordCost, 48U);
        EXPECT_EQ(std::ranges::count_if(entries[0],
                                        [](const auto& entry) {
                                            return entry.binding == 7 &&
                                                   entry.type ==
                                                       BindingType::CombinedImageSampler &&
                                                   entry.stages == ShaderStageMask::Fragment;
                                        }),
                  1);
        if (pkg.variant.starts_with("shadowed")) {
            const auto& shadow = entries[3];
            ASSERT_EQ(shadow.size(), 5U) << pkg.variant;
            const std::array expected{
                BindGroupLayoutEntry{0, BindingType::UniformBuffer, ShaderStageMask::Fragment, 1},
                BindGroupLayoutEntry{1, BindingType::CombinedImageSampler,
                                     ShaderStageMask::Fragment, 4},
                BindGroupLayoutEntry{5, BindingType::CombinedImageSampler,
                                     ShaderStageMask::Fragment, 1},
                BindGroupLayoutEntry{6, BindingType::ReadOnlyStorageBuffer,
                                     ShaderStageMask::Fragment, 1},
                BindGroupLayoutEntry{7, BindingType::CombinedImageSampler,
                                     ShaderStageMask::Fragment, 1},
            };
            for (const auto& slot : expected) {
                const auto found =
                    std::ranges::find(shadow, slot.binding, &BindGroupLayoutEntry::binding);
                ASSERT_NE(found, shadow.end()) << pkg.variant << ": binding " << slot.binding;
                EXPECT_EQ(found->type, slot.type) << pkg.variant;
                EXPECT_EQ(found->stages, slot.stages) << pkg.variant;
                EXPECT_EQ(found->count, slot.count) << pkg.variant;
            }
        }
        const bool froxel = pkg.variant.ends_with("_froxel");
        froxelVariants += froxel ? 1 : 0;
        if (froxel)
            EXPECT_EQ(std::ranges::find(entries[0], 9U, &BindGroupLayoutEntry::binding),
                      entries[0].end());
        if (pkg.variant != "shadowed_local_reflections_lightmapped" &&
            pkg.variant != "shadowed_local_reflections_lightmapped_froxel")
            continue;
        ++worstVariants;
        EXPECT_EQ(plan.Unwrap().rootDwordCost, 25U);
        std::array<std::size_t, 4> costs{};
        for (const auto& table : plan.Unwrap().tables)
            ++costs[table.groupIndex];
        EXPECT_EQ(costs, (std::array<std::size_t, 4>{3, 2, 2, 2}));
        ASSERT_EQ(std::ranges::count_if(entries[0],
                                        [](const auto& entry) {
                                            return entry.binding == 8 &&
                                                   entry.type == BindingType::CombinedImageSampler;
                                        }),
                  1);
        std::uint32_t combined = 0;
        for (const auto& group : entries)
            for (const auto& entry : group)
                if (entry.type == BindingType::CombinedImageSampler &&
                    HasAnyFlag(entry.stages, ShaderStageMask::Fragment))
                    combined += entry.count;
        EXPECT_EQ(combined, 24U);
        if (froxel)
            continue;
        const auto frameUbo = std::ranges::find(entries[0], 0U, &BindGroupLayoutEntry::binding);
        ASSERT_NE(frameUbo, entries[0].end());
        groups[0].bindings = std::span{&*frameUbo, 1};
        for (const auto& [variant, shadowed] : {std::pair{"opaque", false},
                                                {"masked", false},
                                                {"shadowed_opaque", true},
                                                {"shadowed_masked", true}}) {
            const auto fragment = library.Unwrap().FindVariantStage(
                {.shader = {"scene_renderer.depth_normal"},
                 .variant = variant,
                 .entryPoint = {"main"}},
                shader::Stage::Fragment, duct::rhi::Backend::D3D12);
            ASSERT_TRUE(fragment.IsOk()) << variant << ": " << fragment.GetError().Message();
            const auto& ranges = fragment.Unwrap().reflection.pushConstants;
            ASSERT_EQ(ranges.size(), 1U) << variant;
            const std::array actualPushes{pushes.front(),
                                          PushConstantRange{.stages = ranges[0].stages,
                                                            .offset = ranges[0].offset,
                                                            .size = ranges[0].size}};
            const auto prepass = BuildRootSignaturePlan(
                {.bindGroupLayouts = std::span{groups}.first(shadowed ? 4 : 3),
                 .pushConstantRanges = actualPushes});
            ASSERT_TRUE(prepass.IsOk()) << prepass.GetError().Message();
            EXPECT_EQ(actualPushes[1].offset, 64U) << variant;
            EXPECT_EQ(actualPushes[1].size, 48U) << variant;
            EXPECT_LE(prepass.Unwrap().rootDwordCost, 37U) << variant;
            if (shadowed)
                EXPECT_EQ(prepass.Unwrap().rootDwordCost, 35U) << variant;
        }
    }
    EXPECT_EQ(checked, 28U);
    EXPECT_EQ(worstVariants, 2U);
    EXPECT_EQ(froxelVariants, 12U);
}

TEST(D3D12RootSignature, PlansEmptyRootSignature) {
    RootSignatureDesc desc;
    desc.debugName = "d3d12 empty root signature";

    auto planResult = BuildRootSignaturePlan(desc);
    ASSERT_TRUE(planResult.IsOk()) << planResult.GetError().Message();
    const RootSignaturePlan plan = std::move(planResult).Unwrap();

    EXPECT_TRUE(plan.tables.empty());
    EXPECT_TRUE(plan.rootConstants.empty());
    EXPECT_EQ(plan.rootDwordCost, 0u);
    EXPECT_EQ(plan.maxBindGroups, 0u);
    EXPECT_EQ(plan.maxPushConstantBytes, 0u);
}

TEST(D3D12RootSignature, CreatesEmptyNativeRootSignatureOnWarp) {
    auto deviceResult = CreateWarpDevice();
    if (deviceResult.IsErr()) {
        GTEST_SKIP() << deviceResult.GetError().Message();
    }
    ComPtr<ID3D12Device> device = std::move(deviceResult).Unwrap();

    RootSignatureDesc desc;
    desc.debugName = "d3d12 empty native root signature";
    auto rootSignatureResult = RootSignature::Create(*device.Get(), desc);

    ASSERT_TRUE(rootSignatureResult.IsOk()) << rootSignatureResult.GetError().Message();
    const RootSignature rootSignature = std::move(rootSignatureResult).Unwrap();
    EXPECT_TRUE(rootSignature.IsValid());
    EXPECT_TRUE(rootSignature.Plan().tables.empty());
    EXPECT_TRUE(rootSignature.Plan().rootConstants.empty());
}

TEST(D3D12RootSignature, PlansPushConstantsAsRootConstants) {
    const std::array<PushConstantRange, 2> ranges{{
        PushConstantRange{.stages = ShaderStageMask::Vertex, .offset = 0, .size = 64},
        PushConstantRange{.stages = ShaderStageMask::Fragment, .offset = 64, .size = 16},
    }};

    auto planResult = BuildRootSignaturePlan(
        BuildPushConstantRootSignatureDesc(std::span<const PushConstantRange>(ranges)));
    ASSERT_TRUE(planResult.IsOk()) << planResult.GetError().Message();
    const RootSignaturePlan plan = std::move(planResult).Unwrap();

    ASSERT_EQ(plan.rootConstants.size(), 2u);
    EXPECT_EQ(plan.rootConstants[0].rootParameterIndex, 0u);
    EXPECT_EQ(plan.rootConstants[0].shaderRegister, 0u);
    EXPECT_EQ(plan.rootConstants[0].registerSpace, 0u);
    EXPECT_EQ(plan.rootConstants[0].offsetBytes, 0u);
    EXPECT_EQ(plan.rootConstants[0].sizeBytes, 64u);
    EXPECT_EQ(plan.rootConstants[0].dwordCount, 16u);
    EXPECT_EQ(plan.rootConstants[0].stages, ShaderStageMask::Vertex);

    EXPECT_EQ(plan.rootConstants[1].rootParameterIndex, 1u);
    EXPECT_EQ(plan.rootConstants[1].shaderRegister, 0u);
    EXPECT_EQ(plan.rootConstants[1].registerSpace, 1u);
    EXPECT_EQ(plan.rootConstants[1].offsetBytes, 64u);
    EXPECT_EQ(plan.rootConstants[1].sizeBytes, 16u);
    EXPECT_EQ(plan.rootConstants[1].dwordCount, 4u);
    EXPECT_EQ(plan.rootConstants[1].stages, ShaderStageMask::Fragment);

    EXPECT_TRUE(plan.tables.empty());
    EXPECT_EQ(plan.rootDwordCost, 20u);
    EXPECT_EQ(plan.maxPushConstantBytes, 80u);
}

TEST(D3D12RootSignature, CreatesPushConstantNativeRootSignatureOnWarp) {
    auto deviceResult = CreateWarpDevice();
    if (deviceResult.IsErr()) {
        GTEST_SKIP() << deviceResult.GetError().Message();
    }
    ComPtr<ID3D12Device> device = std::move(deviceResult).Unwrap();

    const std::array<PushConstantRange, 1> ranges{{
        PushConstantRange{.stages = ShaderStageMask::Vertex, .offset = 0, .size = 64},
    }};
    auto rootSignatureResult = RootSignature::Create(
        *device.Get(),
        BuildPushConstantRootSignatureDesc(std::span<const PushConstantRange>(ranges)));

    ASSERT_TRUE(rootSignatureResult.IsOk()) << rootSignatureResult.GetError().Message();
    const RootSignature rootSignature = std::move(rootSignatureResult).Unwrap();
    EXPECT_TRUE(rootSignature.IsValid());
    ASSERT_EQ(rootSignature.Plan().rootConstants.size(), 1u);
    EXPECT_EQ(rootSignature.Plan().rootConstants[0].dwordCount, 16u);
}

TEST(D3D12RootSignature, PushConstantReflectionUsesSpaceAfterBindGroups) {
    const auto entries = MakeFixtureLayoutEntries();
    const BindGroupLayoutDesc layout{std::span<const BindGroupLayoutEntry>(entries),
                                     "d3d12 fixture layout"};
    const std::array<PushConstantRange, 1> ranges{{
        PushConstantRange{.stages = ShaderStageMask::Vertex, .offset = 0, .size = 16},
    }};

    ShaderReflection reflection;
    reflection.stage = ShaderStage::Vertex;
    reflection.entryPoint = "VSMain";
    reflection.resources.push_back(ShaderResourceBinding{
        .name = "PushConstants",
        .kind = ShaderResourceKind::ConstantBuffer,
        .bindPoint = 0,
        .space = 1,
        .count = 1,
        .stages = ShaderStageMask::Vertex,
    });
    const std::array<ShaderReflection, 1> reflections{reflection};

    RootSignatureDesc desc;
    desc.bindGroupLayouts = std::span<const BindGroupLayoutDesc>(&layout, 1);
    desc.pushConstantRanges = std::span<const PushConstantRange>(ranges);
    desc.shaderReflections = std::span<const ShaderReflection>(reflections);
    desc.debugName = "d3d12 push constant reflection root signature";

    auto planResult = BuildRootSignaturePlan(desc);
    ASSERT_TRUE(planResult.IsOk()) << planResult.GetError().Message();
    const RootSignaturePlan plan = std::move(planResult).Unwrap();
    ASSERT_EQ(plan.rootConstants.size(), 1u);
    EXPECT_EQ(plan.rootConstants[0].registerSpace, 1u);
}

TEST(D3D12RootSignature, RejectsPushConstantReflectionStageMismatch) {
    const std::array<PushConstantRange, 1> ranges{{
        PushConstantRange{.stages = ShaderStageMask::Fragment, .offset = 0, .size = 16},
    }};
    ShaderReflection reflection;
    reflection.stage = ShaderStage::Vertex;
    reflection.entryPoint = "VSMain";
    reflection.resources.push_back(ShaderResourceBinding{
        .name = "PushConstants",
        .kind = ShaderResourceKind::ConstantBuffer,
        .bindPoint = 0,
        .space = 0,
        .count = 1,
        .stages = ShaderStageMask::Vertex,
    });
    const std::array<ShaderReflection, 1> reflections{reflection};

    RootSignatureDesc desc =
        BuildPushConstantRootSignatureDesc(std::span<const PushConstantRange>(ranges));
    desc.shaderReflections = std::span<const ShaderReflection>(reflections);

    auto planResult = BuildRootSignaturePlan(desc);
    ASSERT_TRUE(planResult.IsErr());
    EXPECT_EQ(planResult.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_NE(planResult.GetError().Message().find("push constant stage"), std::string_view::npos);
}

TEST(D3D12RootSignature, RejectsNonConstantBufferInPushConstantSpace) {
    const std::array<PushConstantRange, 1> ranges{{
        PushConstantRange{.stages = ShaderStageMask::Fragment, .offset = 0, .size = 16},
    }};
    ShaderReflection reflection;
    reflection.stage = ShaderStage::Fragment;
    reflection.entryPoint = "PSMain";
    reflection.resources.push_back(ShaderResourceBinding{
        .name = "TextureInPushConstantSpace",
        .kind = ShaderResourceKind::TextureSrv,
        .bindPoint = 0,
        .space = 0,
        .count = 1,
        .stages = ShaderStageMask::Fragment,
    });
    const std::array<ShaderReflection, 1> reflections{reflection};

    RootSignatureDesc desc =
        BuildPushConstantRootSignatureDesc(std::span<const PushConstantRange>(ranges));
    desc.shaderReflections = std::span<const ShaderReflection>(reflections);

    auto planResult = BuildRootSignaturePlan(desc);
    ASSERT_TRUE(planResult.IsErr());
    EXPECT_EQ(planResult.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_NE(planResult.GetError().Message().find("register space without a bind group"),
              std::string_view::npos);
}

TEST(D3D12RootSignature, RejectsPushConstantsExceedingRootDwordBudget) {
    const std::array<PushConstantRange, 1> ranges{{
        PushConstantRange{.stages = ShaderStageMask::Vertex, .offset = 0, .size = 260},
    }};

    auto planResult = BuildRootSignaturePlan(
        BuildPushConstantRootSignatureDesc(std::span<const PushConstantRange>(ranges)));

    ASSERT_TRUE(planResult.IsErr());
    EXPECT_EQ(planResult.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_NE(planResult.GetError().Message().find("64 DWORD budget"), std::string_view::npos);
}

TEST(D3D12RootSignature, RejectsShaderRegisterMismatchBeforeDriverCall) {
    auto pixelShaderResult =
        LoadShader("d1_shader_reflection.ps.dxil", ShaderStage::Fragment, "PSMain");
    if (pixelShaderResult.IsErr() && IsMissingDxCompiler(pixelShaderResult.GetError().Message())) {
        GTEST_SKIP() << pixelShaderResult.GetError().Message();
    }
    ASSERT_TRUE(pixelShaderResult.IsOk()) << pixelShaderResult.GetError().Message();
    const ShaderModule pixelShader = std::move(pixelShaderResult).Unwrap();

    const std::array<BindGroupLayoutEntry, 2> entries{
        BindGroupLayoutEntry{0, BindingType::UniformBuffer, ShaderStageMask::Fragment, 1},
        BindGroupLayoutEntry{2, BindingType::CombinedImageSampler, ShaderStageMask::Fragment, 1},
    };
    const BindGroupLayoutDesc layout{std::span<const BindGroupLayoutEntry>(entries),
                                     "d3d12 mismatch layout"};
    const std::array<ShaderReflection, 1> reflections{pixelShader.Reflection()};

    auto planResult = BuildRootSignaturePlan(
        BuildFixtureRootSignatureDesc(layout, std::span<const ShaderReflection>(reflections)));
    ASSERT_TRUE(planResult.IsErr());
    EXPECT_EQ(planResult.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_NE(planResult.GetError().Message().find("no matching RHI binding"),
              std::string_view::npos);
}

TEST(D3D12RootSignature, RejectsPartialShaderStageVisibilityBeforeDriverCall) {
    const std::array<BindGroupLayoutEntry, 1> entries{
        BindGroupLayoutEntry{0, BindingType::UniformBuffer, ShaderStageMask::Fragment, 1},
    };
    const BindGroupLayoutDesc layout{std::span<const BindGroupLayoutEntry>(entries),
                                     "d3d12 partial stage layout"};
    const ShaderReflection reflection =
        MakeResourceReflection(ShaderStageMask::Vertex | ShaderStageMask::Fragment);
    const std::array<ShaderReflection, 1> reflections{reflection};

    auto planResult = BuildRootSignaturePlan(
        BuildFixtureRootSignatureDesc(layout, std::span<const ShaderReflection>(reflections)));
    ASSERT_TRUE(planResult.IsErr());
    EXPECT_EQ(planResult.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_NE(planResult.GetError().Message().find("stage"), std::string_view::npos);

    auto uncheckedPlan = BuildRootSignaturePlan(BuildFixtureRootSignatureDesc(layout));
    ASSERT_TRUE(uncheckedPlan.IsOk()) << uncheckedPlan.GetError().Message();
    auto compatibility = ValidateRootSignatureCompatibility(uncheckedPlan.Unwrap(), reflection);
    ASSERT_TRUE(compatibility.IsErr());
    EXPECT_EQ(compatibility.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_NE(compatibility.GetError().Message().find("visibility"), std::string_view::npos);
}

TEST(D3D12GraphicsPipeline, CreatesRootSignatureAndGraphicsPsoOnWarp) {
    auto deviceResult = CreateWarpDevice();
    if (deviceResult.IsErr()) {
        GTEST_SKIP() << deviceResult.GetError().Message();
    }
    ComPtr<ID3D12Device> device = std::move(deviceResult).Unwrap();

    auto vertexShaderResult =
        LoadShader("d1_shader_reflection.vs.dxil", ShaderStage::Vertex, "VSMain");
    if (vertexShaderResult.IsErr() &&
        IsMissingDxCompiler(vertexShaderResult.GetError().Message())) {
        GTEST_SKIP() << vertexShaderResult.GetError().Message();
    }
    ASSERT_TRUE(vertexShaderResult.IsOk()) << vertexShaderResult.GetError().Message();
    const ShaderModule vertexShader = std::move(vertexShaderResult).Unwrap();

    auto pixelShaderResult =
        LoadShader("d1_shader_reflection.ps.dxil", ShaderStage::Fragment, "PSMain");
    if (pixelShaderResult.IsErr() && IsMissingDxCompiler(pixelShaderResult.GetError().Message())) {
        GTEST_SKIP() << pixelShaderResult.GetError().Message();
    }
    ASSERT_TRUE(pixelShaderResult.IsOk()) << pixelShaderResult.GetError().Message();
    const ShaderModule pixelShader = std::move(pixelShaderResult).Unwrap();

    const auto entries = MakeFixtureLayoutEntries();
    const BindGroupLayoutDesc layout{std::span<const BindGroupLayoutEntry>(entries),
                                     "d3d12 fixture layout"};
    const std::array<ShaderReflection, 2> reflections{
        vertexShader.Reflection(),
        pixelShader.Reflection(),
    };

    auto rootSignatureResult = RootSignature::Create(
        *device.Get(),
        BuildFixtureRootSignatureDesc(layout, std::span<const ShaderReflection>(reflections)));
    ASSERT_TRUE(rootSignatureResult.IsOk()) << rootSignatureResult.GetError().Message();
    const RootSignature rootSignature = std::move(rootSignatureResult).Unwrap();
    EXPECT_TRUE(rootSignature.IsValid());

    const std::array<VertexAttributeDesc, 2> attributes{
        VertexAttributeDesc{0, VertexFormat::Float32x3, 0},
        VertexAttributeDesc{1, VertexFormat::Float32x2, 12},
    };
    const std::array<VertexBufferLayoutDesc, 1> vertexBuffers{
        VertexBufferLayoutDesc{0, 20, std::span<const VertexAttributeDesc>(attributes)},
    };

    GraphicsPipelineDesc pipelineDesc;
    pipelineDesc.vertexShader = &vertexShader;
    pipelineDesc.fragmentShader = &pixelShader;
    pipelineDesc.rootSignature = &rootSignature;
    pipelineDesc.colorAttachmentFormat = Format::R8G8B8A8_UNorm;
    pipelineDesc.vertexBuffers = std::span<const VertexBufferLayoutDesc>(vertexBuffers);
    pipelineDesc.debugName = "d3d12 fixture pipeline";

    auto pipelineResult = GraphicsPipeline::Create(*device.Get(), pipelineDesc);
    ASSERT_TRUE(pipelineResult.IsOk()) << pipelineResult.GetError().Message();
    const GraphicsPipeline pipeline = std::move(pipelineResult).Unwrap();
    EXPECT_TRUE(pipeline.IsValid());
}

TEST(D3D12GraphicsPipeline, RejectsMissingShaderInputBeforePsoCreate) {
    auto deviceResult = CreateWarpDevice();
    if (deviceResult.IsErr()) {
        GTEST_SKIP() << deviceResult.GetError().Message();
    }
    ComPtr<ID3D12Device> device = std::move(deviceResult).Unwrap();

    auto vertexShaderResult =
        LoadShader("d1_shader_reflection.vs.dxil", ShaderStage::Vertex, "VSMain");
    if (vertexShaderResult.IsErr() &&
        IsMissingDxCompiler(vertexShaderResult.GetError().Message())) {
        GTEST_SKIP() << vertexShaderResult.GetError().Message();
    }
    ASSERT_TRUE(vertexShaderResult.IsOk()) << vertexShaderResult.GetError().Message();
    const ShaderModule vertexShader = std::move(vertexShaderResult).Unwrap();

    auto pixelShaderResult =
        LoadShader("d1_shader_reflection.ps.dxil", ShaderStage::Fragment, "PSMain");
    if (pixelShaderResult.IsErr() && IsMissingDxCompiler(pixelShaderResult.GetError().Message())) {
        GTEST_SKIP() << pixelShaderResult.GetError().Message();
    }
    ASSERT_TRUE(pixelShaderResult.IsOk()) << pixelShaderResult.GetError().Message();
    const ShaderModule pixelShader = std::move(pixelShaderResult).Unwrap();

    const auto entries = MakeFixtureLayoutEntries();
    const BindGroupLayoutDesc layout{std::span<const BindGroupLayoutEntry>(entries),
                                     "d3d12 fixture layout"};
    const std::array<ShaderReflection, 2> reflections{
        vertexShader.Reflection(),
        pixelShader.Reflection(),
    };

    auto rootSignatureResult = RootSignature::Create(
        *device.Get(),
        BuildFixtureRootSignatureDesc(layout, std::span<const ShaderReflection>(reflections)));
    ASSERT_TRUE(rootSignatureResult.IsOk()) << rootSignatureResult.GetError().Message();
    const RootSignature rootSignature = std::move(rootSignatureResult).Unwrap();

    const std::array<VertexAttributeDesc, 1> attributes{
        VertexAttributeDesc{0, VertexFormat::Float32x3, 0},
    };
    const std::array<VertexBufferLayoutDesc, 1> vertexBuffers{
        VertexBufferLayoutDesc{0, 12, std::span<const VertexAttributeDesc>(attributes)},
    };

    GraphicsPipelineDesc pipelineDesc;
    pipelineDesc.vertexShader = &vertexShader;
    pipelineDesc.fragmentShader = &pixelShader;
    pipelineDesc.rootSignature = &rootSignature;
    pipelineDesc.colorAttachmentFormat = Format::R8G8B8A8_UNorm;
    pipelineDesc.vertexBuffers = std::span<const VertexBufferLayoutDesc>(vertexBuffers);

    auto pipelineResult = GraphicsPipeline::Create(*device.Get(), pipelineDesc);
    ASSERT_TRUE(pipelineResult.IsErr());
    EXPECT_EQ(pipelineResult.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_NE(pipelineResult.GetError().Message().find("shader input"), std::string_view::npos);
}

TEST(D3D12GraphicsPipeline, RejectsRootSignatureShaderMismatchBeforePsoCreate) {
    auto deviceResult = CreateWarpDevice();
    if (deviceResult.IsErr()) {
        GTEST_SKIP() << deviceResult.GetError().Message();
    }
    ComPtr<ID3D12Device> device = std::move(deviceResult).Unwrap();

    auto vertexShaderResult =
        LoadShader("d1_shader_reflection.vs.dxil", ShaderStage::Vertex, "VSMain");
    if (vertexShaderResult.IsErr() &&
        IsMissingDxCompiler(vertexShaderResult.GetError().Message())) {
        GTEST_SKIP() << vertexShaderResult.GetError().Message();
    }
    ASSERT_TRUE(vertexShaderResult.IsOk()) << vertexShaderResult.GetError().Message();
    const ShaderModule vertexShader = std::move(vertexShaderResult).Unwrap();

    auto pixelShaderResult =
        LoadShader("d1_shader_reflection.ps.dxil", ShaderStage::Fragment, "PSMain");
    if (pixelShaderResult.IsErr() && IsMissingDxCompiler(pixelShaderResult.GetError().Message())) {
        GTEST_SKIP() << pixelShaderResult.GetError().Message();
    }
    ASSERT_TRUE(pixelShaderResult.IsOk()) << pixelShaderResult.GetError().Message();
    const ShaderModule pixelShader = std::move(pixelShaderResult).Unwrap();

    const std::array<BindGroupLayoutEntry, 1> entries{
        BindGroupLayoutEntry{0, BindingType::UniformBuffer, ShaderStageMask::Fragment, 1},
    };
    const BindGroupLayoutDesc layout{std::span<const BindGroupLayoutEntry>(entries),
                                     "d3d12 incomplete layout"};
    auto rootSignatureResult =
        RootSignature::Create(*device.Get(), BuildFixtureRootSignatureDesc(layout));
    ASSERT_TRUE(rootSignatureResult.IsOk()) << rootSignatureResult.GetError().Message();
    const RootSignature rootSignature = std::move(rootSignatureResult).Unwrap();

    GraphicsPipelineDesc pipelineDesc;
    pipelineDesc.vertexShader = &vertexShader;
    pipelineDesc.fragmentShader = &pixelShader;
    pipelineDesc.rootSignature = &rootSignature;
    pipelineDesc.colorAttachmentFormat = Format::R8G8B8A8_UNorm;

    auto pipelineResult = GraphicsPipeline::Create(*device.Get(), pipelineDesc);
    ASSERT_TRUE(pipelineResult.IsErr());
    EXPECT_EQ(pipelineResult.GetError().Code(), ErrorCode::InvalidData);
    const std::string_view message = pipelineResult.GetError().Message();
    EXPECT_NE(message.find("does not cover shader reflection"), std::string_view::npos) << message;
    EXPECT_NE(message.find("resource 'baseColorSampler'"), std::string_view::npos) << message;
    EXPECT_NE(message.find("kind=sampler, register=1, space=0"), std::string_view::npos) << message;
    EXPECT_NE(message.find("entry=PSMain"), std::string_view::npos) << message;
}

TEST(D3D12GraphicsPipeline, RejectsInvalidPipelineStateEnumsBeforePsoCreate) {
    auto deviceResult = CreateWarpDevice();
    if (deviceResult.IsErr()) {
        GTEST_SKIP() << deviceResult.GetError().Message();
    }
    ComPtr<ID3D12Device> device = std::move(deviceResult).Unwrap();

    auto vertexShaderResult =
        LoadShader("d1_shader_reflection.vs.dxil", ShaderStage::Vertex, "VSMain");
    if (vertexShaderResult.IsErr() &&
        IsMissingDxCompiler(vertexShaderResult.GetError().Message())) {
        GTEST_SKIP() << vertexShaderResult.GetError().Message();
    }
    ASSERT_TRUE(vertexShaderResult.IsOk()) << vertexShaderResult.GetError().Message();
    const ShaderModule vertexShader = std::move(vertexShaderResult).Unwrap();

    auto pixelShaderResult =
        LoadShader("d1_shader_reflection.ps.dxil", ShaderStage::Fragment, "PSMain");
    if (pixelShaderResult.IsErr() && IsMissingDxCompiler(pixelShaderResult.GetError().Message())) {
        GTEST_SKIP() << pixelShaderResult.GetError().Message();
    }
    ASSERT_TRUE(pixelShaderResult.IsOk()) << pixelShaderResult.GetError().Message();
    const ShaderModule pixelShader = std::move(pixelShaderResult).Unwrap();

    const auto entries = MakeFixtureLayoutEntries();
    const BindGroupLayoutDesc layout{std::span<const BindGroupLayoutEntry>(entries),
                                     "d3d12 fixture layout"};
    const std::array<ShaderReflection, 2> reflections{
        vertexShader.Reflection(),
        pixelShader.Reflection(),
    };
    auto rootSignatureResult = RootSignature::Create(
        *device.Get(),
        BuildFixtureRootSignatureDesc(layout, std::span<const ShaderReflection>(reflections)));
    ASSERT_TRUE(rootSignatureResult.IsOk()) << rootSignatureResult.GetError().Message();
    const RootSignature rootSignature = std::move(rootSignatureResult).Unwrap();

    GraphicsPipelineDesc pipelineDesc;
    pipelineDesc.vertexShader = &vertexShader;
    pipelineDesc.fragmentShader = &pixelShader;
    pipelineDesc.rootSignature = &rootSignature;
    pipelineDesc.colorAttachmentFormat = Format::R8G8B8A8_UNorm;

    pipelineDesc.colorBlend.srcColorBlendFactor = static_cast<BlendFactor>(255);
    auto invalidBlendFactor = GraphicsPipeline::Create(*device.Get(), pipelineDesc);
    ASSERT_TRUE(invalidBlendFactor.IsErr());
    EXPECT_EQ(invalidBlendFactor.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_NE(invalidBlendFactor.GetError().Message().find("blend factor"), std::string_view::npos);

    pipelineDesc.colorBlend = {};
    pipelineDesc.colorBlend.colorBlendOp = static_cast<BlendOp>(255);
    auto invalidBlendOp = GraphicsPipeline::Create(*device.Get(), pipelineDesc);
    ASSERT_TRUE(invalidBlendOp.IsErr());
    EXPECT_EQ(invalidBlendOp.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_NE(invalidBlendOp.GetError().Message().find("blend operation"), std::string_view::npos);

    pipelineDesc.colorBlend = {};
    pipelineDesc.depthStencil.depthCompareOp = static_cast<CompareOp>(255);
    auto invalidCompareOp = GraphicsPipeline::Create(*device.Get(), pipelineDesc);
    ASSERT_TRUE(invalidCompareOp.IsErr());
    EXPECT_EQ(invalidCompareOp.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_NE(invalidCompareOp.GetError().Message().find("depth compare"), std::string_view::npos);
}
