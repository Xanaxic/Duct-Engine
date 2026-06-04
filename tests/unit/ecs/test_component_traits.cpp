#include "engine/ecs/component_traits.h"

#include <gtest/gtest.h>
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
TEST(ComponentTraits, PodTraits) {
    using T = ComponentTraits<PodComponent>;
    ASSERT_TRUE(!T::IsZeroable);
    ASSERT_TRUE(T::IsTrivial);
    ASSERT_TRUE(T::IsBlittable);
    ASSERT_TRUE(!T::HasDestructor);
    ASSERT_TRUE(!T::IsTag);
}

// Test 2: Non-trivial types detect HasDestructor
TEST(ComponentTraits, NonTrivialTraits) {
    using T = ComponentTraits<NonTrivialComponent>;
    ASSERT_TRUE(!T::IsZeroable);
    ASSERT_TRUE(!T::IsTrivial); // std::string is not trivially copyable
    ASSERT_TRUE(!T::IsBlittable);
    ASSERT_TRUE(T::HasDestructor);
    ASSERT_TRUE(!T::IsTag);
}

// Test 3: Int types have correct traits
TEST(ComponentTraits, IntTraits) {
    using T = ComponentTraits<int>;
    ASSERT_TRUE(!T::IsZeroable);
    ASSERT_TRUE(T::IsTrivial);
    ASSERT_TRUE(T::IsBlittable);
    ASSERT_TRUE(!T::HasDestructor);
    ASSERT_TRUE(!T::IsTag);
}

// Test 4: Float types have correct traits
TEST(ComponentTraits, FloatTraits) {
    using T = ComponentTraits<float>;
    ASSERT_TRUE(!T::IsZeroable);
    ASSERT_TRUE(T::IsTrivial);
    ASSERT_TRUE(T::IsBlittable);
    ASSERT_TRUE(!T::HasDestructor);
    ASSERT_TRUE(!T::IsTag);
}

// Test 5: Array types
TEST(ComponentTraits, ArrayTraits) {
    using T = ComponentTraits<float[4]>;
    ASSERT_TRUE(!T::IsZeroable);
    // float[4] is trivially copyable in C++20
    ASSERT_TRUE(T::IsTrivial);
    ASSERT_TRUE(T::IsBlittable);
    ASSERT_TRUE(!T::HasDestructor);
    ASSERT_TRUE(!T::IsTag);
}
