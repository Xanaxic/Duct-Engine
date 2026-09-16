#include "engine/core/math/quat.h"
#include "engine/core/math/vec3.h"
#include "engine/networking/packet_reader.h"
#include "engine/networking/packet_writer.h"
#include "engine/replication/replication_value_codec.h"

#include <gtest/gtest.h>

#include <array>
#include <cstring>

using duct::core::PropertyType;
using duct::math::float3;
using duct::math::Quat;
using duct::networking::PacketReader;
using duct::networking::PacketWriter;
using duct::replication::DecodeValue;
using duct::replication::EncodeValue;
using duct::replication::GetWireSize;

template <typename T> auto StorageFor(const T& value) -> std::array<std::byte, sizeof(T)> {
    std::array<std::byte, sizeof(T)> storage{};
    std::memcpy(storage.data(), &value, sizeof(T));
    return storage;
}

TEST(ReplicationValueCodec, Float3RoundTripsAsExplicitLittleEndianFloats) {
    const float3 original{1.0F, 2.0F, -3.5F};
    auto storage = StorageFor(original);

    PacketWriter writer;
    ASSERT_TRUE(EncodeValue(writer, PropertyType::Float3, storage).IsOk());
    EXPECT_EQ(writer.Size(), 12U);

    PacketReader reader(writer.Bytes());
    auto decoded = DecodeValue(reader, PropertyType::Float3, sizeof(float3));
    ASSERT_TRUE(decoded.IsOk()) << decoded.GetError().Message();
    float3 restored{};
    auto decodedStorage = decoded.Unwrap();
    std::memcpy(&restored, decodedStorage.data(), sizeof(restored));
    EXPECT_FLOAT_EQ(restored.x, original.x);
    EXPECT_FLOAT_EQ(restored.y, original.y);
    EXPECT_FLOAT_EQ(restored.z, original.z);
    EXPECT_TRUE(reader.AtEnd());
}

TEST(ReplicationValueCodec, QuatRoundTripsAsFourFloats) {
    const Quat original{0.1F, 0.2F, 0.3F, 0.4F};
    auto storage = StorageFor(original);

    PacketWriter writer;
    ASSERT_TRUE(EncodeValue(writer, PropertyType::Quat, storage).IsOk());
    EXPECT_EQ(writer.Size(), 16U);

    PacketReader reader(writer.Bytes());
    auto decoded = DecodeValue(reader, PropertyType::Quat, sizeof(Quat));
    ASSERT_TRUE(decoded.IsOk()) << decoded.GetError().Message();
    Quat restored{};
    auto decodedStorage = decoded.Unwrap();
    std::memcpy(&restored, decodedStorage.data(), sizeof(restored));
    EXPECT_FLOAT_EQ(restored.x, original.x);
    EXPECT_FLOAT_EQ(restored.y, original.y);
    EXPECT_FLOAT_EQ(restored.z, original.z);
    EXPECT_FLOAT_EQ(restored.w, original.w);
}

TEST(ReplicationValueCodec, WireSizeMatchesEncodedByteCount) {
    const auto check = [](PropertyType type, auto value) {
        const auto wireSize = GetWireSize(type);
        ASSERT_TRUE(wireSize.IsOk()) << wireSize.GetError().Message();
        auto storage = StorageFor(value);
        PacketWriter writer;
        ASSERT_TRUE(EncodeValue(writer, type, storage).IsOk());
        EXPECT_EQ(writer.Size(), wireSize.Unwrap());
    };

    check(PropertyType::Float3, float3{1.0F, 2.0F, 3.0F});
    check(PropertyType::Quat, Quat{0.1F, 0.2F, 0.3F, 0.4F});
}

TEST(ReplicationValueCodec, UnsupportedTypeFailsExplicitly) {
    EXPECT_TRUE(GetWireSize(PropertyType::String).IsErr());
    PacketWriter writer;
    std::array<std::byte, 1> storage{};
    EXPECT_TRUE(EncodeValue(writer, PropertyType::String, storage).IsErr());
}
