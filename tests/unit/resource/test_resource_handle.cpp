#include "engine/resource/resource_base.h"
#include "engine/resource/resource_handle.h"
#include "engine/resource/resource_traits.h"

#include <gtest/gtest.h>
#include <utility>

// --- ResourceHandle tests ---

TEST(ResourceHandle, ResourceHandleNull) {
    duct::resource::ResourceHandle<int> h;
    EXPECT_TRUE(h.IsNull());
    EXPECT_TRUE(h.index == 0);
    EXPECT_TRUE(h.generation == 0);
}

TEST(ResourceHandle, ResourceHandleNullStatic) {
    auto h = duct::resource::ResourceHandle<int>::Null();
    EXPECT_TRUE(h.IsNull());
    EXPECT_TRUE(h.index == 0);
    EXPECT_TRUE(h.generation == 0);
}

TEST(ResourceHandle, ResourceHandleEquality) {
    duct::resource::ResourceHandle<int> a{1, 2};
    duct::resource::ResourceHandle<int> b{1, 2};
    duct::resource::ResourceHandle<int> c{1, 3};
    duct::resource::ResourceHandle<int> d{2, 2};

    EXPECT_TRUE(a == b);
    EXPECT_TRUE(a != c);
    EXPECT_TRUE(a != d);
    EXPECT_TRUE(!(a != b));
}

TEST(ResourceHandle, ResourceHandleTypeSafety) {
    duct::resource::ResourceHandle<int> hi{1, 1};
    duct::resource::ResourceHandle<float> hf{1, 1};

    EXPECT_TRUE(hi.index == hf.index);
    EXPECT_TRUE(hi.generation == hf.generation);
    (void)hi;
    (void)hf;
}

TEST(ResourceHandle, ResourceHandleHash) {
    duct::resource::ResourceHandle<int> a{1, 2};
    duct::resource::ResourceHandle<int> b{1, 3};
    duct::resource::ResourceHandle<int> c{2, 2};
    duct::resource::ResourceHandle<int> d{3, 5};

    duct::resource::ResourceHandle<int>::Hash hasher;
    EXPECT_TRUE(hasher(a) != hasher(b));
    EXPECT_TRUE(hasher(a) != hasher(c));
    EXPECT_TRUE(hasher(b) != hasher(c));
    EXPECT_TRUE(hasher(c) != hasher(d));
}

// --- Test resource type for ResourceTraits ---
// At file scope (not anonymous namespace) so DUCT_RESOURCE_TRAITS can specialize.

struct TestResource : public duct::resource::ResourceBase {
    TestResource()
        : duct::resource::ResourceBase(
              duct::resource::ResourceTypeHash("test.resource.TestResource")) {}
    explicit TestResource(int v)
        : duct::resource::ResourceBase(
              duct::resource::ResourceTypeHash("test.resource.TestResource")),
          value(v) {}
    int value = 0;
};

DUCT_RESOURCE_TRAITS(TestResource, "test.resource.TestResource")

auto duct::resource::ResourceTraits<TestResource>::LoadFromBytes(
    std::span<const std::byte> /*data*/) -> duct::Result<TestResource> {
    return duct::Result<TestResource>::Ok(TestResource(0));
}

// --- ResourceBase tests (public API only) ---

TEST(ResourceHandle, ResourceBaseTypeHash) {
    TestResource r;
    EXPECT_TRUE(r.GetTypeHash() == duct::resource::ResourceTraits<TestResource>::GetTypeHash());
    EXPECT_TRUE(r.GetTypeHash() == duct::resource::ResourceTypeHash("test.resource.TestResource"));
    EXPECT_TRUE(r.GetTypeHash() != duct::resource::ResourceTypeHash("test.resource.OtherType"));
}

TEST(ResourceHandle, ResourceBaseDefaultState) {
    TestResource r;
    EXPECT_TRUE(r.GetState() == duct::resource::ResourceState::NotLoaded);
    EXPECT_TRUE(r.GetRefCount() == 0);
    EXPECT_TRUE(!r.IsReady());
}

TEST(ResourceHandle, ResourceBaseMoveConstruction) {
    TestResource original(42);
    EXPECT_TRUE(original.value == 42);

    TestResource moved(std::move(original));
    EXPECT_TRUE(moved.GetTypeHash() == duct::resource::ResourceTraits<TestResource>::GetTypeHash());
    EXPECT_TRUE(moved.GetState() == duct::resource::ResourceState::NotLoaded);
    EXPECT_TRUE(moved.GetRefCount() == 0);
    EXPECT_TRUE(!moved.IsReady());
    EXPECT_TRUE(moved.value == 42);
}

TEST(ResourceHandle, ResourceBaseNoCopy) {
    TestResource r;
    (void)r;
}

// --- ResourceTraits tests ---

TEST(ResourceHandle, ResourceTraitsTypeHash) {
    auto hash1 = duct::resource::ResourceTraits<TestResource>::GetTypeHash();
    auto hash2 = duct::resource::ResourceTraits<TestResource>::GetTypeHash();
    EXPECT_TRUE(hash1 == hash2);
    EXPECT_TRUE(hash1 != 0);
}

TEST(ResourceHandle, ResourceTraitsTypeName) {
    auto name = duct::resource::ResourceTraits<TestResource>::GetTypeName();
    EXPECT_TRUE(name == "test.resource.TestResource");
}

TEST(ResourceHandle, ResourceTypeHashConsistency) {
    auto fromTraits = duct::resource::ResourceTraits<TestResource>::GetTypeHash();
    auto fromFn = duct::resource::ResourceTypeHash("test.resource.TestResource");
    EXPECT_TRUE(fromTraits == fromFn);
}
