#include "engine/ecs/component_traits.h"

#include <cassert>
#include <string>

using namespace duct::ecs;

// POD component
struct PodComponent {
    float x = 0.0f;
    float y = 0.0f;
    int id = 0;
};

// Component with non-trivial destructor
struct NonTrivialComponent {
    std::string name{};
    int value = 0;
};

// Test 1: POD types have correct default traits
static void TestPodTraits() {
    using T = ComponentTraits<PodComponent>;
    assert(!T::IsZeroable);
    assert(T::IsTrivial);
    assert(T::IsBlittable);
    assert(!T::HasDestructor);
    assert(!T::IsTag);
}

// Test 2: Non-trivial types detect HasDestructor
static void TestNonTrivialTraits() {
    using T = ComponentTraits<NonTrivialComponent>;
    assert(!T::IsZeroable);
    assert(!T::IsTrivial); // std::string is not trivially copyable
    assert(!T::IsBlittable);
    assert(T::HasDestructor);
    assert(!T::IsTag);
}

// Test 3: Int types have correct traits
static void TestIntTraits() {
    using T = ComponentTraits<int>;
    assert(!T::IsZeroable);
    assert(T::IsTrivial);
    assert(T::IsBlittable);
    assert(!T::HasDestructor);
    assert(!T::IsTag);
}

// Test 4: Float types have correct traits
static void TestFloatTraits() {
    using T = ComponentTraits<float>;
    assert(!T::IsZeroable);
    assert(T::IsTrivial);
    assert(T::IsBlittable);
    assert(!T::HasDestructor);
    assert(!T::IsTag);
}

// Test 5: Array types
static void TestArrayTraits() {
    using T = ComponentTraits<float[4]>;
    assert(!T::IsZeroable);
    // float[4] is trivially copyable in C++20
    assert(T::IsTrivial);
    assert(T::IsBlittable);
    assert(!T::HasDestructor);
    assert(!T::IsTag);
}

int main() {
    TestPodTraits();
    TestNonTrivialTraits();
    TestIntTraits();
    TestFloatTraits();
    TestArrayTraits();

    return 0;
}
