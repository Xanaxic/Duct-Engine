#pragma once

#include "result.h"

#include <source_location>
#include <type_traits>
#include <utility>

#define DUCT_INTERNAL_RESULT_CONCAT_INNER(left, right) left##right
#define DUCT_INTERNAL_RESULT_CONCAT(left, right) DUCT_INTERNAL_RESULT_CONCAT_INNER(left, right)

#define DUCT_INTERNAL_TRY_IMPL(expression, id, ...)                                                \
    do {                                                                                           \
        auto DUCT_INTERNAL_RESULT_CONCAT(_ductTryResult_, id) = (expression);                      \
        using DUCT_INTERNAL_RESULT_CONCAT(_DuctTryResultType_, id) =                               \
            std::remove_cvref_t<decltype(DUCT_INTERNAL_RESULT_CONCAT(_ductTryResult_, id))>;       \
        static_assert(std::is_void_v<typename DUCT_INTERNAL_RESULT_CONCAT(_DuctTryResultType_,     \
                                                                          id)::ValueType>,         \
                      "DUCT_TRY only accepts Result<void>; use DUCT_TRY_ASSIGN for values");       \
        if (DUCT_INTERNAL_RESULT_CONCAT(_ductTryResult_, id).IsErr()) {                            \
            return ::duct::PropagateError(                                                         \
                std::move(DUCT_INTERNAL_RESULT_CONCAT(_ductTryResult_, id)).TakeError(),           \
                __VA_OPT__(__VA_ARGS__, ) std::source_location::current());                        \
        }                                                                                          \
    } while (false)

// Optional context is evaluated only on failure, at the propagation call site.
#define DUCT_TRY(expression, ...)                                                                  \
    DUCT_INTERNAL_TRY_IMPL(expression, __COUNTER__ __VA_OPT__(, ) __VA_ARGS__)

// This macro intentionally expands in the caller's scope so `lhs` may be a declaration such as
// `auto value`. It must be used as a standalone statement inside a braced scope.
#define DUCT_INTERNAL_TRY_ASSIGN_IMPL(lhs, expression, id, ...)                                    \
    auto DUCT_INTERNAL_RESULT_CONCAT(_ductTryAssignResult_, id) = (expression);                    \
    if (DUCT_INTERNAL_RESULT_CONCAT(_ductTryAssignResult_, id).IsErr()) {                          \
        return ::duct::PropagateError(                                                             \
            std::move(DUCT_INTERNAL_RESULT_CONCAT(_ductTryAssignResult_, id)).TakeError(),         \
            __VA_OPT__(__VA_ARGS__, ) std::source_location::current());                            \
    }                                                                                              \
    lhs = std::move(DUCT_INTERNAL_RESULT_CONCAT(_ductTryAssignResult_, id)).Unwrap()

#define DUCT_TRY_ASSIGN(lhs, expression, ...)                                                      \
    DUCT_INTERNAL_TRY_ASSIGN_IMPL(lhs, expression, __COUNTER__ __VA_OPT__(, ) __VA_ARGS__)
