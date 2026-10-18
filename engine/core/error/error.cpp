#include "error.h"
#include "assert.h"

#include "../log/log.h"

#include <cstdio>
#include <cstdlib>
#include <sstream>
#include <utility>

namespace duct {

namespace {

void AppendLocation(std::ostringstream& stream, const std::source_location& location) {
    stream << location.file_name() << ':' << location.line() << " (" << location.function_name()
           << ')';
}

void AppendError(std::ostringstream& stream, const Error& error, std::size_t indent) {
    const std::string padding(indent, ' ');
    stream << padding << '[' << ErrorSubsystemName(error.Subsystem()) << '/'
           << ErrorCodeName(error.Code()) << "] " << error.Message();
    if (const auto nativeCode = error.NativeCode(); nativeCode.has_value()) {
        stream << " [native=" << NativeErrorDomainName(nativeCode->domain) << ':'
               << nativeCode->value << ']';
    }
    stream << " @ ";
    AppendLocation(stream, error.Origin());

    const auto contexts = error.Contexts();
    for (auto context = contexts.rbegin(); context != contexts.rend(); ++context) {
        stream << '\n' << padding << "  context";
        if (!context->message.empty()) {
            stream << ": " << context->message;
        }
        stream << " @ ";
        AppendLocation(stream, context->location);
    }

    for (const Error& related : error.RelatedErrors()) {
        stream << '\n' << padding << "  related:\n";
        AppendError(stream, related, indent + 4);
    }
}

[[noreturn]] void FlushAndAbort() {
    const auto flushResult = log::EmergencyFlush();
    if (flushResult.IsErr()) {
        std::fprintf(stderr, "Fatal: emergency log flush failed: %.*s\n",
                     static_cast<int>(flushResult.GetError().Message().size()),
                     flushResult.GetError().Message().data());
        std::fflush(stderr);
    }
    std::abort();
}

[[noreturn]] void FatalImpl(std::string_view moduleName, std::string_view message,
                            const std::source_location& location) {
    std::fprintf(stderr, "Fatal [%.*s]: %.*s\n  at %s:%u (%s)\n",
                 static_cast<int>(moduleName.size()), moduleName.data(),
                 static_cast<int>(message.size()), message.data(), location.file_name(),
                 location.line(), location.function_name());
    std::fflush(stderr);
    const std::string categoryName(moduleName);
    log::WriteAt(log::Level::Fatal, {categoryName.c_str()}, location.file_name(),
                 static_cast<int>(location.line()), "%.*s", static_cast<int>(message.size()),
                 message.data());
    FlushAndAbort();
}

} // namespace

Error::Error(ErrorCode code, std::string message, ErrorSubsystem subsystem,
             std::optional<NativeErrorCode> nativeCode, std::source_location origin)
    : code_(code), message_(std::move(message)), subsystem_(subsystem), nativeCode_(nativeCode),
      origin_(origin) {}

auto Error::WithContext(std::string message, std::source_location location) && -> Error {
    contexts_.push_back(ErrorContext{.message = std::move(message), .location = location});
    return std::move(*this);
}

auto Error::WithRelated(Error related) && -> Error {
    relatedErrors_.push_back(std::move(related));
    return std::move(*this);
}

auto ErrorCodeName(ErrorCode code) noexcept -> std::string_view {
    switch (code) {
    case ErrorCode::Unknown:
        return "Unknown";
    case ErrorCode::FileNotFound:
        return "FileNotFound";
    case ErrorCode::FileCorrupted:
        return "FileCorrupted";
    case ErrorCode::PermissionDenied:
        return "PermissionDenied";
    case ErrorCode::DiskFull:
        return "DiskFull";
    case ErrorCode::InvalidData:
        return "InvalidData";
    case ErrorCode::DeviceLost:
        return "DeviceLost";
    case ErrorCode::OutOfGPUMemory:
        return "OutOfGPUMemory";
    case ErrorCode::ShaderCompilationFailed:
        return "ShaderCompilationFailed";
    case ErrorCode::PipelineCreationFailed:
        return "PipelineCreationFailed";
    case ErrorCode::SwapchainCreationFailed:
        return "SwapchainCreationFailed";
    case ErrorCode::OutOfMemory:
        return "OutOfMemory";
    case ErrorCode::PoolExhausted:
        return "PoolExhausted";
    case ErrorCode::DescriptorPoolExhausted:
        return "DescriptorPoolExhausted";
    case ErrorCode::FrameAllocatorExhausted:
        return "FrameAllocatorExhausted";
    case ErrorCode::InvalidPath:
        return "InvalidPath";
    case ErrorCode::AlreadyExists:
        return "AlreadyExists";
    case ErrorCode::ComponentTypeNotFound:
        return "ComponentTypeNotFound";
    case ErrorCode::SchemaVersionMismatch:
        return "SchemaVersionMismatch";
    case ErrorCode::EntityNotFound:
        return "EntityNotFound";
    case ErrorCode::EntityVersionMismatch:
        return "EntityVersionMismatch";
    case ErrorCode::ComponentRequired:
        return "ComponentRequired";
    case ErrorCode::ComponentTypeMismatch:
        return "ComponentTypeMismatch";
    case ErrorCode::AssetNotFound:
        return "AssetNotFound";
    case ErrorCode::AssetCorrupted:
        return "AssetCorrupted";
    case ErrorCode::AssetVersionMismatch:
        return "AssetVersionMismatch";
    case ErrorCode::ResourceNotFound:
        return "ResourceNotFound";
    case ErrorCode::ResourceTypeMismatch:
        return "ResourceTypeMismatch";
    case ErrorCode::ResourceNotLoaded:
        return "ResourceNotLoaded";
    case ErrorCode::JobSystemNotInitialized:
        return "JobSystemNotInitialized";
    case ErrorCode::JobSystemAlreadyInitialized:
        return "JobSystemAlreadyInitialized";
    case ErrorCode::JobSystemShuttingDown:
        return "JobSystemShuttingDown";
    case ErrorCode::JobSubmitFailed:
        return "JobSubmitFailed";
    case ErrorCode::JobWaitFailed:
        return "JobWaitFailed";
    case ErrorCode::JobExecutionFailed:
        return "JobExecutionFailed";
    case ErrorCode::NotInitialized:
        return "NotInitialized";
    case ErrorCode::InvalidState:
        return "InvalidState";
    case ErrorCode::PlatformFailure:
        return "PlatformFailure";
    case ErrorCode::BackendFailure:
        return "BackendFailure";
    case ErrorCode::SwapchainOutOfDate:
        return "SwapchainOutOfDate";
    case ErrorCode::OperationCancelled:
        return "OperationCancelled";
    }
    return "InvalidErrorCode";
}

auto ErrorSubsystemName(ErrorSubsystem subsystem) noexcept -> std::string_view {
    switch (subsystem) {
    case ErrorSubsystem::Unspecified:
        return "Unspecified";
    case ErrorSubsystem::Core:
        return "Core";
    case ErrorSubsystem::IO:
        return "IO";
    case ErrorSubsystem::Memory:
        return "Memory";
    case ErrorSubsystem::Jobs:
        return "Jobs";
    case ErrorSubsystem::Platform:
        return "Platform";
    case ErrorSubsystem::ECS:
        return "ECS";
    case ErrorSubsystem::Serialization:
        return "Serialization";
    case ErrorSubsystem::Asset:
        return "Asset";
    case ErrorSubsystem::Resource:
        return "Resource";
    case ErrorSubsystem::Rendering:
        return "Rendering";
    case ErrorSubsystem::Editor:
        return "Editor";
    case ErrorSubsystem::Networking:
        return "Networking";
    case ErrorSubsystem::Tooling:
        return "Tooling";
    case ErrorSubsystem::Application:
        return "Application";
    }
    return "InvalidSubsystem";
}

auto NativeErrorDomainName(NativeErrorDomain domain) noexcept -> std::string_view {
    switch (domain) {
    case NativeErrorDomain::Errno:
        return "errno";
    case NativeErrorDomain::Win32:
        return "Win32";
    case NativeErrorDomain::HResult:
        return "HRESULT";
    case NativeErrorDomain::Vulkan:
        return "VkResult";
    }
    return "InvalidNativeDomain";
}

auto FormatError(const Error& error) -> std::string {
    std::ostringstream stream;
    AppendError(stream, error, 0);
    return stream.str();
}

[[noreturn]] void Fatal(std::string_view moduleName, std::string_view message,
                        std::source_location location) {
    FatalImpl(moduleName, message, location);
}

[[noreturn]] void Fatal(std::string_view moduleName, const Error& error,
                        std::source_location location) {
    const std::string formatted = FormatError(error);
    FatalImpl(moduleName, formatted, location);
}

void AssertFailed(const char* condition, const char* message, const char* file, int line) {
    std::fprintf(stderr, "Assert failed: %s at %s:%d - %s\n", condition, file, line, message);
    std::fflush(stderr);
    log::WriteAt(log::Level::Fatal, {"Assert"}, file, line, "Assert failed: %s - %s", condition,
                 message);
    FlushAndAbort();
}

void VerifyFailed(const char* condition, const char* message, const char* file, int line) {
    log::Write(log::Level::Warn, log::Category{"Verify", log::Level::Verbose},
               "Verify failed: %s (%s:%d). %s", condition, file, line, message);
}

} // namespace duct
