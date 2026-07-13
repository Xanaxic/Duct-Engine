#include "engine/resource/resource_traits.h"
#include "engine/resource/resource_types/material_resource.h"

#include <cstddef>
#include <gtest/gtest.h>
#include <utility>

TEST(MaterialGolden, CurrentSchemaHeaderIsStable) {
    auto bytesResult = duct::resource::WriteMaterialToBytes(duct::resource::MaterialResource{});
    ASSERT_TRUE(bytesResult.IsOk()) << bytesResult.GetError().Message();
    const auto& bytes = bytesResult.Unwrap();

    ASSERT_EQ(bytes.size(), 144U);
    EXPECT_EQ(bytes[0], std::byte{0x44});
    EXPECT_EQ(bytes[1], std::byte{0x4D});
    EXPECT_EQ(bytes[2], std::byte{0x41});
    EXPECT_EQ(bytes[3], std::byte{0x54});
    EXPECT_EQ(bytes[4], std::byte{3});
    EXPECT_EQ(bytes[8], std::byte{1});
    EXPECT_EQ(bytes[12], std::byte{1});
}

TEST(MaterialGolden, CurrentSchemaRoundTripsDefaultPolicy) {
    auto bytesResult = duct::resource::WriteMaterialToBytes(duct::resource::MaterialResource{});
    ASSERT_TRUE(bytesResult.IsOk()) << bytesResult.GetError().Message();
    auto bytes = std::move(bytesResult).Unwrap();

    auto loadResult =
        duct::resource::ResourceTraits<duct::resource::MaterialResource>::LoadFromBytes(bytes);
    ASSERT_TRUE(loadResult.IsOk()) << loadResult.GetError().Message();
    const auto& material = loadResult.Unwrap();
    EXPECT_TRUE(material.GetSchemaVersion() == duct::resource::MaterialSchemaVersion::Current);
    EXPECT_TRUE(material.GetMaterialModel() == duct::resource::MaterialModelId::StandardPBR);
    EXPECT_TRUE(material.GetAlphaMode() == duct::resource::MaterialAlphaMode::Opaque);
    EXPECT_FALSE(material.IsDoubleSided());
}
