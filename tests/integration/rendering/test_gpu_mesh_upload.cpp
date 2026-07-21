// Integration test: GPU mesh upload via real Vulkan device.
// Requires a Vulkan-capable GPU. Skips gracefully if none is available.
//
// Return semantics:
//   0 + SKIP:  environment missing (no GPU, no display)
//   0 + OK:    all passed
//   1 + FAIL:  engine logic failure

#include "engine/core/error/result.h"
#include "engine/core/log/log.h"
#include "engine/core/math/geometry.h"
#include "engine/core/math/vec2.h"
#include "engine/core/math/vec3.h"
#include "engine/core/math/vec4.h"
#include "engine/platform/platform.h"
#include "engine/platform/window.h"
#include "engine/rendering/gpu_runtime/gpu_runtime.h"
#include "engine/rendering/gpu_upload/mesh_upload.h"
#include "engine/rendering/rhi/rhi_config.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_resource_desc.h"
#include "engine/resource/resource_types/mesh_resource.h"

#include <gtest/gtest.h>

#include <cstdio>

#include <cstdlib>

#include <string>

#include <string_view>

#include <SDL3/SDL.h>

#ifdef DUCT_PLATFORM_WINDOWS
#define VK_USE_PLATFORM_WIN32

#include <windows.h>
// Windows.h defines macros that conflict with our method names.
#undef GetMessage
#undef CreateWindow
#endif

namespace {

using duct::ErrorCode;
using duct::math::float2;
using duct::math::float3;
using duct::math::float4;
using duct::resource::MeshResource;
using duct::resource::StaticMeshVertex;
using duct::rhi::BufferUsage;
using duct::rhi::MemoryUsage;

// Helper: print a Result error to stdout.
void PrintError(std::string_view step, ErrorCode code, std::string_view message) {
    std::printf("[FAIL] %s: ErrorCode=%u message=%.*s\n", step.data(), static_cast<unsigned>(code),
                static_cast<int>(message.size()), message.data());
}

template <typename T> void PrintResultError(std::string_view step, const duct::Result<T>& result) {
    PrintError(step, result.GetError().Code(), result.GetError().Message());
}

// Construct a minimal indexed-triangle mesh.
[[nodiscard]] auto MakeTriangleMesh() -> MeshResource {
    std::vector<StaticMeshVertex> vertices = {
        {{0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {0.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 1.0f}},
        {{1.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {1.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 1.0f}},
        {{0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {0.5f, 1.0f}, {1.0f, 0.0f, 0.0f, 1.0f}},
    };
    std::vector<std::uint32_t> indices = {0, 1, 2};
    return MeshResource(std::move(vertices), std::move(indices));
}

} // namespace

auto RunGpuMeshUploadIntegration() -> int {
    std::printf("[INFO] test_gpu_mesh_upload starting.\n");

    // ── Initialize logging ──────────────────────────────────────────
    auto logInitResult = duct::log::Init();
    if (logInitResult.IsErr()) {
        PrintResultError("log::Init", logInitResult);
        return 1;
    }
    duct::log::SetLevel(duct::log::Level::Info);

    // ── Create platform and window ──────────────────────────────────
    duct::platform::PlatformInitDesc platformDesc;
    platformDesc.appName = "Duct Test - GPU Mesh Upload";

    auto platformResult = duct::platform::Platform::Create(platformDesc);
    if (platformResult.IsErr()) {
        PrintResultError("Platform::Create", platformResult);
        std::printf("[SKIP] Platform::Create failed (no display).\n");
        (void)duct::log::Shutdown();
        return 0;
    }
    auto platform = std::move(platformResult).Unwrap();

    duct::platform::WindowDesc windowDesc;
    windowDesc.title = "GPU Mesh Upload Test";
    windowDesc.width = 800;
    windowDesc.height = 600;
    windowDesc.resizable = true;

    auto windowResult = platform.CreateWindow(windowDesc);
    if (windowResult.IsErr()) {
        PrintResultError("Platform::CreateWindow", windowResult);
        std::printf("[SKIP] CreateWindow failed.\n");
        (void)duct::log::Shutdown();
        return 0;
    }
    auto window = std::move(windowResult).Unwrap();

    std::printf("[INFO] Platform and window created.\n");

    // ── Create RHI device ───────────────────────────────────────────
    duct::rhi::RHIConfig rhiConfig;
    rhiConfig.enableValidation = true;
    rhiConfig.maxFramesInFlight = 2;

    auto deviceResult = duct::rhi::CreateRHIDevice(rhiConfig, window);
    if (deviceResult.IsErr()) {
        PrintResultError("CreateRHIDevice", deviceResult);
        // If Vulkan is not available, skip gracefully.
        std::printf("[SKIP] CreateRHIDevice failed (no Vulkan runtime/GPU/driver).\n");
        (void)duct::log::Shutdown();
        return 0;
    }
    auto created = std::move(deviceResult).Unwrap();
    auto device = std::move(created.device);

    if (device->GetBackend() != duct::rhi::Backend::Vulkan) {
        std::printf("[FAIL] RHI device backend is not Vulkan.\n");
        (void)duct::log::Shutdown();
        return 1;
    }

    std::printf("[INFO] RHI device created (backend=Vulkan).\n");

    // ── Create GpuRuntime ──────────────────────────────────────────
    auto runtimeResult = duct::gpu_runtime::GpuRuntime::Create(
        duct::gpu_runtime::GpuRuntimeCreateDesc{.device = device.get()});
    if (runtimeResult.IsErr()) {
        PrintResultError("GpuRuntime::Create", runtimeResult);
        std::printf("[FAIL] Failed to create GpuRuntime.\n");
        device->WaitIdle();
        (void)duct::log::Shutdown();
        return 1;
    }
    auto gpuRuntime = std::move(runtimeResult).Unwrap();

    std::printf("[INFO] GpuRuntime created.\n");

    // ── Construct mesh and upload ───────────────────────────────────
    auto mesh = MakeTriangleMesh();
    std::printf("[INFO] Mesh: %u vertices, %u indices.\n", mesh.GetVertexCount(),
                mesh.GetIndexCount());

    // Validate first.
    auto validation = duct::gpu_upload::ValidateMeshForUpload(mesh);
    if (validation.IsErr()) {
        PrintResultError("ValidateMeshForUpload", validation);
        device->WaitIdle();
        (void)duct::log::Shutdown();
        return 1;
    }
    std::printf("[PASS] ValidateMeshForUpload passed.\n");

    // Upload.
    auto uploadResult = duct::gpu_upload::UploadMeshBuffers(gpuRuntime, mesh);
    if (uploadResult.IsErr()) {
        PrintResultError("UploadMeshBuffers", uploadResult);
        device->WaitIdle();
        (void)duct::log::Shutdown();
        return 1;
    }
    auto buffers = std::move(uploadResult).Unwrap();

    std::printf("[PASS] UploadMeshBuffers succeeded.\n");

    // ── Verify results ─────────────────────────────────────────────
    // Vertex buffer handle must be valid.
    if (!buffers.vertexBuffer.IsValid()) {
        std::printf("[FAIL] Vertex buffer handle is invalid.\n");
        duct::gpu_upload::DestroyMeshBuffers(gpuRuntime, buffers);
        device->WaitIdle();
        (void)duct::log::Shutdown();
        return 1;
    }
    std::printf("[PASS] Vertex buffer handle is valid.\n");

    // Index buffer handle must be valid.
    if (!buffers.indexBuffer.IsValid()) {
        std::printf("[FAIL] Index buffer handle is invalid.\n");
        duct::gpu_upload::DestroyMeshBuffers(gpuRuntime, buffers);
        device->WaitIdle();
        (void)duct::log::Shutdown();
        return 1;
    }
    std::printf("[PASS] Index buffer handle is valid.\n");

    // Query vertex buffer info to verify size and usage.
    {
        auto infoResult = device->GetBufferInfo(buffers.vertexBuffer);
        if (infoResult.IsErr()) {
            std::printf("[FAIL] GetBufferInfo (vertex) failed.\n");
            duct::gpu_upload::DestroyMeshBuffers(gpuRuntime, buffers);
            device->WaitIdle();
            (void)duct::log::Shutdown();
            return 1;
        }
        auto info = std::move(infoResult).Unwrap();
        auto expectedVbSize = static_cast<std::uint64_t>(sizeof(StaticMeshVertex)) * 3;
        if (info.size < expectedVbSize) {
            std::printf("[FAIL] Vertex buffer size %llu < expected %llu.\n",
                        static_cast<unsigned long long>(info.size),
                        static_cast<unsigned long long>(expectedVbSize));
            duct::gpu_upload::DestroyMeshBuffers(gpuRuntime, buffers);
            device->WaitIdle();
            (void)duct::log::Shutdown();
            return 1;
        }
        if (!duct::rhi::HasAnyFlag(info.usage, BufferUsage::Vertex)) {
            std::printf("[FAIL] Vertex buffer missing Vertex usage flag.\n");
            duct::gpu_upload::DestroyMeshBuffers(gpuRuntime, buffers);
            device->WaitIdle();
            (void)duct::log::Shutdown();
            return 1;
        }
        std::printf("[PASS] Vertex buffer info: size=%llu, usage=Vertex OK.\n",
                    static_cast<unsigned long long>(info.size));
    }

    // Query index buffer info to verify size and usage.
    {
        auto infoResult = device->GetBufferInfo(buffers.indexBuffer);
        if (infoResult.IsErr()) {
            std::printf("[FAIL] GetBufferInfo (index) failed.\n");
            duct::gpu_upload::DestroyMeshBuffers(gpuRuntime, buffers);
            device->WaitIdle();
            (void)duct::log::Shutdown();
            return 1;
        }
        auto info = std::move(infoResult).Unwrap();
        auto expectedIbSize = static_cast<std::uint64_t>(sizeof(std::uint32_t)) * 3;
        if (info.size < expectedIbSize) {
            std::printf("[FAIL] Index buffer size %llu < expected %llu.\n",
                        static_cast<unsigned long long>(info.size),
                        static_cast<unsigned long long>(expectedIbSize));
            duct::gpu_upload::DestroyMeshBuffers(gpuRuntime, buffers);
            device->WaitIdle();
            (void)duct::log::Shutdown();
            return 1;
        }
        if (!duct::rhi::HasAnyFlag(info.usage, BufferUsage::Index)) {
            std::printf("[FAIL] Index buffer missing Index usage flag.\n");
            duct::gpu_upload::DestroyMeshBuffers(gpuRuntime, buffers);
            device->WaitIdle();
            (void)duct::log::Shutdown();
            return 1;
        }
        std::printf("[PASS] Index buffer info: size=%llu, usage=Index OK.\n",
                    static_cast<unsigned long long>(info.size));
    }

    // Verify vertex/index counts.
    if (buffers.vertexCount != mesh.GetVertexCount()) {
        std::printf("[FAIL] Vertex count mismatch: %u vs %u.\n", buffers.vertexCount,
                    mesh.GetVertexCount());
        duct::gpu_upload::DestroyMeshBuffers(gpuRuntime, buffers);
        device->WaitIdle();
        (void)duct::log::Shutdown();
        return 1;
    }
    std::printf("[PASS] Vertex count correct: %u.\n", buffers.vertexCount);

    if (buffers.indexCount != mesh.GetIndexCount()) {
        std::printf("[FAIL] Index count mismatch: %u vs %u.\n", buffers.indexCount,
                    mesh.GetIndexCount());
        duct::gpu_upload::DestroyMeshBuffers(gpuRuntime, buffers);
        device->WaitIdle();
        (void)duct::log::Shutdown();
        return 1;
    }
    std::printf("[PASS] Index count correct: %u.\n", buffers.indexCount);

    // Verify submeshes (empty -> synthesized full range).
    if (buffers.subMeshes.size() != 1) {
        std::printf("[FAIL] Submesh count: expected 1, got %zu.\n", buffers.subMeshes.size());
        duct::gpu_upload::DestroyMeshBuffers(gpuRuntime, buffers);
        device->WaitIdle();
        (void)duct::log::Shutdown();
        return 1;
    }
    std::printf("[PASS] Submesh count correct: 1.\n");

    if (buffers.subMeshes[0].indexCount != mesh.GetIndexCount()) {
        std::printf("[FAIL] Submesh index count mismatch: %u vs %u.\n",
                    buffers.subMeshes[0].indexCount, mesh.GetIndexCount());
        duct::gpu_upload::DestroyMeshBuffers(gpuRuntime, buffers);
        device->WaitIdle();
        (void)duct::log::Shutdown();
        return 1;
    }
    std::printf("[PASS] Submesh index range correct: offset=%u count=%u.\n",
                buffers.subMeshes[0].indexOffset, buffers.subMeshes[0].indexCount);

    // Verify bounding box matches.
    {
        const auto& meshBb = mesh.GetBoundingBox();
        const auto& gpuBb = buffers.boundingBox;
        if (meshBb.min.x != gpuBb.min.x || meshBb.min.y != gpuBb.min.y ||
            meshBb.min.z != gpuBb.min.z || meshBb.max.x != gpuBb.max.x ||
            meshBb.max.y != gpuBb.max.y || meshBb.max.z != gpuBb.max.z) {
            std::printf("[FAIL] Bounding box mismatch.\n");
            duct::gpu_upload::DestroyMeshBuffers(gpuRuntime, buffers);
            device->WaitIdle();
            (void)duct::log::Shutdown();
            return 1;
        }
    }
    std::printf("[PASS] Bounding box correct: min=(%.2f,%.2f,%.2f) max=(%.2f,%.2f,%.2f).\n",
                static_cast<double>(buffers.boundingBox.min.x),
                static_cast<double>(buffers.boundingBox.min.y),
                static_cast<double>(buffers.boundingBox.min.z),
                static_cast<double>(buffers.boundingBox.max.x),
                static_cast<double>(buffers.boundingBox.max.y),
                static_cast<double>(buffers.boundingBox.max.z));

    // ── Cleanup ─────────────────────────────────────────────────────
    duct::gpu_upload::DestroyMeshBuffers(gpuRuntime, buffers);
    std::printf("[PASS] DestroyMeshBuffers completed.\n");

    device->WaitIdle();
    device.reset();
    // Window and Platform destructors handle cleanup.

    (void)duct::log::Shutdown();

    std::printf("[OK] All GPU mesh upload tests passed.\n");
    return 0;
}

TEST(GpuMeshUploadIntegration, UploadsMeshWithRealDevice) {
    EXPECT_EQ(RunGpuMeshUploadIntegration(), 0);
}
