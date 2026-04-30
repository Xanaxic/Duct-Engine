#pragma once

#include "assert.h"
#include "error_code.h"

#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace duct {

struct ErrorInfo {
    ErrorCode code = ErrorCode::Unknown;
    std::string message;
};

template <typename Value> class [[nodiscard]] Result {
  public:
    static Result Ok(Value value) { return Result(std::in_place, std::move(value)); }

    static Result Err(ErrorCode code, std::string message) {
        return Result(ErrorInfo{code, std::move(message)});
    }

    [[nodiscard]] bool IsOk() const noexcept { return value_.has_value(); }
    [[nodiscard]] bool IsErr() const noexcept { return !IsOk(); }
    explicit operator bool() const noexcept { return IsOk(); }

    [[nodiscard]] Value& Unwrap() & {
        if (IsErr()) {
            Fatal("Result", error_.message);
        }
        return *value_;
    }

    [[nodiscard]] const Value& Unwrap() const& {
        if (IsErr()) {
            Fatal("Result", error_.message);
        }
        return *value_;
    }

    [[nodiscard]] Value&& Unwrap() && {
        if (IsErr()) {
            Fatal("Result", error_.message);
        }
        return std::move(*value_);
    }

    [[nodiscard]] Value UnwrapOr(Value defaultValue) const& {
        if (IsOk()) {
            return *value_;
        }
        return defaultValue;
    }

    [[nodiscard]] Value UnwrapOr(Value defaultValue) && {
        if (IsOk()) {
            return std::move(*value_);
        }
        return defaultValue;
    }

    template <typename FallbackFn> [[nodiscard]] Value UnwrapOrElse(FallbackFn&& fallback) const& {
        if (IsOk()) {
            return *value_;
        }
        return std::invoke(std::forward<FallbackFn>(fallback));
    }

    template <typename FallbackFn> [[nodiscard]] Value UnwrapOrElse(FallbackFn&& fallback) && {
        if (IsOk()) {
            return std::move(*value_);
        }
        return std::invoke(std::forward<FallbackFn>(fallback));
    }

    [[nodiscard]] ErrorCode GetError() const {
        if (IsOk()) {
            Fatal("Result", "GetError called on Ok result");
        }
        return error_.code;
    }

    [[nodiscard]] std::string_view GetMessage() const {
        if (IsOk()) {
            Fatal("Result", "GetMessage called on Ok result");
        }
        return error_.message;
    }

  private:
    explicit Result(std::in_place_t, Value value) : value_(std::move(value)) {}
    explicit Result(ErrorInfo error) : error_(std::move(error)) {}

    std::optional<Value> value_;
    ErrorInfo error_;
};

template <> class [[nodiscard]] Result<void> {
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

    [[nodiscard]] ErrorCode GetError() const {
        if (!hasError_) {
            Fatal("Result", "GetError called on Ok result");
        }
        return error_.code;
    }

    [[nodiscard]] std::string_view GetMessage() const {
        if (!hasError_) {
            Fatal("Result", "GetMessage called on Ok result");
        }
        return error_.message;
    }

  private:
    Result() = default;
    explicit Result(ErrorInfo error) : hasError_(true), error_(std::move(error)) {}

    bool hasError_ = false;
    ErrorInfo error_;
};

} // namespace duct
