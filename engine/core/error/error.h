#pragma once

#include "error_code.h"

#include <cstdint>
#include <optional>
#include <source_location>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace duct {

enum class ErrorSubsystem : std::uint8_t {
    Unspecified = 0,
    Core = 1,
    IO = 2,
    Memory = 3,
    Jobs = 4,
    Platform = 5,
    ECS = 6,
    Serialization = 7,
    Asset = 8,
    Resource = 9,
    Rendering = 10,
    Editor = 11,
    Networking = 12,
    Tooling = 13,
    Application = 14,
};

enum class NativeErrorDomain : std::uint8_t {
    Errno = 0,
    Win32,
    HResult,
    Vulkan,
};

struct NativeErrorCode {
    NativeErrorDomain domain = NativeErrorDomain::Errno;
    std::int64_t value = 0;
};

struct ErrorContext {
    std::string message;
    std::source_location location;
};

class Error {
  public:
    Error(ErrorCode code, std::string message, ErrorSubsystem subsystem,
          std::optional<NativeErrorCode> nativeCode = std::nullopt,
          std::source_location origin = std::source_location::current());

    [[nodiscard]] auto Code() const noexcept -> ErrorCode { return code_; }
    [[nodiscard]] auto Message() const noexcept -> std::string_view { return message_; }
    [[nodiscard]] auto Subsystem() const noexcept -> ErrorSubsystem { return subsystem_; }
    [[nodiscard]] auto NativeCode() const noexcept -> std::optional<NativeErrorCode> {
        return nativeCode_;
    }
    [[nodiscard]] auto Origin() const noexcept -> const std::source_location& { return origin_; }
    [[nodiscard]] auto Contexts() const noexcept -> std::span<const ErrorContext> {
        return contexts_;
    }
    [[nodiscard]] auto RelatedErrors() const noexcept -> std::span<const Error> {
        return relatedErrors_;
    }

    [[nodiscard]] auto
    WithContext(std::string message,
                std::source_location location = std::source_location::current()) && -> Error;
    [[nodiscard]] auto WithRelated(Error related) && -> Error;

  private:
    ErrorCode code_;
    std::string message_;
    ErrorSubsystem subsystem_;
    std::optional<NativeErrorCode> nativeCode_;
    std::source_location origin_;
    std::vector<ErrorContext> contexts_;
    std::vector<Error> relatedErrors_;
};

[[nodiscard]] auto ErrorCodeName(ErrorCode code) noexcept -> std::string_view;
[[nodiscard]] auto ErrorSubsystemName(ErrorSubsystem subsystem) noexcept -> std::string_view;
[[nodiscard]] auto NativeErrorDomainName(NativeErrorDomain domain) noexcept -> std::string_view;
[[nodiscard]] auto FormatError(const Error& error) -> std::string;
[[nodiscard]] auto FormatErrorSummary(const Error& error) -> std::string;
[[nodiscard]] auto FormatErrorDetail(const Error& error) -> std::string;
[[nodiscard]] auto FormatDiagnosticPath(std::string_view path) -> std::string;

} // namespace duct
