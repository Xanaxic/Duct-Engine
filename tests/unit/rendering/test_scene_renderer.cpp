#include "engine/rendering/scene_renderer/gpu_mesh_cache.h"
#include "engine/rendering/scene_renderer/render_camera.h"
#include "engine/rendering/scene_renderer/scene_renderer.h"

#include "engine/core/error/error_code.h"
#include "engine/core/io/vfs.h"
#include "engine/core/math/mat4.h"
#include "engine/ecs/world.h"
#include "engine/rendering/gpu_bridge/gpu_resource_bridge.h"
#include "engine/rendering/gpu_upload/mesh_upload.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_handles.h"
#include "engine/rendering/rhi/rhi_resource_desc.h"
#include "engine/rendering/rhi/rhi_swapchain.h"
#include "engine/resource/asset_registry.h"
#include "engine/resource/resource_registry.h"
#include "engine/resource/resource_traits.h"
#include "engine/resource/resource_types/mesh_resource.h"
#include "engine/scene/components/hierarchy.h"
#include "engine/scene/components/mesh_renderer.h"
#include "engine/scene/components/transform.h"
#include "engine/scene/systems/compute_world_transforms.h"

#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>
#include <utility>
#include <vector>

namespace {

using duct::ErrorCode;
using duct::math::float3;
using duct::math::float4x4;
using duct::math::Quat;
using duct::resource::MeshResource;
using duct::resource::ResourceHandle;
using duct::resource::ResourceTraits;
using duct::resource::StaticMeshVertex;
using duct::rhi::BufferDesc;
using duct::rhi::BufferHandle;
using duct::rhi::BufferInfo;
using duct::rhi::BufferUsage;
using duct::rhi::MemoryUsage;

// ===========================================================================
// Mock device — based on test_gpu_mesh_upload.cpp MockDevice
// ===========================================================================

struct MockBuffer {
    BufferDesc desc{};
    std::vector<std::byte> storage{};
    bool destroyed = false;
};

class MockDevice final : public duct::rhi::RHIDevice {
public:
    MockDevice() { buffers_.emplace_back(); }

    [[nodiscard]] auto CreateBuffer(const BufferDesc& desc) -> duct::Result<BufferHandle> override {
        ++createCount_;
        if (failNextCreateBuffer_) {
            failNextCreateBuffer_ = false;
            return duct::Result<BufferHandle>::Err(ErrorCode::InvalidData,
                                                   "mock: create buffer failure");
        }
        std::uint32_t idx = nextIndex_++;
        if (idx >= buffers_.size())
            buffers_.resize(idx + 1);
        MockBuffer mb{};
        mb.desc = desc;
        mb.storage.resize(desc.size);
        mb.destroyed = false;
        buffers_[idx] = std::move(mb);
        return duct::Result<BufferHandle>::Ok(BufferHandle(idx, 1));
    }

    void DestroyBuffer(BufferHandle handle) noexcept override {
        if (!handle.IsValid() || handle.index >= buffers_.size())
            return;
        buffers_[handle.index].destroyed = true;
    }

    [[nodiscard]] auto GetBufferInfo(BufferHandle handle) const
        -> duct::Result<BufferInfo> override {
        if (!handle.IsValid() || handle.index >= buffers_.size() ||
            buffers_[handle.index].destroyed) {
            return duct::Result<BufferInfo>::Err(ErrorCode::InvalidData,
                                                 "mock: invalid or destroyed buffer");
        }
        const auto& mb = buffers_[handle.index];
        return duct::Result<BufferInfo>::Ok(
            BufferInfo{mb.desc.size, mb.desc.usage, mb.desc.memoryUsage});
    }

    [[nodiscard]] auto WriteBuffer(BufferHandle handle, std::uint64_t offset,
                                   std::span<const std::byte> data) -> duct::Result<void> override {
        if (!handle.IsValid() || handle.index >= buffers_.size() ||
            buffers_[handle.index].destroyed) {
            return duct::Result<void>::Err(ErrorCode::InvalidData,
                                           "mock: invalid or destroyed buffer");
        }
        auto& storage = buffers_[handle.index].storage;
        if (offset + data.size() > storage.size()) {
            return duct::Result<void>::Err(ErrorCode::InvalidData,
                                           "mock: write exceeds buffer size");
        }
        std::memcpy(storage.data() + offset, data.data(), data.size());
        return duct::Result<void>::Ok();
    }

    [[nodiscard]] auto CopyBuffer(BufferHandle src, BufferHandle dst, std::uint64_t srcOffset,
                                  std::uint64_t dstOffset, std::uint64_t size)
        -> duct::Result<void> override {
        if (!src.IsValid() || src.index >= buffers_.size() || buffers_[src.index].destroyed) {
            return duct::Result<void>::Err(ErrorCode::InvalidData, "mock: invalid src");
        }
        if (!dst.IsValid() || dst.index >= buffers_.size() || buffers_[dst.index].destroyed) {
            return duct::Result<void>::Err(ErrorCode::InvalidData, "mock: invalid dst");
        }
        const auto& srcS = buffers_[src.index].storage;
        auto& dstS = buffers_[dst.index].storage;
        if (srcOffset + size > srcS.size() || dstOffset + size > dstS.size()) {
            return duct::Result<void>::Err(ErrorCode::InvalidData, "mock: copy bounds");
        }
        std::memcpy(dstS.data() + dstOffset, srcS.data() + srcOffset, size);
        return duct::Result<void>::Ok();
    }

    [[nodiscard]] auto CopyBufferToTexture(BufferHandle, duct::rhi::TextureHandle,
                                           const duct::rhi::BufferTextureCopyRegion&)
        -> duct::Result<void> override {
        return duct::Result<void>::Err(ErrorCode::InvalidData, "mock");
    }

    // Stubs
    [[nodiscard]] duct::rhi::Backend GetBackend() const noexcept override {
        return duct::rhi::Backend::Vulkan;
    }
    auto BeginFrame() -> duct::Result<void> override { return duct::Result<void>::Ok(); }
    auto ClearAndPresent(const duct::rhi::ClearColor&) -> duct::Result<void> override {
        return duct::Result<void>::Ok();
    }
    auto AbortFrame() noexcept -> void override {}
    void WaitIdle() noexcept override {}
    void OnFramebufferResize(std::uint32_t, std::uint32_t) override {}
    [[nodiscard]] auto GetSwapchain() const
        -> duct::Result<std::reference_wrapper<const duct::rhi::RHISwapchain>> override {
        return duct::Result<std::reference_wrapper<const duct::rhi::RHISwapchain>>::Err(
            ErrorCode::InvalidData, "mock");
    }
    [[nodiscard]] auto BeginCommandList() -> duct::Result<duct::rhi::RHICommandList*> override {
        return duct::Result<duct::rhi::RHICommandList*>::Err(ErrorCode::InvalidData, "mock");
    }
    [[nodiscard]] auto CreateShaderModule(const duct::rhi::ShaderModuleDesc&)
        -> duct::Result<duct::rhi::ShaderHandle> override {
        return duct::Result<duct::rhi::ShaderHandle>::Err(ErrorCode::InvalidData, "mock");
    }
    void DestroyShaderModule(duct::rhi::ShaderHandle) noexcept override {}
    [[nodiscard]] auto CreatePipelineLayout(const duct::rhi::PipelineLayoutDesc&)
        -> duct::Result<duct::rhi::PipelineHandle> override {
        return duct::Result<duct::rhi::PipelineHandle>::Err(ErrorCode::InvalidData, "mock");
    }
    void DestroyPipelineLayout(duct::rhi::PipelineHandle) noexcept override {}
    [[nodiscard]] auto CreateGraphicsPipeline(const duct::rhi::GraphicsPipelineDesc&)
        -> duct::Result<duct::rhi::PipelineHandle> override {
        return duct::Result<duct::rhi::PipelineHandle>::Err(ErrorCode::InvalidData, "mock");
    }
    void DestroyGraphicsPipeline(duct::rhi::PipelineHandle) noexcept override {}
    [[nodiscard]] auto CreateTexture(const duct::rhi::TextureDesc&)
        -> duct::Result<duct::rhi::TextureHandle> override {
        return duct::Result<duct::rhi::TextureHandle>::Err(ErrorCode::InvalidData, "mock");
    }
    void DestroyTexture(duct::rhi::TextureHandle) noexcept override {}
    [[nodiscard]] auto CreateSampler(const duct::rhi::SamplerDesc&)
        -> duct::Result<duct::rhi::SamplerHandle> override {
        return duct::Result<duct::rhi::SamplerHandle>::Err(ErrorCode::InvalidData, "mock");
    }
    void DestroySampler(duct::rhi::SamplerHandle) noexcept override {}
    [[nodiscard]] auto CreateDescriptorLayout(const duct::rhi::DescriptorLayoutDesc&)
        -> duct::Result<duct::rhi::DescriptorLayoutHandle> override {
        return duct::Result<duct::rhi::DescriptorLayoutHandle>::Err(ErrorCode::InvalidData, "mock");
    }
    void DestroyDescriptorLayout(duct::rhi::DescriptorLayoutHandle) noexcept override {}
    [[nodiscard]] auto AllocateDescriptorSet(duct::rhi::DescriptorLayoutHandle)
        -> duct::Result<duct::rhi::DescriptorSetHandle> override {
        return duct::Result<duct::rhi::DescriptorSetHandle>::Err(ErrorCode::InvalidData, "mock");
    }
    void FreeDescriptorSet(duct::rhi::DescriptorSetHandle) noexcept override {}
    [[nodiscard]] auto UpdateDescriptorSet(std::span<const duct::rhi::DescriptorWrite>)
        -> duct::Result<void> override {
        return duct::Result<void>::Err(ErrorCode::InvalidData, "mock");
    }
    [[nodiscard]] auto SubmitAndPresent(duct::rhi::RHICommandList&) -> duct::Result<void> override {
        return duct::Result<void>::Err(ErrorCode::InvalidData, "mock");
    }

private:
    std::vector<MockBuffer> buffers_{};
    std::uint32_t nextIndex_ = 1;
    std::size_t createCount_ = 0;
    bool failNextCreateBuffer_ = false;
};

// ===========================================================================
// Helper: create a triangle mesh with submeshes
// ===========================================================================

// Note: meshes must have explicit submeshes because SceneRenderer iterates
// mesh.GetSubMeshes() (not the synthesized submeshes in GpuMeshBuffers).
[[nodiscard]] auto MakeSingleSubmeshMesh() -> MeshResource {
    return MeshResource(
        std::vector<StaticMeshVertex>{
            {{0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {0.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 1.0f}},
            {{1.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {1.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 1.0f}},
            {{0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {0.5f, 1.0f}, {1.0f, 0.0f, 0.0f, 1.0f}},
        },
        std::vector<std::uint32_t>{0, 1, 2},
        std::vector<MeshResource::SubMesh>{{0, 3, 0}});
}

[[nodiscard]] auto MakeMultiSubmeshMesh() -> MeshResource {
    // Two triangles forming a quad (two submeshes)
    std::vector<StaticMeshVertex> verts = {
        {{0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {0.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 1.0f}},
        {{1.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {1.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 1.0f}},
        {{0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {0.0f, 1.0f}, {1.0f, 0.0f, 0.0f, 1.0f}},
        {{1.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {1.0f, 1.0f}, {1.0f, 0.0f, 0.0f, 1.0f}},
    };
    std::vector<std::uint32_t> idx = {0, 1, 2, 2, 1, 3};
    std::vector<MeshResource::SubMesh> sm = {{0, 3, 0}, {3, 3, 1}};
    return MeshResource(std::move(verts), std::move(idx), std::move(sm));
}

// ===========================================================================
// Visible mesh entity with MeshRenderer + LocalToWorld emits draw commands
// ===========================================================================

void TestVisibleMeshEmitsDrawCommands() {
    duct::ecs::World world;

    duct::io::VFS vfs;
    duct::resource::ResourceRegistry resources(vfs);
    duct::resource::AssetRegistry assets;

    auto mesh = MakeSingleSubmeshMesh();
    const auto path = std::string{"/meshes/test"};
    auto regResult = resources.RegisterLoaded<MeshResource>(path, std::move(mesh));
    assert(regResult.IsOk());

    auto assetId = duct::core::AssetId{1, 0};
    auto assetRegResult = assets.RegisterAsset(
        assetId, path, ResourceTraits<MeshResource>::GetTypeHash());
    assert(assetRegResult.IsOk());

    auto entity = world.CreateEntity();
    assert(!entity.IsNull());

    auto tResult = world.AddComponent<duct::scene::Transform>(entity);
    assert(tResult.IsOk());
    tResult.Unwrap().get().position = float3{0.0F, 0.0F, 0.0F};

    auto dResult = world.AddComponent<duct::scene::TransformDirty>(entity);
    assert(dResult.IsOk());

    auto mrResult = world.AddComponent<duct::scene::MeshRenderer>(entity);
    assert(mrResult.IsOk());
    auto& mr = mrResult.Unwrap().get();
    mr.visible = true;
    mr.meshRef.assetId = assetId;

    // Compute world transforms to get LocalToWorld
    duct::scene::ComputeWorldTransforms cwt(world);
    cwt.OnUpdate();

    // Set RenderViewData singleton
    (void)world.SetSingleton<duct::scene_renderer::RenderViewData>(
        duct::scene_renderer::RenderViewData{});

    // Mock device + bridge + cache
    MockDevice device;
    auto bridge = std::move(duct::gpu::GPUResourceBridge::Create(device).Unwrap());
    duct::scene_renderer::GpuMeshCache cache(device, *bridge);

    duct::scene_renderer::SceneRenderer renderer(world, resources, assets, cache);
    auto result = renderer.OnUpdate();
    assert(result.IsOk());

    const auto& drawCommands = renderer.GetDrawCommands();
    assert(drawCommands.size() == 1);
    assert(drawCommands[0].indexCount == 3);
}

// ===========================================================================
// Invisible entity (visible=false) is skipped
// ===========================================================================

void TestInvisibleEntitySkipped() {
    duct::ecs::World world;

    duct::io::VFS vfs;
    duct::resource::ResourceRegistry resources(vfs);
    duct::resource::AssetRegistry assets;

    auto mesh = MakeSingleSubmeshMesh();
    const auto path = std::string{"/meshes/test"};
    auto regResult = resources.RegisterLoaded<MeshResource>(path, std::move(mesh));
    assert(regResult.IsOk());

    auto assetId = duct::core::AssetId{1, 0};
    auto assetRegResult = assets.RegisterAsset(
        assetId, path, ResourceTraits<MeshResource>::GetTypeHash());
    assert(assetRegResult.IsOk());

    auto entity = world.CreateEntity();
    assert(!entity.IsNull());

    auto tResult = world.AddComponent<duct::scene::Transform>(entity);
    assert(tResult.IsOk());
    tResult.Unwrap().get().position = float3{0.0F, 0.0F, 0.0F};

    auto dResult = world.AddComponent<duct::scene::TransformDirty>(entity);
    assert(dResult.IsOk());

    auto mrResult = world.AddComponent<duct::scene::MeshRenderer>(entity);
    assert(mrResult.IsOk());
    auto& mr = mrResult.Unwrap().get();
    mr.visible = false; // Invisible!
    mr.meshRef.assetId = assetId;

    // Compute world transforms
    duct::scene::ComputeWorldTransforms cwt(world);
    cwt.OnUpdate();

    world.SetSingleton<duct::scene_renderer::RenderViewData>(
        duct::scene_renderer::RenderViewData{});

    MockDevice device;
    auto bridge = std::move(duct::gpu::GPUResourceBridge::Create(device).Unwrap());
    duct::scene_renderer::GpuMeshCache cache(device, *bridge);

    duct::scene_renderer::SceneRenderer renderer(world, resources, assets, cache);
    auto result = renderer.OnUpdate();
    assert(result.IsOk());

    const auto& drawCommands = renderer.GetDrawCommands();
    assert(drawCommands.size() == 0);
}

// ===========================================================================
// Entity missing LocalToWorld is not iterated (ForEachEntityWith won't match)
// ===========================================================================

void TestEntityMissingLocalToWorldNotIterated() {
    duct::ecs::World world;

    duct::io::VFS vfs;
    duct::resource::ResourceRegistry resources(vfs);
    duct::resource::AssetRegistry assets;

    auto mesh = MakeSingleSubmeshMesh();
    const auto path = std::string{"/meshes/test"};
    auto regResult = resources.RegisterLoaded<MeshResource>(path, std::move(mesh));
    assert(regResult.IsOk());

    auto assetId = duct::core::AssetId{1, 0};
    auto assetRegResult = assets.RegisterAsset(
        assetId, path, ResourceTraits<MeshResource>::GetTypeHash());
    assert(assetRegResult.IsOk());

    auto entity = world.CreateEntity();
    assert(!entity.IsNull());

    // Add Transform and MeshRenderer but NO TransformDirty (so no LocalToWorld computed)
    auto tResult = world.AddComponent<duct::scene::Transform>(entity);
    assert(tResult.IsOk());
    tResult.Unwrap().get().position = float3{0.0F, 0.0F, 0.0F};

    auto mrResult = world.AddComponent<duct::scene::MeshRenderer>(entity);
    assert(mrResult.IsOk());
    auto& mr = mrResult.Unwrap().get();
    mr.visible = true;
    mr.meshRef.assetId = assetId;

    // Do NOT run ComputeWorldTransforms — entity won't have LocalToWorld

    world.SetSingleton<duct::scene_renderer::RenderViewData>(
        duct::scene_renderer::RenderViewData{});

    MockDevice device;
    auto bridge = std::move(duct::gpu::GPUResourceBridge::Create(device).Unwrap());
    duct::scene_renderer::GpuMeshCache cache(device, *bridge);

    duct::scene_renderer::SceneRenderer renderer(world, resources, assets, cache);
    auto result = renderer.OnUpdate();
    assert(result.IsOk());

    // No entity matched ForEachEntityWith<MeshRenderer, LocalToWorld>
    const auto& drawCommands = renderer.GetDrawCommands();
    assert(drawCommands.size() == 0);
}

// ===========================================================================
// Entity with null meshRef is skipped
// ===========================================================================

void TestNullMeshRefSkipped() {
    duct::ecs::World world;

    duct::io::VFS vfs;
    duct::resource::ResourceRegistry resources(vfs);
    duct::resource::AssetRegistry assets;

    auto entity = world.CreateEntity();
    assert(!entity.IsNull());

    auto tResult = world.AddComponent<duct::scene::Transform>(entity);
    assert(tResult.IsOk());
    tResult.Unwrap().get().position = float3{0.0F, 0.0F, 0.0F};

    auto dResult = world.AddComponent<duct::scene::TransformDirty>(entity);
    assert(dResult.IsOk());

    auto mrResult = world.AddComponent<duct::scene::MeshRenderer>(entity);
    assert(mrResult.IsOk());
    auto& mr = mrResult.Unwrap().get();
    mr.visible = true;
    // Leave meshRef as default null (assetId = {0, 0})

    // Compute world transforms
    duct::scene::ComputeWorldTransforms cwt(world);
    cwt.OnUpdate();

    world.SetSingleton<duct::scene_renderer::RenderViewData>(
        duct::scene_renderer::RenderViewData{});

    MockDevice device;
    auto bridge = std::move(duct::gpu::GPUResourceBridge::Create(device).Unwrap());
    duct::scene_renderer::GpuMeshCache cache(device, *bridge);

    duct::scene_renderer::SceneRenderer renderer(world, resources, assets, cache);
    auto result = renderer.OnUpdate();
    assert(result.IsOk());

    // Null meshRef is a valid state; entity skipped, zero draw commands
    const auto& drawCommands = renderer.GetDrawCommands();
    assert(drawCommands.size() == 0);
}

// ===========================================================================
// Missing RenderViewData singleton produces zero draw commands, no crash
// ===========================================================================

void TestMissingRenderViewDataNoDrawCommands() {
    duct::ecs::World world;

    duct::io::VFS vfs;
    duct::resource::ResourceRegistry resources(vfs);
    duct::resource::AssetRegistry assets;

    auto mesh = MakeSingleSubmeshMesh();
    const auto path = std::string{"/meshes/test"};
    auto regResult = resources.RegisterLoaded<MeshResource>(path, std::move(mesh));
    assert(regResult.IsOk());

    auto assetId = duct::core::AssetId{1, 0};
    auto assetRegResult = assets.RegisterAsset(
        assetId, path, ResourceTraits<MeshResource>::GetTypeHash());
    assert(assetRegResult.IsOk());

    auto entity = world.CreateEntity();
    assert(!entity.IsNull());

    auto tResult = world.AddComponent<duct::scene::Transform>(entity);
    assert(tResult.IsOk());
    tResult.Unwrap().get().position = float3{0.0F, 0.0F, 0.0F};

    auto dResult = world.AddComponent<duct::scene::TransformDirty>(entity);
    assert(dResult.IsOk());

    auto mrResult = world.AddComponent<duct::scene::MeshRenderer>(entity);
    assert(mrResult.IsOk());
    auto& mr = mrResult.Unwrap().get();
    mr.visible = true;
    mr.meshRef.assetId = assetId;

    duct::scene::ComputeWorldTransforms cwt(world);
    cwt.OnUpdate();

    // Deliberately do NOT set RenderViewData singleton

    MockDevice device;
    auto bridge = std::move(duct::gpu::GPUResourceBridge::Create(device).Unwrap());
    duct::scene_renderer::GpuMeshCache cache(device, *bridge);

    duct::scene_renderer::SceneRenderer renderer(world, resources, assets, cache);
    auto result = renderer.OnUpdate();
    // Should return Ok() even without RenderViewData
    assert(result.IsOk());

    const auto& drawCommands = renderer.GetDrawCommands();
    assert(drawCommands.size() == 0);
}

// ===========================================================================
// Multiple submeshes produce multiple draw commands
// ===========================================================================

void TestMultipleSubmeshesProduceMultipleDrawCommands() {
    duct::ecs::World world;

    duct::io::VFS vfs;
    duct::resource::ResourceRegistry resources(vfs);
    duct::resource::AssetRegistry assets;

    auto mesh = MakeMultiSubmeshMesh();
    const auto path = std::string{"/meshes/test"};
    auto regResult = resources.RegisterLoaded<MeshResource>(path, std::move(mesh));
    assert(regResult.IsOk());

    auto assetId = duct::core::AssetId{1, 0};
    auto assetRegResult = assets.RegisterAsset(
        assetId, path, ResourceTraits<MeshResource>::GetTypeHash());
    assert(assetRegResult.IsOk());

    auto entity = world.CreateEntity();
    assert(!entity.IsNull());

    auto tResult = world.AddComponent<duct::scene::Transform>(entity);
    assert(tResult.IsOk());
    tResult.Unwrap().get().position = float3{0.0F, 0.0F, 0.0F};

    auto dResult = world.AddComponent<duct::scene::TransformDirty>(entity);
    assert(dResult.IsOk());

    auto mrResult = world.AddComponent<duct::scene::MeshRenderer>(entity);
    assert(mrResult.IsOk());
    auto& mr = mrResult.Unwrap().get();
    mr.visible = true;
    mr.meshRef.assetId = assetId;

    duct::scene::ComputeWorldTransforms cwt(world);
    cwt.OnUpdate();

    world.SetSingleton<duct::scene_renderer::RenderViewData>(
        duct::scene_renderer::RenderViewData{});

    MockDevice device;
    auto bridge = std::move(duct::gpu::GPUResourceBridge::Create(device).Unwrap());
    duct::scene_renderer::GpuMeshCache cache(device, *bridge);

    duct::scene_renderer::SceneRenderer renderer(world, resources, assets, cache);
    auto result = renderer.OnUpdate();
    assert(result.IsOk());

    const auto& drawCommands = renderer.GetDrawCommands();
    // Two submeshes should produce two draw commands
    assert(drawCommands.size() == 2);
    assert(drawCommands[0].indexCount == 3);
    assert(drawCommands[0].materialSlot == 0);
    assert(drawCommands[1].indexCount == 3);
    assert(drawCommands[1].materialSlot == 1);
}

// ===========================================================================
// SceneRenderer is constructible and GetDrawCommands returns empty on fresh
// ===========================================================================

void TestSceneRendererFreshDrawCommands() {
    duct::ecs::World world;

    duct::io::VFS vfs;
    duct::resource::ResourceRegistry resources(vfs);
    duct::resource::AssetRegistry assets;

    MockDevice device;
    auto bridge = std::move(duct::gpu::GPUResourceBridge::Create(device).Unwrap());
    duct::scene_renderer::GpuMeshCache cache(device, *bridge);

    duct::scene_renderer::SceneRenderer renderer(world, resources, assets, cache);
    const auto& drawCommands = renderer.GetDrawCommands();
    assert(drawCommands.size() == 0);
}

} // namespace

int main() {
    TestVisibleMeshEmitsDrawCommands();
    TestInvisibleEntitySkipped();
    TestEntityMissingLocalToWorldNotIterated();
    TestNullMeshRefSkipped();
    TestMissingRenderViewDataNoDrawCommands();
    TestMultipleSubmeshesProduceMultipleDrawCommands();
    TestSceneRendererFreshDrawCommands();
    return 0;
}
