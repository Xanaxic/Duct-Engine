#pragma once

#include <cstdint>

namespace duct {

// uint32_t is the stable on-disk type; shrinking to uint8_t would break binary serialization.
// NOLINTNEXTLINE(performance-enum-size)
enum class ErrorCode : std::uint32_t {
    Unknown = 0,
    FileNotFound = 1,
    FileCorrupted = 2,
    PermissionDenied = 3,
    DiskFull = 4,
    InvalidData = 5,
    DeviceLost = 6,
    OutOfGPUMemory = 7,
    ShaderCompilationFailed = 8,
    PipelineCreationFailed = 9,
    SwapchainCreationFailed = 10,
    OutOfMemory = 11,
    PoolExhausted = 12,
    DescriptorPoolExhausted = 13,
    FrameAllocatorExhausted = 14,
    InvalidPath = 15,
    AlreadyExists = 16,

    // Serialization
    ComponentTypeNotFound = 17,
    SchemaVersionMismatch = 18,

    // ECS
    EntityNotFound = 19,
    EntityVersionMismatch = 20,
    ComponentRequired = 21,
    ComponentTypeMismatch = 22,

    // Asset
    AssetNotFound = 23,
    AssetCorrupted = 24,
    AssetVersionMismatch = 25,

    // Resource — runtime handle/registry errors.
    // Distinct from Asset* codes which cover pipeline/bundle/file-level errors.
    // Resource* codes cover handle validation, type-checking, and registry state.
    ResourceNotFound = 26,
    ResourceTypeMismatch = 27,
    ResourceNotLoaded = 28,

    // Jobs
    JobSystemNotInitialized = 29,
    JobSystemAlreadyInitialized = 30,
    JobSystemShuttingDown = 31,
    JobSubmitFailed = 32,
    JobWaitFailed = 33,
    JobExecutionFailed = 34,

    // Cross-subsystem lifecycle and native/backend failures. Existing values above are stable.
    NotInitialized = 35,
    InvalidState = 36,
    PlatformFailure = 37,
    BackendFailure = 38,
    SwapchainOutOfDate = 39,
    OperationCancelled = 40,
};

} // namespace duct
