#include "engine/core/error/result.h"
#include "engine/core/hash/stable_type_hash.h"
#include "engine/core/reflection/type_registry.h"

#include <cstddef>
#include <cstdint>
#include <gtest/gtest.h>
#include <limits>
#include <string>
#include <string_view>
#include <utility>

using namespace duct::core;

// Helper: create a valid ComponentTypeDesc with sensible defaults
static ComponentTypeDesc MakeValidDesc(std::uint64_t hash, const std::string& name,
                                       std::size_t size = 64, std::size_t alignment = 8) {
    return ComponentTypeDesc{
        .typeHash = hash,
        .typeName = name,
        .size = size,
        .alignment = alignment,
        .properties = {},
    };
}

static auto NoopPropertyGetter(const void*, void*) -> duct::Result<void> {
    return duct::Result<void>::Ok();
}

static auto NoopPropertySetter(void*, const void*) -> duct::Result<void> {
    return duct::Result<void>::Ok();
}

// Test 1: Register a component type and retrieve by hash
TEST(TypeRegistry, ArrayPropertyRequiresElementType) {
    TypeRegistry reg;
    auto desc = MakeValidDesc(9201, "ArrayRequiresElement", 64, 8);
    desc.properties.push_back(PropertyInfo{
        .name = "items",
        .offset = 0,
        .size = 32,
        .type = PropertyType::Array,
        .elementType = PropertyType::Unknown,
        .access =
            PropertyAccessor{
                .kind = PropertyAccessKind::Callback,
                .getter = &NoopPropertyGetter,
                .setter = &NoopPropertySetter,
            },
    });
    auto result = reg.RegisterComponent(std::move(desc));
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(TypeRegistry, NonArrayPropertyRejectsElementType) {
    TypeRegistry reg;
    auto desc = MakeValidDesc(9202, "NonArrayRejectsElement", 64, 8);
    desc.properties.push_back(PropertyInfo{
        .name = "value",
        .offset = 0,
        .size = sizeof(std::int32_t),
        .type = PropertyType::Int32,
        .elementType = PropertyType::AssetId,
        .access =
            PropertyAccessor{
                .kind = PropertyAccessKind::OffsetTrivialCopy,
            },
    });
    auto result = reg.RegisterComponent(std::move(desc));
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(TypeRegistry, RegisterAndRetrieveByHash) {
    TypeRegistry reg;
    auto desc = MakeValidDesc(1001, "TestComponent");
    auto result = reg.RegisterComponent(std::move(desc));
    EXPECT_TRUE(result.IsOk());
    auto found = reg.GetComponentType(static_cast<std::uint64_t>(1001));
    ASSERT_TRUE(found.IsOk());
    const auto& type = found.Unwrap().get();
    EXPECT_TRUE(type.typeHash == 1001);
    EXPECT_TRUE(type.typeName == "TestComponent");
    EXPECT_TRUE(type.size == 64);
    EXPECT_TRUE(type.alignment == 8);
}

// Test 2: Register a component type and retrieve by name
TEST(TypeRegistry, RegisterAndRetrieveByName) {
    TypeRegistry reg;
    auto desc = MakeValidDesc(2001, "NamedComponent");
    auto result = reg.RegisterComponent(std::move(desc));
    EXPECT_TRUE(result.IsOk());
    auto found = reg.GetComponentType(std::string_view("NamedComponent"));
    ASSERT_TRUE(found.IsOk());
    const auto& type = found.Unwrap().get();
    EXPECT_TRUE(type.typeHash == 2001);
    EXPECT_TRUE(type.typeName == "NamedComponent");
}

// Test 3: Duplicate typeHash returns Err with ErrorCode::AlreadyExists
TEST(TypeRegistry, DuplicateTypeHash) {
    TypeRegistry reg;
    auto desc1 = MakeValidDesc(3001, "ComponentA");
    auto desc2 = MakeValidDesc(3001, "ComponentB"); // same hash, different name
    EXPECT_TRUE(reg.RegisterComponent(std::move(desc1)).IsOk());
    auto result = reg.RegisterComponent(std::move(desc2));
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::AlreadyExists);
}

// Test 4: Duplicate typeName returns Err with ErrorCode::AlreadyExists
TEST(TypeRegistry, DuplicateTypeName) {
    TypeRegistry reg;
    auto desc1 = MakeValidDesc(4001, "SameName");
    auto desc2 = MakeValidDesc(4002, "SameName"); // different hash, same name
    EXPECT_TRUE(reg.RegisterComponent(std::move(desc1)).IsOk());
    auto result = reg.RegisterComponent(std::move(desc2));
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::AlreadyExists);
}

// Test 5: Empty typeName returns Err
TEST(TypeRegistry, EmptyTypeName) {
    TypeRegistry reg;
    auto desc = MakeValidDesc(5001, "");
    auto result = reg.RegisterComponent(std::move(desc));
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

// Test 6: size == 0 returns Err
TEST(TypeRegistry, ZeroSize) {
    TypeRegistry reg;
    auto desc = MakeValidDesc(6001, "ZeroSizeComponent", 0, 8);
    auto result = reg.RegisterComponent(std::move(desc));
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

// Test 7: alignment == 0 returns Err
TEST(TypeRegistry, ZeroAlignment) {
    TypeRegistry reg;
    auto desc = MakeValidDesc(7001, "ZeroAlignComponent", 64, 0);
    auto result = reg.RegisterComponent(std::move(desc));
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

TEST(TypeRegistry, RejectsNonPowerOfTwoAlignment) {
    TypeRegistry reg;
    auto desc = MakeValidDesc(7002, "NonPowerOfTwoAlignment", 64, 3);
    auto result = reg.RegisterComponent(std::move(desc));
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

// Test 8: typeHash == 0 returns Err
TEST(TypeRegistry, ZeroTypeHash) {
    TypeRegistry reg;
    auto desc = MakeValidDesc(0, "ZeroHashComponent");
    auto result = reg.RegisterComponent(std::move(desc));
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

// Test 9: Registration with valid PropertyInfo works
TEST(TypeRegistry, RegisterWithProperties) {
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
    EXPECT_TRUE(result.IsOk());
    auto found = reg.GetComponentType(static_cast<std::uint64_t>(9001));
    ASSERT_TRUE(found.IsOk());
    const auto& type = found.Unwrap().get();
    EXPECT_TRUE(type.properties.size() == 2);
    EXPECT_TRUE(type.properties[0].name == "position");
    EXPECT_TRUE(type.properties[0].offset == 0);
    EXPECT_TRUE(type.properties[0].size == 12);
    EXPECT_TRUE(type.properties[0].typeHash == 9991);
    EXPECT_TRUE(type.properties[1].name == "rotation");
    EXPECT_TRUE(type.properties[1].offset == 16);
    EXPECT_TRUE(type.properties[1].size == 16);
    EXPECT_TRUE(type.properties[1].typeHash == 9992);
}

TEST(TypeRegistry, RejectsDuplicatePropertyName) {
    TypeRegistry reg;
    auto desc = MakeValidDesc(9101, "DuplicatePropertyName");
    desc.properties.push_back(PropertyInfo{
        .name = "value",
        .offset = 0,
        .size = sizeof(std::uint32_t),
    });
    desc.properties.push_back(PropertyInfo{
        .name = "value",
        .offset = sizeof(std::uint32_t),
        .size = sizeof(std::uint32_t),
    });

    auto result = reg.RegisterComponent(std::move(desc));
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::AlreadyExists);
}

TEST(TypeRegistry, RejectsEmptyPropertyName) {
    TypeRegistry reg;
    auto desc = MakeValidDesc(9102, "EmptyPropertyName");
    desc.properties.push_back(PropertyInfo{
        .name = "",
        .offset = 0,
        .size = sizeof(std::uint32_t),
    });

    auto result = reg.RegisterComponent(std::move(desc));
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

TEST(TypeRegistry, RejectsZeroPropertyVersion) {
    TypeRegistry reg;
    auto desc = MakeValidDesc(9103, "ZeroPropertyVersion");
    desc.properties.push_back(PropertyInfo{
        .name = "value",
        .offset = 0,
        .size = sizeof(std::uint32_t),
        .version = 0,
    });

    auto result = reg.RegisterComponent(std::move(desc));
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

TEST(TypeRegistry, RejectsZeroSchemaVersion) {
    TypeRegistry reg;
    auto desc = MakeValidDesc(9107, "ZeroSchemaVersion");
    desc.schemaVersion = 0;

    auto result = reg.RegisterComponent(std::move(desc));
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

TEST(TypeRegistry, RejectsSchemaVersionLowerThanPropertyVersion) {
    TypeRegistry reg;
    auto desc = MakeValidDesc(9108, "SchemaVersionLowerThanPropertyVersion");
    desc.schemaVersion = 1;
    desc.properties.push_back(PropertyInfo{
        .name = "newValue",
        .offset = 0,
        .size = sizeof(std::uint32_t),
        .version = 2,
    });

    auto result = reg.RegisterComponent(std::move(desc));
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

TEST(TypeRegistry, RejectsSchemaVersionAboveU16Max) {
    TypeRegistry reg;
    auto desc = MakeValidDesc(9109, "SchemaVersionAboveU16Max");
    desc.schemaVersion = static_cast<std::uint32_t>(std::numeric_limits<std::uint16_t>::max()) + 1U;

    auto result = reg.RegisterComponent(std::move(desc));
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

TEST(TypeRegistry, RejectsPropertyStorageOutsideComponent) {
    TypeRegistry reg;
    auto desc = MakeValidDesc(9104, "PropertyOutsideComponent", 8, 4);
    desc.properties.push_back(PropertyInfo{
        .name = "value",
        .offset = 4,
        .size = 8,
    });

    auto result = reg.RegisterComponent(std::move(desc));
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

TEST(TypeRegistry, RejectsPropertyStorageOffsetOverflow) {
    TypeRegistry reg;
    auto desc = MakeValidDesc(9105, "PropertyOffsetOverflow", 8, 4);
    desc.properties.push_back(PropertyInfo{
        .name = "value",
        .offset = static_cast<std::size_t>(-1),
        .size = 2,
    });

    auto result = reg.RegisterComponent(std::move(desc));
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

TEST(TypeRegistry, RejectsOverlappingPropertyStorage) {
    TypeRegistry reg;
    auto desc = MakeValidDesc(9106, "OverlappingProperties", 16, 4);
    desc.properties.push_back(PropertyInfo{
        .name = "first",
        .offset = 0,
        .size = 8,
        .access =
            PropertyAccessor{
                .kind = PropertyAccessKind::OffsetTrivialCopy,
            },
    });
    desc.properties.push_back(PropertyInfo{
        .name = "second",
        .offset = 4,
        .size = 8,
        .access =
            PropertyAccessor{
                .kind = PropertyAccessKind::OffsetTrivialCopy,
            },
    });

    auto result = reg.RegisterComponent(std::move(desc));
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

TEST(TypeRegistry, AllowsOverlappingCallbackLogicalRanges) {
    TypeRegistry reg;
    auto desc = MakeValidDesc(9110, "OverlappingCallbackLogicalRanges", 32, 8);
    desc.properties.push_back(PropertyInfo{
        .name = "assetView",
        .offset = 0,
        .size = sizeof(std::uint64_t) * 2U,
        .type = PropertyType::AssetId,
        .access =
            PropertyAccessor{
                .kind = PropertyAccessKind::Callback,
                .getter = &NoopPropertyGetter,
                .setter = &NoopPropertySetter,
            },
    });
    desc.properties.push_back(PropertyInfo{
        .name = "cacheInvalidatingView",
        .offset = 8,
        .size = sizeof(std::uint64_t) * 2U,
        .type = PropertyType::AssetId,
        .access =
            PropertyAccessor{
                .kind = PropertyAccessKind::Callback,
                .getter = &NoopPropertyGetter,
                .setter = &NoopPropertySetter,
            },
    });

    EXPECT_TRUE(reg.RegisterComponent(std::move(desc)).IsOk());
}

// Test 10: Clear() removes all registered types
TEST(TypeRegistry, Clear) {
    TypeRegistry reg;
    EXPECT_TRUE(reg.RegisterComponent(MakeValidDesc(10001, "A")).IsOk());
    EXPECT_TRUE(reg.RegisterComponent(MakeValidDesc(10002, "B")).IsOk());
    EXPECT_TRUE(reg.GetCount() == 2);
    reg.Clear();

    EXPECT_TRUE(reg.GetCount() == 0);
    EXPECT_TRUE(reg.GetComponentType(static_cast<std::uint64_t>(10001)).IsErr());
    EXPECT_TRUE(reg.GetComponentType(std::string_view("A")).IsErr());
    EXPECT_TRUE(reg.GetComponentType(static_cast<std::uint64_t>(10002)).IsErr());
    EXPECT_TRUE(reg.GetComponentType(std::string_view("B")).IsErr());
}

// Test 11: GetCount() returns correct count
TEST(TypeRegistry, GetCount) {
    TypeRegistry reg;
    EXPECT_TRUE(reg.GetCount() == 0);
    EXPECT_TRUE(reg.RegisterComponent(MakeValidDesc(11001, "C1")).IsOk());
    EXPECT_TRUE(reg.GetCount() == 1);
    EXPECT_TRUE(reg.RegisterComponent(MakeValidDesc(11002, "C2")).IsOk());
    EXPECT_TRUE(reg.GetCount() == 2);
    EXPECT_TRUE(reg.RegisterComponent(MakeValidDesc(11003, "C3")).IsOk());
    EXPECT_TRUE(reg.GetCount() == 3);
}

// Test 12: Lookup by non-existent hash returns Err
TEST(TypeRegistry, LookupNonExistentHash) {
    TypeRegistry reg;
    EXPECT_TRUE(reg.RegisterComponent(MakeValidDesc(12001, "Existing")).IsOk());
    auto found = reg.GetComponentType(static_cast<std::uint64_t>(99999));
    EXPECT_TRUE(found.IsErr());
}

// Test 13: Lookup by non-existent name returns Err
TEST(TypeRegistry, LookupNonExistentName) {
    TypeRegistry reg;
    EXPECT_TRUE(reg.RegisterComponent(MakeValidDesc(13001, "Existing")).IsOk());
    auto found = reg.GetComponentType(std::string_view("NonExistent"));
    EXPECT_TRUE(found.IsErr());
}

// Test 14: Verify TypeRegistry owns string data (register with a local string
// that goes out of scope, then lookup — should still work)
TEST(TypeRegistry, StringOwnership) {
    TypeRegistry reg;
    {
        std::string localName = "ScopedComponent";
        auto desc = MakeValidDesc(14001, localName);
        EXPECT_TRUE(reg.RegisterComponent(std::move(desc)).IsOk());
        // localName goes out of scope here
    }

    // Lookup should still work because TypeRegistry owns its strings
    auto found = reg.GetComponentType(std::string_view("ScopedComponent"));
    ASSERT_TRUE(found.IsOk());
    const auto& type = found.Unwrap().get();
    EXPECT_TRUE(type.typeName == "ScopedComponent");
    EXPECT_TRUE(type.typeHash == 14001);
}

// Test 15: PropertyInfo new fields have correct defaults
TEST(TypeRegistry, PropertyInfoDefaults) {
    PropertyInfo info;
    EXPECT_TRUE(info.name.empty());
    EXPECT_TRUE(info.offset == 0);
    EXPECT_TRUE(info.size == 0);
    EXPECT_TRUE(info.typeHash == 0);
    EXPECT_TRUE(info.type == PropertyType::Unknown);
    EXPECT_TRUE(info.hints == PropertyHints::None);
    EXPECT_TRUE(info.version == 1);
    EXPECT_TRUE(info.access.kind == PropertyAccessKind::None);
}

// Test 16: PropertyHints bitwise OR
TEST(TypeRegistry, PropertyHintsBitwiseOr) {
    auto result = PropertyHints::ReadOnly | PropertyHints::Hidden;
    auto expected = static_cast<PropertyHints>(static_cast<std::uint32_t>(PropertyHints::ReadOnly) |
                                               static_cast<std::uint32_t>(PropertyHints::Hidden));
    EXPECT_TRUE(result == expected);
}

// Test 17: PropertyHints bitwise AND
TEST(TypeRegistry, PropertyHintsBitwiseAnd) {
    auto combined = PropertyHints::ReadOnly | PropertyHints::Hidden | PropertyHints::Transient;
    auto result = combined & PropertyHints::Hidden;
    EXPECT_TRUE(result == PropertyHints::Hidden);
}

// Test 18: PropertyHints |=
TEST(TypeRegistry, PropertyHintsOrAssign) {
    PropertyHints hints = PropertyHints::None;
    hints |= PropertyHints::ReadOnly;
    EXPECT_TRUE((hints & PropertyHints::ReadOnly) == PropertyHints::ReadOnly);
    hints |= PropertyHints::Hidden;
    EXPECT_TRUE((hints & PropertyHints::Hidden) == PropertyHints::Hidden);
}

// Test 19: PropertyHints &=
TEST(TypeRegistry, PropertyHintsAndAssign) {
    PropertyHints hints = PropertyHints::ReadOnly | PropertyHints::Hidden;
    hints &= PropertyHints::ReadOnly;
    EXPECT_TRUE(hints == PropertyHints::ReadOnly);
}

// Test 20: ComponentTypeDesc schemaVersion defaults to 1
TEST(TypeRegistry, ComponentTypeDescSchemaVersionDefault) {
    ComponentTypeDesc desc;
    EXPECT_TRUE(desc.schemaVersion == 1);
}

// Test 21: ForEachComponent iterates all registered types
TEST(TypeRegistry, ForEachComponent) {
    TypeRegistry reg;
    EXPECT_TRUE(reg.RegisterComponent(MakeValidDesc(15001, "ForEachA")).IsOk());
    EXPECT_TRUE(reg.RegisterComponent(MakeValidDesc(15002, "ForEachB")).IsOk());
    EXPECT_TRUE(reg.RegisterComponent(MakeValidDesc(15003, "ForEachC")).IsOk());
    int count = 0;
    reg.ForEachComponent([&count](const ComponentTypeDesc& desc) {
        EXPECT_TRUE(!desc.typeName.empty());
        ++count;
    });
    EXPECT_TRUE(count == 3);
}

// Test 22: ForEachComponent on empty registry calls nothing
TEST(TypeRegistry, ForEachComponentEmpty) {
    TypeRegistry reg;
    int count = 0;
    reg.ForEachComponent([&count](const ComponentTypeDesc&) { ++count; });
    EXPECT_TRUE(count == 0);
}

TEST(TypeRegistry, StoredTypeIdentityCrossCheck) {
    TypeRegistry reg;
    const auto hash = duct::core::StableTypeHash("tests::StoredType");
    ASSERT_TRUE(reg.RegisterComponent(MakeValidDesc(hash, "tests::StoredType")).IsOk());

    EXPECT_TRUE(reg.ValidateStoredTypeIdentity(hash, "tests::StoredType").IsOk());

    auto mismatch = reg.ValidateStoredTypeIdentity(hash, "tests::RenamedType");
    ASSERT_TRUE(mismatch.IsErr());
    EXPECT_TRUE(mismatch.GetError().Code() == duct::ErrorCode::InvalidData);

    auto missing = reg.ValidateStoredTypeIdentity(duct::core::StableTypeHash("tests::Missing"),
                                                  "tests::Missing");
    ASSERT_TRUE(missing.IsErr());
    EXPECT_TRUE(missing.GetError().Code() == duct::ErrorCode::ComponentTypeNotFound);
}

TEST(TypeRegistry, RegisterEnumAndLookupValues) {
    TypeRegistry reg;
    EnumTypeDesc desc;
    desc.enumHash = duct::core::StableTypeHash("tests::RenderMode");
    desc.enumName = "tests::RenderMode";
    desc.isFlags = false;
    desc.underlyingSize = sizeof(std::int32_t);
    desc.underlyingIsSigned = true;
    desc.values = {
        EnumValueInfo{.name = "Opaque", .rawValue = 1},
        EnumValueInfo{.name = "Masked", .rawValue = 2},
    };

    ASSERT_TRUE(reg.RegisterEnum(std::move(desc)).IsOk());
    auto enumType = reg.GetEnumType("tests::RenderMode");
    ASSERT_TRUE(enumType.IsOk());
    EXPECT_TRUE(enumType.Unwrap().get().GetRawValue("Opaque").Unwrap() == 1);
    EXPECT_TRUE(enumType.Unwrap().get().GetName(2).Unwrap() == std::string_view("Masked"));
    EXPECT_TRUE(reg.GetEnumCount() == 1);
}

TEST(TypeRegistry, RegisterFlagsEnumKeepsFlagsMetadata) {
    TypeRegistry reg;
    EnumTypeDesc desc;
    desc.enumHash = duct::core::StableTypeHash("tests::DebugFlags");
    desc.enumName = "tests::DebugFlags";
    desc.isFlags = true;
    desc.underlyingSize = sizeof(std::uint32_t);
    desc.underlyingIsSigned = false;
    desc.values = {
        EnumValueInfo{.name = "Visible", .rawValue = 1},
        EnumValueInfo{.name = "Selected", .rawValue = 2},
    };

    ASSERT_TRUE(reg.RegisterEnum(std::move(desc)).IsOk());
    auto enumType = reg.GetEnumType(duct::core::StableTypeHash("tests::DebugFlags"));
    ASSERT_TRUE(enumType.IsOk());
    EXPECT_TRUE(enumType.Unwrap().get().isFlags);
}

TEST(TypeRegistry, EnumRejectsDuplicateNameAndValue) {
    TypeRegistry reg;
    EnumTypeDesc duplicateName;
    duplicateName.enumHash = duct::core::StableTypeHash("tests::DuplicateName");
    duplicateName.enumName = "tests::DuplicateName";
    duplicateName.underlyingSize = sizeof(std::int32_t);
    duplicateName.underlyingIsSigned = true;
    duplicateName.values = {
        EnumValueInfo{.name = "Same", .rawValue = 1},
        EnumValueInfo{.name = "Same", .rawValue = 2},
    };

    auto nameResult = reg.RegisterEnum(std::move(duplicateName));
    ASSERT_TRUE(nameResult.IsErr());
    EXPECT_TRUE(nameResult.GetError().Code() == duct::ErrorCode::AlreadyExists);

    EnumTypeDesc duplicateValue;
    duplicateValue.enumHash = duct::core::StableTypeHash("tests::DuplicateValue");
    duplicateValue.enumName = "tests::DuplicateValue";
    duplicateValue.underlyingSize = sizeof(std::int32_t);
    duplicateValue.underlyingIsSigned = true;
    duplicateValue.values = {
        EnumValueInfo{.name = "A", .rawValue = 4},
        EnumValueInfo{.name = "B", .rawValue = 4},
    };

    auto valueResult = reg.RegisterEnum(std::move(duplicateValue));
    ASSERT_TRUE(valueResult.IsErr());
    EXPECT_TRUE(valueResult.GetError().Code() == duct::ErrorCode::AlreadyExists);
}

TEST(TypeRegistry, RegisterEnumSupportsUnsigned64HighBitRawValue) {
    TypeRegistry reg;
    EnumTypeDesc desc;
    desc.enumHash = duct::core::StableTypeHash("tests::HighBitFlags");
    desc.enumName = "tests::HighBitFlags";
    desc.isFlags = true;
    desc.underlyingSize = sizeof(std::uint64_t);
    desc.underlyingIsSigned = false;
    desc.values = {
        EnumValueInfo{.name = "Low", .rawValue = 1},
        EnumValueInfo{.name = "High", .rawValue = std::uint64_t{1} << 63U},
    };

    ASSERT_TRUE(reg.RegisterEnum(std::move(desc)).IsOk());
    auto enumType = reg.GetEnumType("tests::HighBitFlags");
    ASSERT_TRUE(enumType.IsOk());
    EXPECT_TRUE(enumType.Unwrap().get().GetRawValue("High").Unwrap() == (std::uint64_t{1} << 63U));
    EXPECT_TRUE(enumType.Unwrap().get().GetName(std::uint64_t{1} << 63U).Unwrap() ==
                std::string_view("High"));
}

TEST(TypeRegistry, RegisterEnumUsesCanonicalRawBitsForSignedSmallWidths) {
    TypeRegistry reg;
    EnumTypeDesc desc;
    desc.enumHash = duct::core::StableTypeHash("tests::SignedShortMode");
    desc.enumName = "tests::SignedShortMode";
    desc.underlyingSize = sizeof(std::int16_t);
    desc.underlyingIsSigned = true;
    desc.values = {
        EnumValueInfo{.name = "Negative", .rawValue = 0xFFFE},
        EnumValueInfo{.name = "Positive", .rawValue = 7},
    };

    ASSERT_TRUE(reg.RegisterEnum(std::move(desc)).IsOk());
    auto enumType = reg.GetEnumType("tests::SignedShortMode");
    ASSERT_TRUE(enumType.IsOk());
    EXPECT_TRUE(enumType.Unwrap().get().GetName(0xFFFE).Unwrap() == std::string_view("Negative"));
}

TEST(TypeRegistry, RegisterEnumRejectsRawValueOutsideUnderlyingWidth) {
    TypeRegistry reg;
    EnumTypeDesc desc;
    desc.enumHash = duct::core::StableTypeHash("tests::OverflowingEnum");
    desc.enumName = "tests::OverflowingEnum";
    desc.underlyingSize = sizeof(std::uint16_t);
    desc.underlyingIsSigned = false;
    desc.values = {
        EnumValueInfo{.name = "TooWide", .rawValue = 0x1'0000},
    };

    auto result = reg.RegisterEnum(std::move(desc));
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}
