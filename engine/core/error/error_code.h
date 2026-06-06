#pragma once

#include <cstdint>

namespace duct {

// uint32_t is the stable on-disk type; shrinking to uint8_t would break binary serialization.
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

    // Resource — runtime handle/registry errors (Phase 2+)
    // Distinct from Asset* codes which cover pipeline/bundle/file-level errors.
    // Resource* codes cover handle validation, type-checking, and registry state.
    ResourceNotFound,
    ResourceTypeMismatch,
    ResourceNotLoaded,

    // Jobs (Batch 1+)
    JobSystemNotInitialized,
    JobSystemAlreadyInitialized,
    JobSystemShuttingDown,
    JobSubmitFailed,
    JobWaitFailed,
    JobExecutionFailed,
};

} // namespace duct
