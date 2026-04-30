#pragma once

#include <cstdint>

namespace duct {

// NOLINTNEXTLINE(performance-enum-size)
enum class ErrorCode : std::uint32_t {
    Unknown = 0,
    FileNotFound,
    FileCorrupted,
    PermissionDenied,
    DiskFull,
    InvalidData,
    DeviceLost,
    OutOfGPUMemory,
    ShaderCompilationFailed,
    PipelineCreationFailed,
    SwapchainCreationFailed,
    OutOfMemory,
    PoolExhausted,
    DescriptorPoolExhausted,
    FrameAllocatorExhausted,
    InvalidPath,
    AlreadyExists,

    // Serialization (Phase 2+)
    ComponentTypeNotFound,
    SchemaVersionMismatch,

    // ECS (Phase 2+)
    EntityNotFound,
    EntityVersionMismatch,
    ComponentRequired,
    ComponentTypeMismatch,

    // Asset (Phase 2+)
    AssetNotFound,
    AssetCorrupted,
    AssetVersionMismatch,
};

} // namespace duct
