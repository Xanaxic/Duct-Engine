#include "engine/core/error/result.h"
#include "engine/core/error/result_macros.h"

namespace {

auto CountedValue(int& callCount, int value) -> duct::Result<int> {
    ++callCount;
    return duct::Result<int>::Ok(value);
}

auto DeclarationInBracedControlFlow(bool selectValue, int& callCount) -> duct::Result<int> {
    if (selectValue) {
        DUCT_TRY_ASSIGN(auto value, CountedValue(callCount, 41));
        return duct::Result<int>::Ok(value + 1);
    } else {
        return duct::Result<int>::Ok(0);
    }
}

auto AssignmentAndConsecutiveExpansions(int& callCount) -> duct::Result<int> {
    int first = 0;
    DUCT_TRY_ASSIGN(first, CountedValue(callCount, 20));
    DUCT_TRY_ASSIGN(auto second, CountedValue(callCount, 22));
    return duct::Result<int>::Ok(first + second);
}

} // namespace

int main() {
    int callCount = 0;
    auto declared = DeclarationInBracedControlFlow(true, callCount);
    if (declared.IsErr() || declared.Unwrap() != 42 || callCount != 1) {
        return 1;
    }

    auto assigned = AssignmentAndConsecutiveExpansions(callCount);
    if (assigned.IsErr() || assigned.Unwrap() != 42 || callCount != 3) {
        return 2;
    }
    return 0;
}
