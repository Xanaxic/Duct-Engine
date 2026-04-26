#include "engine/core/error/result.h"

#include <cassert>
#include <string_view>

int main() {
    auto okResult = duct::Result<int>::Ok(42);
    assert(okResult.IsOk());
    assert(!okResult.IsErr());
    assert(okResult.Unwrap() == 42);
    assert(okResult.UnwrapOr(7) == 42);

    bool okFallbackCalled = false;
    const int okFallbackValue = okResult.UnwrapOrElse([&okFallbackCalled]() {
        okFallbackCalled = true;
        return 9;
    });
    assert(okFallbackValue == 42);
    assert(!okFallbackCalled);

    auto errorResult =
        duct::Result<int>::Err(duct::ErrorCode::OutOfMemory, "out of memory");
    assert(errorResult.IsErr());
    assert(!errorResult.IsOk());
    assert(errorResult.GetError() == duct::ErrorCode::OutOfMemory);
    assert(errorResult.GetMessage() == std::string_view("out of memory"));
    assert(errorResult.UnwrapOr(5) == 5);

    bool errorFallbackCalled = false;
    const int errorFallbackValue = errorResult.UnwrapOrElse([&errorFallbackCalled]() {
        errorFallbackCalled = true;
        return 11;
    });
    assert(errorFallbackValue == 11);
    assert(errorFallbackCalled);

    auto okVoid = duct::Result<void>::Ok();
    assert(okVoid.IsOk());
    okVoid.Unwrap();

    auto errorVoid = duct::Result<void>::Err(duct::ErrorCode::FileNotFound, "missing");
    assert(errorVoid.IsErr());
    assert(errorVoid.GetError() == duct::ErrorCode::FileNotFound);
    assert(errorVoid.GetMessage() == std::string_view("missing"));

    return 0;
}
