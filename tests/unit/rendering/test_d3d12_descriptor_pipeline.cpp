#include "engine/platform/platform.h"
#include "engine/platform/window.h"
#include "engine/rendering/d3d12/d3d12_adapter.h"
#include "engine/rendering/d3d12/d3d12_descriptor_storage.h"
#include "engine/rendering/d3d12/d3d12_device.h"
#include "engine/rendering/d3d12/d3d12_pipeline.h"
#include "engine/rendering/d3d12/d3d12_root_signature.h"
#include "engine/rendering/d3d12/d3d12_shader.h"
#include "engine/rendering/rhi/rhi_adapter.h"
#include "engine/rendering/rhi/rhi_config.h"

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
using duct::rhi::RHIConfig;
using duct::rhi::RHIDescriptorHeapBudget;
using duct::rhi::ShaderBytecodeFormat;
using duct::rhi::ShaderModuleDesc;
using duct::rhi::ShaderStage;
using duct::rhi::ShaderStageMask;
using duct::rhi::VertexAttributeDesc;
using duct::rhi::VertexBufferLayoutDesc;
using duct::rhi::VertexFormat;
using duct::rhi::d3d12::BuildD3D12RootSignaturePlan;
using duct::rhi::d3d12::D3D12DescriptorAllocation;
using duct::rhi::d3d12::D3D12DescriptorHeapKind;
using duct::rhi::d3d12::D3D12DescriptorStorage;
using duct::rhi::d3d12::D3D12DescriptorStorageBudget;
using duct::rhi::d3d12::D3D12Device;
using duct::rhi::d3d12::D3D12GraphicsPipeline;
using duct::rhi::d3d12::D3D12GraphicsPipelineDesc;
using duct::rhi::d3d12::D3D12RootDescriptorTable;
using duct::rhi::d3d12::D3D12RootDescriptorTableKind;
using duct::rhi::d3d12::D3D12RootSignature;
using duct::rhi::d3d12::D3D12RootSignatureDesc;
using duct::rhi::d3d12::D3D12RootSignaturePlan;
using duct::rhi::d3d12::D3D12ShaderModule;
using duct::rhi::d3d12::D3D12ShaderReflection;
using duct::rhi::d3d12::D3D12ShaderResourceBinding;
using duct::rhi::d3d12::D3D12ShaderResourceKind;
using duct::rhi::d3d12::ValidateD3D12BindlessTier;
using duct::rhi::d3d12::ValidateD3D12RootSignatureCompatibility;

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
                                                 HResultMessage("CreateDXGIFactory2", result));
    }

    ComPtr<IDXGIAdapter> adapter;
    result = factory->EnumWarpAdapter(IID_PPV_ARGS(adapter.GetAddressOf()));
    if (FAILED(result)) {
        return Result<ComPtr<ID3D12Device>>::Err(
            ErrorCode::InvalidData, HResultMessage("IDXGIFactory::EnumWarpAdapter", result));
    }

    ComPtr<ID3D12Device> device;
    result = D3D12CreateDevice(adapter.Get(), D3D_FEATURE_LEVEL_11_0,
                               IID_PPV_ARGS(device.GetAddressOf()));
    if (FAILED(result)) {
        return Result<ComPtr<ID3D12Device>>::Err(ErrorCode::InvalidData,
                                                 HResultMessage("D3D12CreateDevice(WARP)", result));
    }
    return Result<ComPtr<ID3D12Device>>::Ok(std::move(device));
}

struct D3D12DeviceTestSetup {
    duct::platform::Platform platform;
    duct::platform::Window window;
    duct::rhi::AdapterInfo adapter;
};

[[nodiscard]] auto CreateD3D12DeviceTestSetup() -> Result<D3D12DeviceTestSetup> {
    auto adaptersResult = duct::rhi::d3d12::EnumerateAdapterInfos();
    if (adaptersResult.IsErr()) {
        return Result<D3D12DeviceTestSetup>::Err(adaptersResult.GetError(),
                                                 std::string(adaptersResult.GetMessage()));
    }
    auto adapterResult = duct::rhi::SelectDefaultAdapter(adaptersResult.Unwrap());
    if (adapterResult.IsErr()) {
        return Result<D3D12DeviceTestSetup>::Err(adapterResult.GetError(),
                                                 std::string(adapterResult.GetMessage()));
    }

    auto platformResult = duct::platform::Platform::Create(duct::platform::PlatformInitDesc{
        .appName = "Duct Test - D3D12 Descriptor Config",
    });
    if (platformResult.IsErr()) {
        return Result<D3D12DeviceTestSetup>::Err(platformResult.GetError(),
                                                 std::string(platformResult.GetMessage()));
    }
    duct::platform::Platform platform = std::move(platformResult).Unwrap();

    auto windowResult = platform.CreateWindow(duct::platform::WindowDesc{
        .title = "D3D12 Descriptor Config Test",
        .width = 64,
        .height = 64,
        .resizable = false,
        .highDpi = false,
    });
    if (windowResult.IsErr()) {
        return Result<D3D12DeviceTestSetup>::Err(windowResult.GetError(),
                                                 std::string(windowResult.GetMessage()));
    }

    return Result<D3D12DeviceTestSetup>::Ok(D3D12DeviceTestSetup{
        .platform = std::move(platform),
        .window = std::move(windowResult).Unwrap(),
        .adapter = adapterResult.Unwrap(),
    });
}

[[nodiscard]] auto MakeD3D12Config(RHIDescriptorHeapBudget descriptorHeapBudget) -> RHIConfig {
    RHIConfig config;
    config.enableValidation = false;
    config.enableDebugLabels = false;
    config.preferredBackend = duct::rhi::Backend::D3D12;
    config.descriptorHeapBudget = descriptorHeapBudget;
    return config;
}

[[nodiscard]] auto LoadShader(const char* fixture, ShaderStage stage, const char* entryPoint)
    -> Result<D3D12ShaderModule> {
    const std::vector<std::byte> bytecode = ReadFixture(fixture);
    if (bytecode.empty()) {
        return Result<D3D12ShaderModule>::Err(ErrorCode::InvalidData,
                                              "D3D12 shader fixture is empty");
    }
    return D3D12ShaderModule::Create(MakeShaderDesc(bytecode, stage, entryPoint));
}

[[nodiscard]] auto MakeFixtureLayoutEntries() -> std::array<BindGroupLayoutEntry, 2> {
    return {
        BindGroupLayoutEntry{0, BindingType::UniformBuffer, ShaderStageMask::Fragment, 1},
        BindGroupLayoutEntry{1, BindingType::CombinedImageSampler, ShaderStageMask::Fragment, 1},
    };
}

[[nodiscard]] auto FindTable(const D3D12RootSignaturePlan& plan, D3D12RootDescriptorTableKind kind,
                             std::uint32_t binding) -> const D3D12RootDescriptorTable* {
    const auto it = std::find_if(plan.tables.begin(), plan.tables.end(), [&](const auto& table) {
        return table.kind == kind && table.binding == binding;
    });
    return it == plan.tables.end() ? nullptr : &(*it);
}

[[nodiscard]] auto
BuildFixtureRootSignatureDesc(const BindGroupLayoutDesc& layout,
                              std::span<const D3D12ShaderReflection> reflections = {})
    -> D3D12RootSignatureDesc {
    D3D12RootSignatureDesc desc;
    desc.bindGroupLayouts = std::span<const BindGroupLayoutDesc>(&layout, 1);
    desc.shaderReflections = reflections;
    desc.debugName = "d3d12 fixture root signature";
    return desc;
}

[[nodiscard]] auto
BuildPushConstantRootSignatureDesc(std::span<const PushConstantRange> pushConstantRanges)
    -> D3D12RootSignatureDesc {
    D3D12RootSignatureDesc desc;
    desc.pushConstantRanges = pushConstantRanges;
    desc.debugName = "d3d12 push constant root signature";
    return desc;
}

[[nodiscard]] auto MakeResourceReflection(ShaderStageMask stages) -> D3D12ShaderReflection {
    D3D12ShaderReflection reflection;
    reflection.stage = ShaderStage::Fragment;
    reflection.entryPoint = "PSMain";
    reflection.resources.push_back(D3D12ShaderResourceBinding{
        .name = "FrameConstants",
        .kind = D3D12ShaderResourceKind::ConstantBuffer,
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
        GTEST_SKIP() << deviceResult.GetMessage();
    }
    ComPtr<ID3D12Device> device = std::move(deviceResult).Unwrap();

    auto storageResult =
        D3D12DescriptorStorage::Create(*device.Get(), D3D12DescriptorStorageBudget{2, 1});
    ASSERT_TRUE(storageResult.IsOk()) << storageResult.GetMessage();
    D3D12DescriptorStorage storage = std::move(storageResult).Unwrap();

    auto firstResult = storage.Allocate(D3D12DescriptorHeapKind::View);
    ASSERT_TRUE(firstResult.IsOk()) << firstResult.GetMessage();
    const D3D12DescriptorAllocation first = firstResult.Unwrap();
    EXPECT_TRUE(storage.IsLive(first));

    auto secondResult = storage.Allocate(D3D12DescriptorHeapKind::View);
    ASSERT_TRUE(secondResult.IsOk()) << secondResult.GetMessage();
    const D3D12DescriptorAllocation second = secondResult.Unwrap();
    EXPECT_TRUE(storage.IsLive(second));
    EXPECT_EQ(storage.LiveCount(D3D12DescriptorHeapKind::View), 2u);
    EXPECT_EQ(storage.FreeCount(D3D12DescriptorHeapKind::View), 0u);

    auto exhausted = storage.Allocate(D3D12DescriptorHeapKind::View);
    ASSERT_TRUE(exhausted.IsErr());
    EXPECT_EQ(exhausted.GetError(), ErrorCode::DescriptorPoolExhausted);

    auto retire = storage.Retire(first, 10);
    ASSERT_TRUE(retire.IsOk()) << retire.GetMessage();
    EXPECT_FALSE(storage.IsLive(first));
    EXPECT_EQ(storage.LiveCount(D3D12DescriptorHeapKind::View), 1u);

    storage.ReleaseCompleted(9);
    exhausted = storage.Allocate(D3D12DescriptorHeapKind::View);
    ASSERT_TRUE(exhausted.IsErr());
    EXPECT_EQ(exhausted.GetError(), ErrorCode::DescriptorPoolExhausted);

    storage.ReleaseCompleted(10);
    auto reusedResult = storage.Allocate(D3D12DescriptorHeapKind::View);
    ASSERT_TRUE(reusedResult.IsOk()) << reusedResult.GetMessage();
    const D3D12DescriptorAllocation reused = reusedResult.Unwrap();
    EXPECT_EQ(reused.index, first.index);
    EXPECT_NE(reused.generation, first.generation);
    EXPECT_TRUE(storage.IsLive(reused));
    EXPECT_FALSE(storage.IsLive(first));

    auto staleRetire = storage.Retire(first, 11);
    ASSERT_TRUE(staleRetire.IsErr());
    EXPECT_EQ(staleRetire.GetError(), ErrorCode::InvalidData);

    auto sampler = storage.Allocate(D3D12DescriptorHeapKind::Sampler);
    ASSERT_TRUE(sampler.IsOk()) << sampler.GetMessage();
    auto samplerExhausted = storage.Allocate(D3D12DescriptorHeapKind::Sampler);
    ASSERT_TRUE(samplerExhausted.IsErr());
    EXPECT_EQ(samplerExhausted.GetError(), ErrorCode::DescriptorPoolExhausted);
}

TEST(D3D12DescriptorStorage, RejectsZeroDescriptorBudgets) {
    auto deviceResult = CreateWarpDevice();
    if (deviceResult.IsErr()) {
        GTEST_SKIP() << deviceResult.GetMessage();
    }
    ComPtr<ID3D12Device> device = std::move(deviceResult).Unwrap();

    auto zeroView =
        D3D12DescriptorStorage::Create(*device.Get(), D3D12DescriptorStorageBudget{0, 1});
    ASSERT_TRUE(zeroView.IsErr());
    EXPECT_EQ(zeroView.GetError(), ErrorCode::InvalidData);
    EXPECT_NE(zeroView.GetMessage().find("viewDescriptors must be > 0"), std::string_view::npos);

    auto zeroSampler =
        D3D12DescriptorStorage::Create(*device.Get(), D3D12DescriptorStorageBudget{1, 0});
    ASSERT_TRUE(zeroSampler.IsErr());
    EXPECT_EQ(zeroSampler.GetError(), ErrorCode::InvalidData);
    EXPECT_NE(zeroSampler.GetMessage().find("samplerDescriptors must be > 0"),
              std::string_view::npos);
}

TEST(D3D12DescriptorStorage, ReleaseUnreferencedReusesLiveAllocationAndRejectsInvalidState) {
    auto deviceResult = CreateWarpDevice();
    if (deviceResult.IsErr()) {
        GTEST_SKIP() << deviceResult.GetMessage();
    }
    ComPtr<ID3D12Device> device = std::move(deviceResult).Unwrap();

    auto storageResult =
        D3D12DescriptorStorage::Create(*device.Get(), D3D12DescriptorStorageBudget{1, 1});
    ASSERT_TRUE(storageResult.IsOk()) << storageResult.GetMessage();
    D3D12DescriptorStorage storage = std::move(storageResult).Unwrap();

    auto allocationResult = storage.Allocate(D3D12DescriptorHeapKind::View);
    ASSERT_TRUE(allocationResult.IsOk()) << allocationResult.GetMessage();
    const D3D12DescriptorAllocation allocation = allocationResult.Unwrap();
    EXPECT_TRUE(storage.IsLive(allocation));

    auto release = storage.ReleaseUnreferenced(allocation);
    ASSERT_TRUE(release.IsOk()) << release.GetMessage();
    EXPECT_FALSE(storage.IsLive(allocation));
    EXPECT_EQ(storage.LiveCount(D3D12DescriptorHeapKind::View), 0u);

    auto reusedResult = storage.Allocate(D3D12DescriptorHeapKind::View);
    ASSERT_TRUE(reusedResult.IsOk()) << reusedResult.GetMessage();
    const D3D12DescriptorAllocation reused = reusedResult.Unwrap();
    EXPECT_EQ(reused.index, allocation.index);
    EXPECT_NE(reused.generation, allocation.generation);
    EXPECT_TRUE(storage.IsLive(reused));
    EXPECT_FALSE(storage.IsLive(allocation));

    auto staleRelease = storage.ReleaseUnreferenced(allocation);
    ASSERT_TRUE(staleRelease.IsErr());
    EXPECT_EQ(staleRelease.GetError(), ErrorCode::InvalidData);
    EXPECT_NE(staleRelease.GetMessage().find("stale generation"), std::string_view::npos);

    auto retire = storage.Retire(reused, 14);
    ASSERT_TRUE(retire.IsOk()) << retire.GetMessage();
    auto retiredRelease = storage.ReleaseUnreferenced(reused);
    ASSERT_TRUE(retiredRelease.IsErr());
    EXPECT_EQ(retiredRelease.GetError(), ErrorCode::InvalidData);
    EXPECT_NE(retiredRelease.GetMessage().find("Retire(non-zero fenceValue)"),
              std::string_view::npos);
}

TEST(D3D12DescriptorStorage, UnknownHeapKindFailsExplicitly) {
    auto deviceResult = CreateWarpDevice();
    if (deviceResult.IsErr()) {
        GTEST_SKIP() << deviceResult.GetMessage();
    }
    ComPtr<ID3D12Device> device = std::move(deviceResult).Unwrap();

    auto storageResult =
        D3D12DescriptorStorage::Create(*device.Get(), D3D12DescriptorStorageBudget{1, 1});
    ASSERT_TRUE(storageResult.IsOk()) << storageResult.GetMessage();
    D3D12DescriptorStorage storage = std::move(storageResult).Unwrap();

    constexpr D3D12DescriptorHeapKind kInvalidKind = static_cast<D3D12DescriptorHeapKind>(255);
    auto allocation = storage.Allocate(kInvalidKind);
    ASSERT_TRUE(allocation.IsErr());
    EXPECT_EQ(allocation.GetError(), ErrorCode::InvalidData);
    EXPECT_NE(allocation.GetMessage().find("unknown descriptor heap kind"), std::string_view::npos);

    D3D12DescriptorAllocation invalidAllocation{};
    invalidAllocation.kind = kInvalidKind;
    invalidAllocation.generation = 1;

    auto release = storage.ReleaseUnreferenced(invalidAllocation);
    ASSERT_TRUE(release.IsErr());
    EXPECT_EQ(release.GetError(), ErrorCode::InvalidData);
    EXPECT_NE(release.GetMessage().find("unknown descriptor heap kind"), std::string_view::npos);

    auto retire = storage.Retire(invalidAllocation, 3);
    ASSERT_TRUE(retire.IsErr());
    EXPECT_EQ(retire.GetError(), ErrorCode::InvalidData);
    EXPECT_NE(retire.GetMessage().find("unknown descriptor heap kind"), std::string_view::npos);
}

TEST(D3D12DescriptorStorage, RejectsFenceValueZeroOnRetire) {
    auto deviceResult = CreateWarpDevice();
    if (deviceResult.IsErr()) {
        GTEST_SKIP() << deviceResult.GetMessage();
    }
    ComPtr<ID3D12Device> device = std::move(deviceResult).Unwrap();

    auto storageResult =
        D3D12DescriptorStorage::Create(*device.Get(), D3D12DescriptorStorageBudget{1, 1});
    ASSERT_TRUE(storageResult.IsOk()) << storageResult.GetMessage();
    D3D12DescriptorStorage storage = std::move(storageResult).Unwrap();

    auto allocationResult = storage.Allocate(D3D12DescriptorHeapKind::View);
    ASSERT_TRUE(allocationResult.IsOk()) << allocationResult.GetMessage();
    const D3D12DescriptorAllocation allocation = allocationResult.Unwrap();

    auto retire = storage.Retire(allocation, 0);
    ASSERT_TRUE(retire.IsErr());
    EXPECT_EQ(retire.GetError(), ErrorCode::InvalidData);
    EXPECT_NE(retire.GetMessage().find("fence value"), std::string_view::npos);
    EXPECT_TRUE(storage.IsLive(allocation));
}

TEST(D3D12DescriptorStorage, ExhaustionReportsHeapCapacityAndHighWater) {
    auto deviceResult = CreateWarpDevice();
    if (deviceResult.IsErr()) {
        GTEST_SKIP() << deviceResult.GetMessage();
    }
    ComPtr<ID3D12Device> device = std::move(deviceResult).Unwrap();

    auto storageResult =
        D3D12DescriptorStorage::Create(*device.Get(), D3D12DescriptorStorageBudget{1, 1});
    ASSERT_TRUE(storageResult.IsOk()) << storageResult.GetMessage();
    D3D12DescriptorStorage storage = std::move(storageResult).Unwrap();

    ASSERT_TRUE(storage.Allocate(D3D12DescriptorHeapKind::View).IsOk());
    auto exhausted = storage.Allocate(D3D12DescriptorHeapKind::View);

    ASSERT_TRUE(exhausted.IsErr());
    EXPECT_EQ(exhausted.GetError(), ErrorCode::DescriptorPoolExhausted);
    const std::string message{exhausted.GetMessage()};
    EXPECT_NE(message.find("type=CBV/SRV/UAV"), std::string::npos);
    EXPECT_NE(message.find("capacity=1"), std::string::npos);
    EXPECT_NE(message.find("highWater=1"), std::string::npos);
}

TEST(D3D12DescriptorStorage, DescriptorDiagnosticsReportCapacityLiveHighWaterAndFree) {
    auto deviceResult = CreateWarpDevice();
    if (deviceResult.IsErr()) {
        GTEST_SKIP() << deviceResult.GetMessage();
    }
    ComPtr<ID3D12Device> device = std::move(deviceResult).Unwrap();

    auto storageResult =
        D3D12DescriptorStorage::Create(*device.Get(), D3D12DescriptorStorageBudget{2, 1});
    ASSERT_TRUE(storageResult.IsOk()) << storageResult.GetMessage();
    D3D12DescriptorStorage storage = std::move(storageResult).Unwrap();

    auto initial = storage.CaptureDescriptorHeapDiagnostics();
    ASSERT_TRUE(initial.supported);
    EXPECT_EQ(initial.viewDescriptors.capacity, 2u);
    EXPECT_EQ(initial.viewDescriptors.liveCount, 0u);
    EXPECT_EQ(initial.viewDescriptors.highWaterMark, 0u);
    EXPECT_EQ(initial.viewDescriptors.freeCount, 2u);
    EXPECT_EQ(initial.samplerDescriptors.capacity, 1u);
    EXPECT_EQ(initial.samplerDescriptors.freeCount, 1u);

    auto firstView = storage.Allocate(D3D12DescriptorHeapKind::View);
    ASSERT_TRUE(firstView.IsOk()) << firstView.GetMessage();
    auto secondView = storage.Allocate(D3D12DescriptorHeapKind::View);
    ASSERT_TRUE(secondView.IsOk()) << secondView.GetMessage();
    auto sampler = storage.Allocate(D3D12DescriptorHeapKind::Sampler);
    ASSERT_TRUE(sampler.IsOk()) << sampler.GetMessage();

    auto full = storage.CaptureDescriptorHeapDiagnostics();
    EXPECT_EQ(full.viewDescriptors.liveCount, 2u);
    EXPECT_EQ(full.viewDescriptors.highWaterMark, 2u);
    EXPECT_EQ(full.viewDescriptors.freeCount, 0u);
    EXPECT_EQ(full.samplerDescriptors.liveCount, 1u);
    EXPECT_EQ(full.samplerDescriptors.highWaterMark, 1u);
    EXPECT_EQ(full.samplerDescriptors.freeCount, 0u);

    auto retire = storage.Retire(firstView.Unwrap(), 3);
    ASSERT_TRUE(retire.IsOk()) << retire.GetMessage();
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

TEST(D3D12Device, CustomDescriptorHeapBudgetIsReportedByRhiDiagnostics) {
    auto setupResult = CreateD3D12DeviceTestSetup();
    if (setupResult.IsErr()) {
        GTEST_SKIP() << setupResult.GetMessage();
    }
    D3D12DeviceTestSetup setup = std::move(setupResult).Unwrap();

    auto deviceResult = D3D12Device::Create(
        MakeD3D12Config(RHIDescriptorHeapBudget{.viewDescriptors = 3, .samplerDescriptors = 2}),
        setup.adapter, setup.window);
    if (deviceResult.IsErr()) {
        GTEST_SKIP() << deviceResult.GetMessage();
    }
    auto device = std::move(deviceResult).Unwrap();

    const auto diagnostics = device->CaptureDescriptorHeapDiagnostics();
    ASSERT_TRUE(diagnostics.supported);
    EXPECT_EQ(diagnostics.viewDescriptors.capacity, 3u);
    EXPECT_EQ(diagnostics.viewDescriptors.liveCount, 0u);
    EXPECT_EQ(diagnostics.viewDescriptors.highWaterMark, 0u);
    EXPECT_EQ(diagnostics.viewDescriptors.freeCount, 3u);
    EXPECT_EQ(diagnostics.samplerDescriptors.capacity, 2u);
    EXPECT_EQ(diagnostics.samplerDescriptors.freeCount, 2u);
}

TEST(D3D12Device, ZeroDescriptorHeapBudgetFailsDeviceCreation) {
    auto setupResult = CreateD3D12DeviceTestSetup();
    if (setupResult.IsErr()) {
        GTEST_SKIP() << setupResult.GetMessage();
    }
    D3D12DeviceTestSetup setup = std::move(setupResult).Unwrap();

    auto controlDevice = D3D12Device::Create(
        MakeD3D12Config(RHIDescriptorHeapBudget{.viewDescriptors = 1, .samplerDescriptors = 1}),
        setup.adapter, setup.window);
    if (controlDevice.IsErr()) {
        GTEST_SKIP() << controlDevice.GetMessage();
    }
    auto control = std::move(controlDevice).Unwrap();
    control.reset();

    auto zeroView = D3D12Device::Create(
        MakeD3D12Config(RHIDescriptorHeapBudget{.viewDescriptors = 0, .samplerDescriptors = 1}),
        setup.adapter, setup.window);
    ASSERT_TRUE(zeroView.IsErr());
    EXPECT_EQ(zeroView.GetError(), ErrorCode::InvalidData);
    EXPECT_NE(zeroView.GetMessage().find("viewDescriptors must be > 0"), std::string_view::npos);
}

TEST(D3D12DescriptorStorage, BindlessMaterialSceneTablesRequireResourceBindingTier3) {
    auto result =
        ValidateD3D12BindlessTier(D3D12_RESOURCE_BINDING_TIER_2, "BindlessSampledTextures");

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), ErrorCode::InvalidData);
    EXPECT_NE(result.GetMessage().find("Resource Binding Tier 3"), std::string_view::npos);
    EXPECT_NE(result.GetMessage().find("BindlessSampledTextures"), std::string_view::npos);
}

TEST(D3D12RootSignature, PlansCbvSrvAndSamplerTablesFromRhiLayout) {
    auto vertexShaderResult =
        LoadShader("d1_shader_reflection.vs.dxil", ShaderStage::Vertex, "VSMain");
    if (vertexShaderResult.IsErr() && IsMissingDxCompiler(vertexShaderResult.GetMessage())) {
        GTEST_SKIP() << vertexShaderResult.GetMessage();
    }
    ASSERT_TRUE(vertexShaderResult.IsOk()) << vertexShaderResult.GetMessage();
    const D3D12ShaderModule vertexShader = std::move(vertexShaderResult).Unwrap();

    auto pixelShaderResult =
        LoadShader("d1_shader_reflection.ps.dxil", ShaderStage::Fragment, "PSMain");
    if (pixelShaderResult.IsErr() && IsMissingDxCompiler(pixelShaderResult.GetMessage())) {
        GTEST_SKIP() << pixelShaderResult.GetMessage();
    }
    ASSERT_TRUE(pixelShaderResult.IsOk()) << pixelShaderResult.GetMessage();
    const D3D12ShaderModule pixelShader = std::move(pixelShaderResult).Unwrap();

    const auto entries = MakeFixtureLayoutEntries();
    const BindGroupLayoutDesc layout{std::span<const BindGroupLayoutEntry>(entries),
                                     "d3d12 fixture layout"};
    const std::array<D3D12ShaderReflection, 2> reflections{
        vertexShader.Reflection(),
        pixelShader.Reflection(),
    };

    auto planResult = BuildD3D12RootSignaturePlan(
        BuildFixtureRootSignatureDesc(layout, std::span<const D3D12ShaderReflection>(reflections)));
    ASSERT_TRUE(planResult.IsOk()) << planResult.GetMessage();
    const D3D12RootSignaturePlan plan = std::move(planResult).Unwrap();

    EXPECT_EQ(plan.tables.size(), 3u);
    EXPECT_EQ(plan.rootDwordCost, 3u);
    EXPECT_EQ(plan.maxBindGroups, 1u);
    EXPECT_EQ(plan.maxPushConstantBytes, 0u);

    const D3D12RootDescriptorTable* cbv = FindTable(plan, D3D12RootDescriptorTableKind::Cbv, 0);
    ASSERT_NE(cbv, nullptr);
    EXPECT_EQ(cbv->shaderRegister, 0u);
    EXPECT_EQ(cbv->registerSpace, 0u);

    const D3D12RootDescriptorTable* srv = FindTable(plan, D3D12RootDescriptorTableKind::Srv, 1);
    ASSERT_NE(srv, nullptr);
    EXPECT_EQ(srv->shaderRegister, 1u);
    EXPECT_EQ(srv->registerSpace, 0u);

    const D3D12RootDescriptorTable* sampler =
        FindTable(plan, D3D12RootDescriptorTableKind::Sampler, 1);
    ASSERT_NE(sampler, nullptr);
    EXPECT_EQ(sampler->shaderRegister, 1u);
    EXPECT_EQ(sampler->registerSpace, 0u);
}

TEST(D3D12RootSignature, PlansEmptyRootSignature) {
    D3D12RootSignatureDesc desc;
    desc.debugName = "d3d12 empty root signature";

    auto planResult = BuildD3D12RootSignaturePlan(desc);
    ASSERT_TRUE(planResult.IsOk()) << planResult.GetMessage();
    const D3D12RootSignaturePlan plan = std::move(planResult).Unwrap();

    EXPECT_TRUE(plan.tables.empty());
    EXPECT_TRUE(plan.rootConstants.empty());
    EXPECT_EQ(plan.rootDwordCost, 0u);
    EXPECT_EQ(plan.maxBindGroups, 0u);
    EXPECT_EQ(plan.maxPushConstantBytes, 0u);
}

TEST(D3D12RootSignature, CreatesEmptyNativeRootSignatureOnWarp) {
    auto deviceResult = CreateWarpDevice();
    if (deviceResult.IsErr()) {
        GTEST_SKIP() << deviceResult.GetMessage();
    }
    ComPtr<ID3D12Device> device = std::move(deviceResult).Unwrap();

    D3D12RootSignatureDesc desc;
    desc.debugName = "d3d12 empty native root signature";
    auto rootSignatureResult = D3D12RootSignature::Create(*device.Get(), desc);

    ASSERT_TRUE(rootSignatureResult.IsOk()) << rootSignatureResult.GetMessage();
    const D3D12RootSignature rootSignature = std::move(rootSignatureResult).Unwrap();
    EXPECT_TRUE(rootSignature.IsValid());
    EXPECT_TRUE(rootSignature.Plan().tables.empty());
    EXPECT_TRUE(rootSignature.Plan().rootConstants.empty());
}

TEST(D3D12RootSignature, PlansPushConstantsAsRootConstants) {
    const std::array<PushConstantRange, 2> ranges{{
        PushConstantRange{.stages = ShaderStageMask::Vertex, .offset = 0, .size = 64},
        PushConstantRange{.stages = ShaderStageMask::Fragment, .offset = 64, .size = 16},
    }};

    auto planResult = BuildD3D12RootSignaturePlan(
        BuildPushConstantRootSignatureDesc(std::span<const PushConstantRange>(ranges)));
    ASSERT_TRUE(planResult.IsOk()) << planResult.GetMessage();
    const D3D12RootSignaturePlan plan = std::move(planResult).Unwrap();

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
        GTEST_SKIP() << deviceResult.GetMessage();
    }
    ComPtr<ID3D12Device> device = std::move(deviceResult).Unwrap();

    const std::array<PushConstantRange, 1> ranges{{
        PushConstantRange{.stages = ShaderStageMask::Vertex, .offset = 0, .size = 64},
    }};
    auto rootSignatureResult = D3D12RootSignature::Create(
        *device.Get(),
        BuildPushConstantRootSignatureDesc(std::span<const PushConstantRange>(ranges)));

    ASSERT_TRUE(rootSignatureResult.IsOk()) << rootSignatureResult.GetMessage();
    const D3D12RootSignature rootSignature = std::move(rootSignatureResult).Unwrap();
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

    D3D12ShaderReflection reflection;
    reflection.stage = ShaderStage::Vertex;
    reflection.entryPoint = "VSMain";
    reflection.resources.push_back(D3D12ShaderResourceBinding{
        .name = "PushConstants",
        .kind = D3D12ShaderResourceKind::ConstantBuffer,
        .bindPoint = 0,
        .space = 1,
        .count = 1,
        .stages = ShaderStageMask::Vertex,
    });
    const std::array<D3D12ShaderReflection, 1> reflections{reflection};

    D3D12RootSignatureDesc desc;
    desc.bindGroupLayouts = std::span<const BindGroupLayoutDesc>(&layout, 1);
    desc.pushConstantRanges = std::span<const PushConstantRange>(ranges);
    desc.shaderReflections = std::span<const D3D12ShaderReflection>(reflections);
    desc.debugName = "d3d12 push constant reflection root signature";

    auto planResult = BuildD3D12RootSignaturePlan(desc);
    ASSERT_TRUE(planResult.IsOk()) << planResult.GetMessage();
    const D3D12RootSignaturePlan plan = std::move(planResult).Unwrap();
    ASSERT_EQ(plan.rootConstants.size(), 1u);
    EXPECT_EQ(plan.rootConstants[0].registerSpace, 1u);
}

TEST(D3D12RootSignature, RejectsPushConstantReflectionStageMismatch) {
    const std::array<PushConstantRange, 1> ranges{{
        PushConstantRange{.stages = ShaderStageMask::Fragment, .offset = 0, .size = 16},
    }};
    D3D12ShaderReflection reflection;
    reflection.stage = ShaderStage::Vertex;
    reflection.entryPoint = "VSMain";
    reflection.resources.push_back(D3D12ShaderResourceBinding{
        .name = "PushConstants",
        .kind = D3D12ShaderResourceKind::ConstantBuffer,
        .bindPoint = 0,
        .space = 0,
        .count = 1,
        .stages = ShaderStageMask::Vertex,
    });
    const std::array<D3D12ShaderReflection, 1> reflections{reflection};

    D3D12RootSignatureDesc desc =
        BuildPushConstantRootSignatureDesc(std::span<const PushConstantRange>(ranges));
    desc.shaderReflections = std::span<const D3D12ShaderReflection>(reflections);

    auto planResult = BuildD3D12RootSignaturePlan(desc);
    ASSERT_TRUE(planResult.IsErr());
    EXPECT_EQ(planResult.GetError(), ErrorCode::InvalidData);
    EXPECT_NE(planResult.GetMessage().find("push constant stage"), std::string_view::npos);
}

TEST(D3D12RootSignature, RejectsNonConstantBufferInPushConstantSpace) {
    const std::array<PushConstantRange, 1> ranges{{
        PushConstantRange{.stages = ShaderStageMask::Fragment, .offset = 0, .size = 16},
    }};
    D3D12ShaderReflection reflection;
    reflection.stage = ShaderStage::Fragment;
    reflection.entryPoint = "PSMain";
    reflection.resources.push_back(D3D12ShaderResourceBinding{
        .name = "TextureInPushConstantSpace",
        .kind = D3D12ShaderResourceKind::TextureSrv,
        .bindPoint = 0,
        .space = 0,
        .count = 1,
        .stages = ShaderStageMask::Fragment,
    });
    const std::array<D3D12ShaderReflection, 1> reflections{reflection};

    D3D12RootSignatureDesc desc =
        BuildPushConstantRootSignatureDesc(std::span<const PushConstantRange>(ranges));
    desc.shaderReflections = std::span<const D3D12ShaderReflection>(reflections);

    auto planResult = BuildD3D12RootSignaturePlan(desc);
    ASSERT_TRUE(planResult.IsErr());
    EXPECT_EQ(planResult.GetError(), ErrorCode::InvalidData);
    EXPECT_NE(planResult.GetMessage().find("register space without a bind group"),
              std::string_view::npos);
}

TEST(D3D12RootSignature, RejectsPushConstantsExceedingRootDwordBudget) {
    const std::array<PushConstantRange, 1> ranges{{
        PushConstantRange{.stages = ShaderStageMask::Vertex, .offset = 0, .size = 260},
    }};

    auto planResult = BuildD3D12RootSignaturePlan(
        BuildPushConstantRootSignatureDesc(std::span<const PushConstantRange>(ranges)));

    ASSERT_TRUE(planResult.IsErr());
    EXPECT_EQ(planResult.GetError(), ErrorCode::InvalidData);
    EXPECT_NE(planResult.GetMessage().find("64 DWORD budget"), std::string_view::npos);
}

TEST(D3D12RootSignature, RejectsShaderRegisterMismatchBeforeDriverCall) {
    auto pixelShaderResult =
        LoadShader("d1_shader_reflection.ps.dxil", ShaderStage::Fragment, "PSMain");
    if (pixelShaderResult.IsErr() && IsMissingDxCompiler(pixelShaderResult.GetMessage())) {
        GTEST_SKIP() << pixelShaderResult.GetMessage();
    }
    ASSERT_TRUE(pixelShaderResult.IsOk()) << pixelShaderResult.GetMessage();
    const D3D12ShaderModule pixelShader = std::move(pixelShaderResult).Unwrap();

    const std::array<BindGroupLayoutEntry, 2> entries{
        BindGroupLayoutEntry{0, BindingType::UniformBuffer, ShaderStageMask::Fragment, 1},
        BindGroupLayoutEntry{2, BindingType::CombinedImageSampler, ShaderStageMask::Fragment, 1},
    };
    const BindGroupLayoutDesc layout{std::span<const BindGroupLayoutEntry>(entries),
                                     "d3d12 mismatch layout"};
    const std::array<D3D12ShaderReflection, 1> reflections{pixelShader.Reflection()};

    auto planResult = BuildD3D12RootSignaturePlan(
        BuildFixtureRootSignatureDesc(layout, std::span<const D3D12ShaderReflection>(reflections)));
    ASSERT_TRUE(planResult.IsErr());
    EXPECT_EQ(planResult.GetError(), ErrorCode::InvalidData);
    EXPECT_NE(planResult.GetMessage().find("no matching RHI binding"), std::string_view::npos);
}

TEST(D3D12RootSignature, RejectsPartialShaderStageVisibilityBeforeDriverCall) {
    const std::array<BindGroupLayoutEntry, 1> entries{
        BindGroupLayoutEntry{0, BindingType::UniformBuffer, ShaderStageMask::Fragment, 1},
    };
    const BindGroupLayoutDesc layout{std::span<const BindGroupLayoutEntry>(entries),
                                     "d3d12 partial stage layout"};
    const D3D12ShaderReflection reflection =
        MakeResourceReflection(ShaderStageMask::Vertex | ShaderStageMask::Fragment);
    const std::array<D3D12ShaderReflection, 1> reflections{reflection};

    auto planResult = BuildD3D12RootSignaturePlan(
        BuildFixtureRootSignatureDesc(layout, std::span<const D3D12ShaderReflection>(reflections)));
    ASSERT_TRUE(planResult.IsErr());
    EXPECT_EQ(planResult.GetError(), ErrorCode::InvalidData);
    EXPECT_NE(planResult.GetMessage().find("stage"), std::string_view::npos);

    auto uncheckedPlan = BuildD3D12RootSignaturePlan(BuildFixtureRootSignatureDesc(layout));
    ASSERT_TRUE(uncheckedPlan.IsOk()) << uncheckedPlan.GetMessage();
    auto compatibility =
        ValidateD3D12RootSignatureCompatibility(uncheckedPlan.Unwrap(), reflection);
    ASSERT_TRUE(compatibility.IsErr());
    EXPECT_EQ(compatibility.GetError(), ErrorCode::InvalidData);
    EXPECT_NE(compatibility.GetMessage().find("visibility"), std::string_view::npos);
}

TEST(D3D12GraphicsPipeline, CreatesRootSignatureAndGraphicsPsoOnWarp) {
    auto deviceResult = CreateWarpDevice();
    if (deviceResult.IsErr()) {
        GTEST_SKIP() << deviceResult.GetMessage();
    }
    ComPtr<ID3D12Device> device = std::move(deviceResult).Unwrap();

    auto vertexShaderResult =
        LoadShader("d1_shader_reflection.vs.dxil", ShaderStage::Vertex, "VSMain");
    if (vertexShaderResult.IsErr() && IsMissingDxCompiler(vertexShaderResult.GetMessage())) {
        GTEST_SKIP() << vertexShaderResult.GetMessage();
    }
    ASSERT_TRUE(vertexShaderResult.IsOk()) << vertexShaderResult.GetMessage();
    const D3D12ShaderModule vertexShader = std::move(vertexShaderResult).Unwrap();

    auto pixelShaderResult =
        LoadShader("d1_shader_reflection.ps.dxil", ShaderStage::Fragment, "PSMain");
    if (pixelShaderResult.IsErr() && IsMissingDxCompiler(pixelShaderResult.GetMessage())) {
        GTEST_SKIP() << pixelShaderResult.GetMessage();
    }
    ASSERT_TRUE(pixelShaderResult.IsOk()) << pixelShaderResult.GetMessage();
    const D3D12ShaderModule pixelShader = std::move(pixelShaderResult).Unwrap();

    const auto entries = MakeFixtureLayoutEntries();
    const BindGroupLayoutDesc layout{std::span<const BindGroupLayoutEntry>(entries),
                                     "d3d12 fixture layout"};
    const std::array<D3D12ShaderReflection, 2> reflections{
        vertexShader.Reflection(),
        pixelShader.Reflection(),
    };

    auto rootSignatureResult = D3D12RootSignature::Create(
        *device.Get(),
        BuildFixtureRootSignatureDesc(layout, std::span<const D3D12ShaderReflection>(reflections)));
    ASSERT_TRUE(rootSignatureResult.IsOk()) << rootSignatureResult.GetMessage();
    const D3D12RootSignature rootSignature = std::move(rootSignatureResult).Unwrap();
    EXPECT_TRUE(rootSignature.IsValid());

    const std::array<VertexAttributeDesc, 2> attributes{
        VertexAttributeDesc{0, VertexFormat::Float32x3, 0},
        VertexAttributeDesc{1, VertexFormat::Float32x2, 12},
    };
    const std::array<VertexBufferLayoutDesc, 1> vertexBuffers{
        VertexBufferLayoutDesc{0, 20, std::span<const VertexAttributeDesc>(attributes)},
    };

    D3D12GraphicsPipelineDesc pipelineDesc;
    pipelineDesc.vertexShader = &vertexShader;
    pipelineDesc.fragmentShader = &pixelShader;
    pipelineDesc.rootSignature = &rootSignature;
    pipelineDesc.colorAttachmentFormat = Format::R8G8B8A8_UNorm;
    pipelineDesc.vertexBuffers = std::span<const VertexBufferLayoutDesc>(vertexBuffers);
    pipelineDesc.debugName = "d3d12 fixture pipeline";

    auto pipelineResult = D3D12GraphicsPipeline::Create(*device.Get(), pipelineDesc);
    ASSERT_TRUE(pipelineResult.IsOk()) << pipelineResult.GetMessage();
    const D3D12GraphicsPipeline pipeline = std::move(pipelineResult).Unwrap();
    EXPECT_TRUE(pipeline.IsValid());
}

TEST(D3D12GraphicsPipeline, RejectsMissingShaderInputBeforePsoCreate) {
    auto deviceResult = CreateWarpDevice();
    if (deviceResult.IsErr()) {
        GTEST_SKIP() << deviceResult.GetMessage();
    }
    ComPtr<ID3D12Device> device = std::move(deviceResult).Unwrap();

    auto vertexShaderResult =
        LoadShader("d1_shader_reflection.vs.dxil", ShaderStage::Vertex, "VSMain");
    if (vertexShaderResult.IsErr() && IsMissingDxCompiler(vertexShaderResult.GetMessage())) {
        GTEST_SKIP() << vertexShaderResult.GetMessage();
    }
    ASSERT_TRUE(vertexShaderResult.IsOk()) << vertexShaderResult.GetMessage();
    const D3D12ShaderModule vertexShader = std::move(vertexShaderResult).Unwrap();

    auto pixelShaderResult =
        LoadShader("d1_shader_reflection.ps.dxil", ShaderStage::Fragment, "PSMain");
    if (pixelShaderResult.IsErr() && IsMissingDxCompiler(pixelShaderResult.GetMessage())) {
        GTEST_SKIP() << pixelShaderResult.GetMessage();
    }
    ASSERT_TRUE(pixelShaderResult.IsOk()) << pixelShaderResult.GetMessage();
    const D3D12ShaderModule pixelShader = std::move(pixelShaderResult).Unwrap();

    const auto entries = MakeFixtureLayoutEntries();
    const BindGroupLayoutDesc layout{std::span<const BindGroupLayoutEntry>(entries),
                                     "d3d12 fixture layout"};
    const std::array<D3D12ShaderReflection, 2> reflections{
        vertexShader.Reflection(),
        pixelShader.Reflection(),
    };

    auto rootSignatureResult = D3D12RootSignature::Create(
        *device.Get(),
        BuildFixtureRootSignatureDesc(layout, std::span<const D3D12ShaderReflection>(reflections)));
    ASSERT_TRUE(rootSignatureResult.IsOk()) << rootSignatureResult.GetMessage();
    const D3D12RootSignature rootSignature = std::move(rootSignatureResult).Unwrap();

    const std::array<VertexAttributeDesc, 1> attributes{
        VertexAttributeDesc{0, VertexFormat::Float32x3, 0},
    };
    const std::array<VertexBufferLayoutDesc, 1> vertexBuffers{
        VertexBufferLayoutDesc{0, 12, std::span<const VertexAttributeDesc>(attributes)},
    };

    D3D12GraphicsPipelineDesc pipelineDesc;
    pipelineDesc.vertexShader = &vertexShader;
    pipelineDesc.fragmentShader = &pixelShader;
    pipelineDesc.rootSignature = &rootSignature;
    pipelineDesc.colorAttachmentFormat = Format::R8G8B8A8_UNorm;
    pipelineDesc.vertexBuffers = std::span<const VertexBufferLayoutDesc>(vertexBuffers);

    auto pipelineResult = D3D12GraphicsPipeline::Create(*device.Get(), pipelineDesc);
    ASSERT_TRUE(pipelineResult.IsErr());
    EXPECT_EQ(pipelineResult.GetError(), ErrorCode::InvalidData);
    EXPECT_NE(pipelineResult.GetMessage().find("shader input"), std::string_view::npos);
}

TEST(D3D12GraphicsPipeline, RejectsRootSignatureShaderMismatchBeforePsoCreate) {
    auto deviceResult = CreateWarpDevice();
    if (deviceResult.IsErr()) {
        GTEST_SKIP() << deviceResult.GetMessage();
    }
    ComPtr<ID3D12Device> device = std::move(deviceResult).Unwrap();

    auto vertexShaderResult =
        LoadShader("d1_shader_reflection.vs.dxil", ShaderStage::Vertex, "VSMain");
    if (vertexShaderResult.IsErr() && IsMissingDxCompiler(vertexShaderResult.GetMessage())) {
        GTEST_SKIP() << vertexShaderResult.GetMessage();
    }
    ASSERT_TRUE(vertexShaderResult.IsOk()) << vertexShaderResult.GetMessage();
    const D3D12ShaderModule vertexShader = std::move(vertexShaderResult).Unwrap();

    auto pixelShaderResult =
        LoadShader("d1_shader_reflection.ps.dxil", ShaderStage::Fragment, "PSMain");
    if (pixelShaderResult.IsErr() && IsMissingDxCompiler(pixelShaderResult.GetMessage())) {
        GTEST_SKIP() << pixelShaderResult.GetMessage();
    }
    ASSERT_TRUE(pixelShaderResult.IsOk()) << pixelShaderResult.GetMessage();
    const D3D12ShaderModule pixelShader = std::move(pixelShaderResult).Unwrap();

    const std::array<BindGroupLayoutEntry, 1> entries{
        BindGroupLayoutEntry{0, BindingType::UniformBuffer, ShaderStageMask::Fragment, 1},
    };
    const BindGroupLayoutDesc layout{std::span<const BindGroupLayoutEntry>(entries),
                                     "d3d12 incomplete layout"};
    auto rootSignatureResult =
        D3D12RootSignature::Create(*device.Get(), BuildFixtureRootSignatureDesc(layout));
    ASSERT_TRUE(rootSignatureResult.IsOk()) << rootSignatureResult.GetMessage();
    const D3D12RootSignature rootSignature = std::move(rootSignatureResult).Unwrap();

    D3D12GraphicsPipelineDesc pipelineDesc;
    pipelineDesc.vertexShader = &vertexShader;
    pipelineDesc.fragmentShader = &pixelShader;
    pipelineDesc.rootSignature = &rootSignature;
    pipelineDesc.colorAttachmentFormat = Format::R8G8B8A8_UNorm;

    auto pipelineResult = D3D12GraphicsPipeline::Create(*device.Get(), pipelineDesc);
    ASSERT_TRUE(pipelineResult.IsErr());
    EXPECT_EQ(pipelineResult.GetError(), ErrorCode::InvalidData);
    EXPECT_NE(pipelineResult.GetMessage().find("does not cover shader reflection"),
              std::string_view::npos);
}

TEST(D3D12GraphicsPipeline, RejectsInvalidPipelineStateEnumsBeforePsoCreate) {
    auto deviceResult = CreateWarpDevice();
    if (deviceResult.IsErr()) {
        GTEST_SKIP() << deviceResult.GetMessage();
    }
    ComPtr<ID3D12Device> device = std::move(deviceResult).Unwrap();

    auto vertexShaderResult =
        LoadShader("d1_shader_reflection.vs.dxil", ShaderStage::Vertex, "VSMain");
    if (vertexShaderResult.IsErr() && IsMissingDxCompiler(vertexShaderResult.GetMessage())) {
        GTEST_SKIP() << vertexShaderResult.GetMessage();
    }
    ASSERT_TRUE(vertexShaderResult.IsOk()) << vertexShaderResult.GetMessage();
    const D3D12ShaderModule vertexShader = std::move(vertexShaderResult).Unwrap();

    auto pixelShaderResult =
        LoadShader("d1_shader_reflection.ps.dxil", ShaderStage::Fragment, "PSMain");
    if (pixelShaderResult.IsErr() && IsMissingDxCompiler(pixelShaderResult.GetMessage())) {
        GTEST_SKIP() << pixelShaderResult.GetMessage();
    }
    ASSERT_TRUE(pixelShaderResult.IsOk()) << pixelShaderResult.GetMessage();
    const D3D12ShaderModule pixelShader = std::move(pixelShaderResult).Unwrap();

    const auto entries = MakeFixtureLayoutEntries();
    const BindGroupLayoutDesc layout{std::span<const BindGroupLayoutEntry>(entries),
                                     "d3d12 fixture layout"};
    const std::array<D3D12ShaderReflection, 2> reflections{
        vertexShader.Reflection(),
        pixelShader.Reflection(),
    };
    auto rootSignatureResult = D3D12RootSignature::Create(
        *device.Get(),
        BuildFixtureRootSignatureDesc(layout, std::span<const D3D12ShaderReflection>(reflections)));
    ASSERT_TRUE(rootSignatureResult.IsOk()) << rootSignatureResult.GetMessage();
    const D3D12RootSignature rootSignature = std::move(rootSignatureResult).Unwrap();

    D3D12GraphicsPipelineDesc pipelineDesc;
    pipelineDesc.vertexShader = &vertexShader;
    pipelineDesc.fragmentShader = &pixelShader;
    pipelineDesc.rootSignature = &rootSignature;
    pipelineDesc.colorAttachmentFormat = Format::R8G8B8A8_UNorm;

    pipelineDesc.colorBlend.srcColorBlendFactor = static_cast<BlendFactor>(255);
    auto invalidBlendFactor = D3D12GraphicsPipeline::Create(*device.Get(), pipelineDesc);
    ASSERT_TRUE(invalidBlendFactor.IsErr());
    EXPECT_EQ(invalidBlendFactor.GetError(), ErrorCode::InvalidData);
    EXPECT_NE(invalidBlendFactor.GetMessage().find("blend factor"), std::string_view::npos);

    pipelineDesc.colorBlend = {};
    pipelineDesc.colorBlend.colorBlendOp = static_cast<BlendOp>(255);
    auto invalidBlendOp = D3D12GraphicsPipeline::Create(*device.Get(), pipelineDesc);
    ASSERT_TRUE(invalidBlendOp.IsErr());
    EXPECT_EQ(invalidBlendOp.GetError(), ErrorCode::InvalidData);
    EXPECT_NE(invalidBlendOp.GetMessage().find("blend operation"), std::string_view::npos);

    pipelineDesc.colorBlend = {};
    pipelineDesc.depthStencil.depthCompareOp = static_cast<CompareOp>(255);
    auto invalidCompareOp = D3D12GraphicsPipeline::Create(*device.Get(), pipelineDesc);
    ASSERT_TRUE(invalidCompareOp.IsErr());
    EXPECT_EQ(invalidCompareOp.GetError(), ErrorCode::InvalidData);
    EXPECT_NE(invalidCompareOp.GetMessage().find("depth compare"), std::string_view::npos);
}
