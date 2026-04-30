#include "engine/core/reflection/type_registry.h"
#include "engine/core/error/result.h"

#include <cassert>
#include <cstddef>
#include <cstdint>
#include <string>

using namespace duct::core;

// Helper: create a valid ComponentTypeDesc with sensible defaults
static ComponentTypeDesc MakeValidDesc(
    std::uint64_t hash, const std::string& name,
    std::size_t size = 64, std::size_t alignment = 8) {
    return ComponentTypeDesc{
        .typeHash = hash,
        .typeName = name,
        .size = size,
        .alignment = alignment,
        .properties = {},
    };
}

// Test 1: Register a component type and retrieve by hash
static void TestRegisterAndRetrieveByHash() {
    TypeRegistry reg;
    auto desc = MakeValidDesc(1001, "TestComponent");
    auto result = reg.RegisterComponent(std::move(desc));
    assert(result.IsOk());

    auto found = reg.GetComponentType(static_cast<std::uint64_t>(1001));
    assert(found.IsOk());
    const auto& type = found.Unwrap().get();
    assert(type.typeHash == 1001);
    assert(type.typeName == "TestComponent");
    assert(type.size == 64);
    assert(type.alignment == 8);
}

// Test 2: Register a component type and retrieve by name
static void TestRegisterAndRetrieveByName() {
    TypeRegistry reg;
    auto desc = MakeValidDesc(2001, "NamedComponent");
    auto result = reg.RegisterComponent(std::move(desc));
    assert(result.IsOk());

    auto found = reg.GetComponentType(std::string_view("NamedComponent"));
    assert(found.IsOk());
    const auto& type = found.Unwrap().get();
    assert(type.typeHash == 2001);
    assert(type.typeName == "NamedComponent");
}

// Test 3: Duplicate typeHash returns Err with ErrorCode::AlreadyExists
static void TestDuplicateTypeHash() {
    TypeRegistry reg;
    auto desc1 = MakeValidDesc(3001, "ComponentA");
    auto desc2 = MakeValidDesc(3001, "ComponentB"); // same hash, different name
    assert(reg.RegisterComponent(std::move(desc1)).IsOk());

    auto result = reg.RegisterComponent(std::move(desc2));
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::AlreadyExists);
}

// Test 4: Duplicate typeName returns Err with ErrorCode::AlreadyExists
static void TestDuplicateTypeName() {
    TypeRegistry reg;
    auto desc1 = MakeValidDesc(4001, "SameName");
    auto desc2 = MakeValidDesc(4002, "SameName"); // different hash, same name
    assert(reg.RegisterComponent(std::move(desc1)).IsOk());

    auto result = reg.RegisterComponent(std::move(desc2));
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::AlreadyExists);
}

// Test 5: Empty typeName returns Err
static void TestEmptyTypeName() {
    TypeRegistry reg;
    auto desc = MakeValidDesc(5001, "");
    auto result = reg.RegisterComponent(std::move(desc));
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

// Test 6: size == 0 returns Err
static void TestZeroSize() {
    TypeRegistry reg;
    auto desc = MakeValidDesc(6001, "ZeroSizeComponent", 0, 8);
    auto result = reg.RegisterComponent(std::move(desc));
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

// Test 7: alignment == 0 returns Err
static void TestZeroAlignment() {
    TypeRegistry reg;
    auto desc = MakeValidDesc(7001, "ZeroAlignComponent", 64, 0);
    auto result = reg.RegisterComponent(std::move(desc));
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

// Test 8: typeHash == 0 returns Err
static void TestZeroTypeHash() {
    TypeRegistry reg;
    auto desc = MakeValidDesc(0, "ZeroHashComponent");
    auto result = reg.RegisterComponent(std::move(desc));
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

// Test 9: Registration with valid PropertyInfo works
static void TestRegisterWithProperties() {
    TypeRegistry reg;
    ComponentTypeDesc desc;
    desc.typeHash = 9001;
    desc.typeName = "PropComponent";
    desc.size = 128;
    desc.alignment = 16;
    desc.properties.push_back(PropertyInfo{
        .name = "position",
        .offset = 0,
        .size = 12,
        .typeHash = 9991,
    });
    desc.properties.push_back(PropertyInfo{
        .name = "rotation",
        .offset = 16,
        .size = 16,
        .typeHash = 9992,
    });

    auto result = reg.RegisterComponent(std::move(desc));
    assert(result.IsOk());

    auto found = reg.GetComponentType(static_cast<std::uint64_t>(9001));
    assert(found.IsOk());
    const auto& type = found.Unwrap().get();
    assert(type.properties.size() == 2);
    assert(type.properties[0].name == "position");
    assert(type.properties[0].offset == 0);
    assert(type.properties[0].size == 12);
    assert(type.properties[0].typeHash == 9991);
    assert(type.properties[1].name == "rotation");
    assert(type.properties[1].offset == 16);
    assert(type.properties[1].size == 16);
    assert(type.properties[1].typeHash == 9992);
}

// Test 10: Clear() removes all registered types
static void TestClear() {
    TypeRegistry reg;
    assert(reg.RegisterComponent(MakeValidDesc(10001, "A")).IsOk());
    assert(reg.RegisterComponent(MakeValidDesc(10002, "B")).IsOk());
    assert(reg.GetCount() == 2);

    reg.Clear();

    assert(reg.GetCount() == 0);
    assert(reg.GetComponentType(static_cast<std::uint64_t>(10001)).IsErr());
    assert(reg.GetComponentType(std::string_view("A")).IsErr());
    assert(reg.GetComponentType(static_cast<std::uint64_t>(10002)).IsErr());
    assert(reg.GetComponentType(std::string_view("B")).IsErr());
}

// Test 11: GetCount() returns correct count
static void TestGetCount() {
    TypeRegistry reg;
    assert(reg.GetCount() == 0);

    assert(reg.RegisterComponent(MakeValidDesc(11001, "C1")).IsOk());
    assert(reg.GetCount() == 1);

    assert(reg.RegisterComponent(MakeValidDesc(11002, "C2")).IsOk());
    assert(reg.GetCount() == 2);

    assert(reg.RegisterComponent(MakeValidDesc(11003, "C3")).IsOk());
    assert(reg.GetCount() == 3);
}

// Test 12: Lookup by non-existent hash returns Err
static void TestLookupNonExistentHash() {
    TypeRegistry reg;
    assert(reg.RegisterComponent(MakeValidDesc(12001, "Existing")).IsOk());

    auto found = reg.GetComponentType(static_cast<std::uint64_t>(99999));
    assert(found.IsErr());
}

// Test 13: Lookup by non-existent name returns Err
static void TestLookupNonExistentName() {
    TypeRegistry reg;
    assert(reg.RegisterComponent(MakeValidDesc(13001, "Existing")).IsOk());

    auto found = reg.GetComponentType(std::string_view("NonExistent"));
    assert(found.IsErr());
}

// Test 14: Verify TypeRegistry owns string data (register with a local string
// that goes out of scope, then lookup — should still work)
static void TestStringOwnership() {
    TypeRegistry reg;
    {
        std::string localName = "ScopedComponent";
        auto desc = MakeValidDesc(14001, localName);
        assert(reg.RegisterComponent(std::move(desc)).IsOk());
        // localName goes out of scope here
    }

    // Lookup should still work because TypeRegistry owns its strings
    auto found = reg.GetComponentType(std::string_view("ScopedComponent"));
    assert(found.IsOk());
    const auto& type = found.Unwrap().get();
    assert(type.typeName == "ScopedComponent");
    assert(type.typeHash == 14001);
}

// Test 15: PropertyInfo new fields have correct defaults
static void TestPropertyInfoDefaults() {
    PropertyInfo info;
    assert(info.name.empty());
    assert(info.offset == 0);
    assert(info.size == 0);
    assert(info.typeHash == 0);
    assert(info.type == PropertyType::Unknown);
    assert(info.hints == PropertyHints::None);
    assert(info.version == 1);
}

// Test 16: PropertyHints bitwise OR
static void TestPropertyHintsBitwiseOr() {
    auto result = PropertyHints::ReadOnly | PropertyHints::Hidden;
    auto expected = static_cast<PropertyHints>(
        static_cast<std::uint32_t>(PropertyHints::ReadOnly) |
        static_cast<std::uint32_t>(PropertyHints::Hidden));
    assert(result == expected);
}

// Test 17: PropertyHints bitwise AND
static void TestPropertyHintsBitwiseAnd() {
    auto combined = PropertyHints::ReadOnly | PropertyHints::Hidden | PropertyHints::Transient;
    auto result = combined & PropertyHints::Hidden;
    assert(result == PropertyHints::Hidden);
}

// Test 18: PropertyHints |=
static void TestPropertyHintsOrAssign() {
    PropertyHints hints = PropertyHints::None;
    hints |= PropertyHints::ReadOnly;
    assert((hints & PropertyHints::ReadOnly) == PropertyHints::ReadOnly);
    hints |= PropertyHints::Hidden;
    assert((hints & PropertyHints::Hidden) == PropertyHints::Hidden);
}

// Test 19: PropertyHints &=
static void TestPropertyHintsAndAssign() {
    PropertyHints hints = PropertyHints::ReadOnly | PropertyHints::Hidden;
    hints &= PropertyHints::ReadOnly;
    assert(hints == PropertyHints::ReadOnly);
}

// Test 20: ComponentTypeDesc schemaVersion defaults to 1
static void TestComponentTypeDescSchemaVersionDefault() {
    ComponentTypeDesc desc;
    assert(desc.schemaVersion == 1);
}

// Test 21: ForEachComponent iterates all registered types
static void TestForEachComponent() {
    TypeRegistry reg;
    assert(reg.RegisterComponent(MakeValidDesc(15001, "ForEachA")).IsOk());
    assert(reg.RegisterComponent(MakeValidDesc(15002, "ForEachB")).IsOk());
    assert(reg.RegisterComponent(MakeValidDesc(15003, "ForEachC")).IsOk());

    int count = 0;
    reg.ForEachComponent([&count](const ComponentTypeDesc& desc) {
        assert(!desc.typeName.empty());
        ++count;
    });
    assert(count == 3);
}

// Test 22: ForEachComponent on empty registry calls nothing
static void TestForEachComponentEmpty() {
    TypeRegistry reg;
    int count = 0;
    reg.ForEachComponent([&count](const ComponentTypeDesc&) { ++count; });
    assert(count == 0);
}

int main() {
    TestRegisterAndRetrieveByHash();
    TestRegisterAndRetrieveByName();
    TestDuplicateTypeHash();
    TestDuplicateTypeName();
    TestEmptyTypeName();
    TestZeroSize();
    TestZeroAlignment();
    TestZeroTypeHash();
    TestRegisterWithProperties();
    TestClear();
    TestGetCount();
    TestLookupNonExistentHash();
    TestLookupNonExistentName();
    TestStringOwnership();
    TestPropertyInfoDefaults();
    TestPropertyHintsBitwiseOr();
    TestPropertyHintsBitwiseAnd();
    TestPropertyHintsOrAssign();
    TestPropertyHintsAndAssign();
    TestComponentTypeDescSchemaVersionDefault();
    TestForEachComponent();
    TestForEachComponentEmpty();

    return 0;
}
