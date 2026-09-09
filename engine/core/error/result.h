#pragma once

#include "assert.h"
#include "error.h"

#include <concepts>
#include <functional>
#include <source_location>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>

namespace duct {

template <typename Value> class Result;

namespace detail {

template <typename T> inline constexpr bool kIsResult = false;
template <typename T> inline constexpr bool kIsResult<Result<T>> = true;

class ErrorPropagation {
  public:
    explicit ErrorPropagation(Error error) : error_(std::move(error)) {}

    template <typename Value> operator Result<Value>() &&;

  private:
    Error error_;
};

} // namespace detail

[[nodiscard]] inline auto
PropagateError(Error&& error, std::source_location location = std::source_location::current())
    -> detail::ErrorPropagation {
    return detail::ErrorPropagation(std::move(error).WithContext({}, location));
}

auto PropagateError(const Error& error,
                    std::source_location location = std::source_location::current())
    -> detail::ErrorPropagation = delete;

[[nodiscard]] inline auto
PropagateError(Error&& error, std::string context,
               std::source_location location = std::source_location::current())
    -> detail::ErrorPropagation {
    return detail::ErrorPropagation(std::move(error).WithContext(std::move(context), location));
}

auto PropagateError(const Error& error, std::string context,
                    std::source_location location = std::source_location::current())
    -> detail::ErrorPropagation = delete;

template <typename Value> class [[nodiscard]] Result {
    static_assert(!std::is_same_v<std::remove_cv_t<Value>, Error>,
                  "Result<Error> is ambiguous; return Error through Result<T>::Err");

    struct ConsumedResultState {};

  public:
    using ValueType = Value;

    static auto Ok(Value value) -> Result {
        return Result(std::in_place_index<0>, std::move(value));
    }

    static auto Err(Error&& error) -> Result {
        return Result(std::in_place_index<1>, std::move(error));
    }

    static auto Err(const Error& error) -> Result = delete;

    static auto Err(ErrorCode code, std::string message, ErrorSubsystem subsystem,
                    std::source_location origin = std::source_location::current()) -> Result {
        return Err(Error(code, std::move(message), subsystem, std::nullopt, origin));
    }

    [[nodiscard]] auto IsOk() const noexcept -> bool {
        EnsureValid();
        return std::holds_alternative<Value>(storage_);
    }
    [[nodiscard]] auto IsErr() const noexcept -> bool {
        EnsureValid();
        return std::holds_alternative<Error>(storage_);
    }
    explicit operator bool() const noexcept { return IsOk(); }

    [[nodiscard]] auto
    Unwrap(std::source_location location = std::source_location::current()) & -> Value& {
        if (IsErr()) {
            Fatal("Result", std::get<Error>(storage_), location);
        }
        return std::get<Value>(storage_);
    }

    [[nodiscard]] auto
    Unwrap(std::source_location location = std::source_location::current()) const& -> const Value& {
        if (IsErr()) {
            Fatal("Result", std::get<Error>(storage_), location);
        }
        return std::get<Value>(storage_);
    }

    [[nodiscard]] auto
    Unwrap(std::source_location location = std::source_location::current()) && -> Value&& {
        if (IsErr()) {
            Fatal("Result", std::get<Error>(storage_), location);
        }
        return std::move(std::get<Value>(storage_));
    }

    [[nodiscard]] auto
    GetError(std::source_location location = std::source_location::current()) const
        -> const Error& {
        if (IsOk()) {
            Fatal("Result", "Error access called on Ok result", location);
        }
        return std::get<Error>(storage_);
    }

    [[nodiscard]] auto
    TakeError(std::source_location location = std::source_location::current()) && -> Error {
        if (IsOk()) {
            Fatal("Result", "TakeError called on Ok result", location);
        }
        Error error = std::move(std::get<Error>(storage_));
        storage_.template emplace<ConsumedResultState>();
        return error;
    }

    // Composition transfers ownership; named results require an explicit std::move.
    template <typename F>
        requires std::invocable<F, Value&&>
    [[nodiscard]] auto Map(F&& transform) && {
        using Mapped = std::remove_cv_t<std::invoke_result_t<F, Value&&>>;
        static_assert(!std::is_reference_v<Mapped>,
                      "Map must return an owned value; use std::reference_wrapper for borrowing");
        if (IsErr()) {
            return Result<Mapped>::Err(std::move(*this).TakeError());
        }
        auto value = TakeValue();
        if constexpr (std::is_void_v<Mapped>) {
            std::invoke(std::forward<F>(transform), std::move(value));
            return Result<Mapped>::Ok();
        } else {
            return Result<Mapped>::Ok(std::invoke(std::forward<F>(transform), std::move(value)));
        }
    }

    template <typename F>
        requires std::invocable<F, Value&&> && detail::kIsResult<std::invoke_result_t<F, Value&&>>
    [[nodiscard]] auto AndThen(F&& next) && -> std::invoke_result_t<F, Value&&> {
        using Next = std::invoke_result_t<F, Value&&>;
        if (IsErr()) {
            return Next::Err(std::move(*this).TakeError());
        }
        auto value = TakeValue();
        return std::invoke(std::forward<F>(next), std::move(value));
    }

    // The caller must allow this default for every possible error from the operation.
    [[nodiscard]] auto UnwrapOr(Value fallback) && -> Value {
        if (IsErr()) {
            storage_.template emplace<ConsumedResultState>();
            return fallback;
        }
        return TakeValue();
    }

  private:
    auto TakeValue() -> Value {
        Value value = std::move(*this).Unwrap();
        storage_.template emplace<ConsumedResultState>();
        return value;
    }

    template <std::size_t Index, typename Alternative>
    explicit Result(std::in_place_index_t<Index> index, Alternative&& alternative)
        : storage_(index, std::forward<Alternative>(alternative)) {}

    void EnsureValid() const noexcept {
        if (storage_.valueless_by_exception()) {
            Fatal("Result", "Result storage is valueless by exception");
        }
        if (std::holds_alternative<ConsumedResultState>(storage_)) {
            Fatal("Result", "Result has already been consumed");
        }
    }

    std::variant<Value, Error, ConsumedResultState> storage_;
};

template <> class [[nodiscard]] Result<void> {
    struct ConsumedResultState {};

  public:
    using ValueType = void;

    static auto Ok() -> Result { return Result(std::in_place_index<0>); }

    static auto Err(Error&& error) -> Result {
        return Result(std::in_place_index<1>, std::move(error));
    }

    static auto Err(const Error& error) -> Result = delete;

    static auto Err(ErrorCode code, std::string message, ErrorSubsystem subsystem,
                    std::source_location origin = std::source_location::current()) -> Result {
        return Err(Error(code, std::move(message), subsystem, std::nullopt, origin));
    }

    [[nodiscard]] auto IsOk() const noexcept -> bool {
        EnsureValid();
        return std::holds_alternative<std::monostate>(storage_);
    }
    [[nodiscard]] auto IsErr() const noexcept -> bool {
        EnsureValid();
        return std::holds_alternative<Error>(storage_);
    }
    explicit operator bool() const noexcept { return IsOk(); }

    void Unwrap(std::source_location location = std::source_location::current()) const {
        if (IsErr()) {
            Fatal("Result", std::get<Error>(storage_), location);
        }
    }

    [[nodiscard]] auto
    GetError(std::source_location location = std::source_location::current()) const
        -> const Error& {
        if (IsOk()) {
            Fatal("Result", "Error access called on Ok result", location);
        }
        return std::get<Error>(storage_);
    }

    [[nodiscard]] auto
    TakeError(std::source_location location = std::source_location::current()) && -> Error {
        if (IsOk()) {
            Fatal("Result", "TakeError called on Ok result", location);
        }
        Error error = std::move(std::get<Error>(storage_));
        storage_.emplace<ConsumedResultState>();
        return error;
    }

    template <typename F>
        requires std::invocable<F>
    [[nodiscard]] auto Map(F&& transform) && {
        using Mapped = std::remove_cv_t<std::invoke_result_t<F>>;
        static_assert(!std::is_reference_v<Mapped>,
                      "Map must return an owned value; use std::reference_wrapper for borrowing");
        if (IsErr()) {
            return Result<Mapped>::Err(std::move(*this).TakeError());
        }
        storage_.emplace<ConsumedResultState>();
        if constexpr (std::is_void_v<Mapped>) {
            std::invoke(std::forward<F>(transform));
            return Result<Mapped>::Ok();
        } else {
            return Result<Mapped>::Ok(std::invoke(std::forward<F>(transform)));
        }
    }

    template <typename F>
        requires std::invocable<F> && detail::kIsResult<std::invoke_result_t<F>>
    [[nodiscard]] auto AndThen(F&& next) && -> std::invoke_result_t<F> {
        using Next = std::invoke_result_t<F>;
        if (IsErr()) {
            return Next::Err(std::move(*this).TakeError());
        }
        storage_.emplace<ConsumedResultState>();
        return std::invoke(std::forward<F>(next));
    }

  private:
    explicit Result(std::in_place_index_t<0>) : storage_(std::in_place_index<0>) {}
    explicit Result(std::in_place_index_t<1>, Error error)
        : storage_(std::in_place_index<1>, std::move(error)) {}

    void EnsureValid() const noexcept {
        if (storage_.valueless_by_exception()) {
            Fatal("Result", "Result storage is valueless by exception");
        }
        if (std::holds_alternative<ConsumedResultState>(storage_)) {
            Fatal("Result", "Result has already been consumed");
        }
    }

    std::variant<std::monostate, Error, ConsumedResultState> storage_;
};

namespace detail {

template <typename Value> ErrorPropagation::operator Result<Value>() && {
    return Result<Value>::Err(std::move(error_));
}

} // namespace detail

} // namespace duct
