#include "engine/resource/resource_handle.h"
#include "engine/resource/resource_base.h"
#include "engine/resource/resource_traits.h"

#include <cassert>
#include <utility>

// --- ResourceHandle tests ---

static void TestResourceHandleNull() {
    duct::resource::ResourceHandle<int> h;
    assert(h.IsNull());
    assert(h.index == 0);
    assert(h.generation == 0);
}

static void TestResourceHandleNullStatic() {
    auto h = duct::resource::ResourceHandle<int>::Null();
    assert(h.IsNull());
    assert(h.index == 0);
    assert(h.generation == 0);
}

static void TestResourceHandleEquality() {
    duct::resource::ResourceHandle<int> a{1, 2};
    duct::resource::ResourceHandle<int> b{1, 2};
    duct::resource::ResourceHandle<int> c{1, 3};
    duct::resource::ResourceHandle<int> d{2, 2};

    assert(a == b);
    assert(a != c);
    assert(a != d);
    assert(!(a != b));
}

static void TestResourceHandleTypeSafety() {
    duct::resource::ResourceHandle<int> hi{1, 1};
    duct::resource::ResourceHandle<float> hf{1, 1};

    assert(hi.index == hf.index);
    assert(hi.generation == hf.generation);
    (void)hi;
    (void)hf;
}

static void TestResourceHandleHash() {
    duct::resource::ResourceHandle<int> a{1, 2};
    duct::resource::ResourceHandle<int> b{1, 3};
    duct::resource::ResourceHandle<int> c{2, 2};
    duct::resource::ResourceHandle<int> d{3, 5};

    duct::resource::ResourceHandle<int>::Hash hasher;
    assert(hasher(a) != hasher(b));
    assert(hasher(a) != hasher(c));
    assert(hasher(b) != hasher(c));
    assert(hasher(c) != hasher(d));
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

static void TestResourceBaseTypeHash() {
    TestResource r;
    assert(r.GetTypeHash() ==
           duct::resource::ResourceTraits<TestResource>::GetTypeHash());
    assert(r.GetTypeHash() ==
           duct::resource::ResourceTypeHash("test.resource.TestResource"));
    assert(r.GetTypeHash() !=
           duct::resource::ResourceTypeHash("test.resource.OtherType"));
}

static void TestResourceBaseDefaultState() {
    TestResource r;
    assert(r.GetState() == duct::resource::ResourceState::NotLoaded);
    assert(r.GetRefCount() == 0);
    assert(!r.IsReady());
}

static void TestResourceBaseMoveConstruction() {
    TestResource original(42);
    assert(original.value == 42);

    TestResource moved(std::move(original));
    assert(moved.GetTypeHash() ==
           duct::resource::ResourceTraits<TestResource>::GetTypeHash());
    assert(moved.GetState() == duct::resource::ResourceState::NotLoaded);
    assert(moved.GetRefCount() == 0);
    assert(!moved.IsReady());
    assert(moved.value == 42);
}

static void TestResourceBaseNoCopy() {
    TestResource r;
    (void)r;
}

// --- ResourceTraits tests ---

static void TestResourceTraitsTypeHash() {
    auto hash1 = duct::resource::ResourceTraits<TestResource>::GetTypeHash();
    auto hash2 = duct::resource::ResourceTraits<TestResource>::GetTypeHash();
    assert(hash1 == hash2);
    assert(hash1 != 0);
}

static void TestResourceTraitsTypeName() {
    auto name = duct::resource::ResourceTraits<TestResource>::GetTypeName();
    assert(name == "test.resource.TestResource");
}

static void TestResourceTypeHashConsistency() {
    auto fromTraits = duct::resource::ResourceTraits<TestResource>::GetTypeHash();
    auto fromFn = duct::resource::ResourceTypeHash("test.resource.TestResource");
    assert(fromTraits == fromFn);
}

int main() {
    TestResourceHandleNull();
    TestResourceHandleNullStatic();
    TestResourceHandleEquality();
    TestResourceHandleTypeSafety();
    TestResourceHandleHash();

    TestResourceBaseTypeHash();
    TestResourceBaseDefaultState();
    TestResourceBaseMoveConstruction();
    TestResourceBaseNoCopy();

    TestResourceTraitsTypeHash();
    TestResourceTraitsTypeName();
    TestResourceTypeHashConsistency();

    return 0;
}
