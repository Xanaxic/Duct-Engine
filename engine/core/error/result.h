#pragma once

#include "assert.h"
#include "error_code.h"

#include <memory>
#include <string>
#include <utility>

namespace duct {

struct ErrorInfo {
    ErrorCode code = ErrorCode::Unknown;
    std::string message;
};

template <typename Value>
class [[nodiscard]] Result {
public:
    static Result Ok(Value value) { return Result(std::make_unique<Value>(std::move(value))); }

    static Result Err(ErrorCode code, std::string message) {
        return Result(ErrorInfo{code, std::move(message)});
    }

    [[nodiscard]] bool IsOk() const noexcept { return value_ != nullptr; }
    [[nodiscard]] bool IsErr() const noexcept { return !IsOk(); }
    explicit operator bool() const noexcept { return IsOk(); }

    Value& Unwrap() & {
        if (IsErr()) {
            Fatal("Result", error_.message);
        }
        return *value_;
    }

    const Value& Unwrap() const& {
        if (IsErr()) {
            Fatal("Result", error_.message);
        }
        return *value_;
    }

    [[nodiscard]] const ErrorInfo& GetError() const noexcept { return error_; }

private:
    explicit Result(std::unique_ptr<Value> value) : value_(std::move(value)) {}
    explicit Result(ErrorInfo error) : error_(std::move(error)) {}

    std::unique_ptr<Value> value_;
    ErrorInfo error_;
};

template <>
class [[nodiscard]] Result<void> {
public:
    static Result Ok() { return Result(); }

    static Result Err(ErrorCode code, std::string message) {
        return Result(ErrorInfo{code, std::move(message)});
    }

    [[nodiscard]] bool IsOk() const noexcept { return !hasError_; }
    [[nodiscard]] bool IsErr() const noexcept { return !IsOk(); }
    explicit operator bool() const noexcept { return IsOk(); }

    void Unwrap() const {
        if (IsErr()) {
            Fatal("Result", error_.message);
        }
    }

    [[nodiscard]] const ErrorInfo& GetError() const {
        if (!hasError_) {
            Fatal("Result", "GetError called on Ok result");
        }
        return error_;
    }

private:
    Result() = default;
    explicit Result(ErrorInfo error) : hasError_(true), error_(std::move(error)) {}

    bool hasError_ = false;
    ErrorInfo error_;
};

} // namespace duct
