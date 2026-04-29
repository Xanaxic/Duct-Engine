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
};

} // namespace duct
