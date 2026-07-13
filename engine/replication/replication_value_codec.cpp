#include "engine/replication/replication_value_codec.h"

#include "engine/core/math/quat.h"
#include "engine/core/math/vec3.h"

#include <cstring>
#include <string>

namespace duct::replication {

namespace {

template <typename T>
[[nodiscard]] auto CopyFromStorage(std::span<const std::byte> storage, const char* name)
    -> Result<T> {
    if (storage.size() != sizeof(T)) {
        return Result<T>::Err(ErrorCode::InvalidData,
                              std::string{"Replication value storage size mismatch for "} + name,
                              duct::ErrorSubsystem::Networking);
    }
    T value{};
    std::memcpy(&value, storage.data(), sizeof(T));
    return Result<T>::Ok(value);
}

template <typename T>
[[nodiscard]] auto CopyToStorage(const T& value, std::size_t storageSize, const char* name)
    -> Result<std::vector<std::byte>> {
    if (storageSize != sizeof(T)) {
        return Result<std::vector<std::byte>>::Err(
            ErrorCode::InvalidData,
            std::string{"Replication value storage size mismatch for "} + name,
            duct::ErrorSubsystem::Networking);
    }
    std::vector<std::byte> storage(sizeof(T));
    std::memcpy(storage.data(), &value, sizeof(T));
    return Result<std::vector<std::byte>>::Ok(std::move(storage));
}

} // namespace

auto GetReplicationWireSize(core::PropertyType type) -> Result<std::uint32_t> {
    switch (type) {
    case core::PropertyType::Float3:
        return Result<std::uint32_t>::Ok(12);
    case core::PropertyType::Quat:
        return Result<std::uint32_t>::Ok(16);
    default:
        return Result<std::uint32_t>::Err(
            ErrorCode::InvalidData, "Replication value codec does not support this property type",
            duct::ErrorSubsystem::Networking);
    }
}

auto EncodeReplicatedValue(networking::PacketWriter& writer, core::PropertyType type,
                           std::span<const std::byte> storage) -> Result<void> {
    switch (type) {
    case core::PropertyType::Float3: {
        // The buffer comes from PropertyInfo::CopyValue; wire output is still
        // explicit field-by-field LE, never a raw component memcpy.
        auto valueResult = CopyFromStorage<duct::math::float3>(storage, "Float3");
        if (valueResult.IsErr()) {
            return Result<void>::Err(std::move(valueResult).TakeError());
        }
        const auto value = valueResult.Unwrap();
        if (auto result = writer.WriteF32(value.x); result.IsErr())
            return result;
        if (auto result = writer.WriteF32(value.y); result.IsErr())
            return result;
        return writer.WriteF32(value.z);
    }
    case core::PropertyType::Quat: {
        // Quat is copied into local storage first, then written as four
        // explicit float fields to keep the wire layout independent of padding.
        auto valueResult = CopyFromStorage<duct::math::Quat>(storage, "Quat");
        if (valueResult.IsErr()) {
            return Result<void>::Err(std::move(valueResult).TakeError());
        }
        const auto value = valueResult.Unwrap();
        if (auto result = writer.WriteF32(value.x); result.IsErr())
            return result;
        if (auto result = writer.WriteF32(value.y); result.IsErr())
            return result;
        if (auto result = writer.WriteF32(value.z); result.IsErr())
            return result;
        return writer.WriteF32(value.w);
    }
    default:
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Replication value codec does not support this property type",
                                 duct::ErrorSubsystem::Networking);
    }
}

auto DecodeReplicatedValue(networking::PacketReader& reader, core::PropertyType type,
                           std::size_t storageSize) -> Result<std::vector<std::byte>> {
    switch (type) {
    case core::PropertyType::Float3: {
        auto x = reader.ReadF32();
        if (x.IsErr())
            return Result<std::vector<std::byte>>::Err(std::move(x).TakeError());
        auto y = reader.ReadF32();
        if (y.IsErr())
            return Result<std::vector<std::byte>>::Err(std::move(y).TakeError());
        auto z = reader.ReadF32();
        if (z.IsErr())
            return Result<std::vector<std::byte>>::Err(std::move(z).TakeError());
        return CopyToStorage(duct::math::float3{x.Unwrap(), y.Unwrap(), z.Unwrap()}, storageSize,
                             "Float3");
    }
    case core::PropertyType::Quat: {
        auto x = reader.ReadF32();
        if (x.IsErr())
            return Result<std::vector<std::byte>>::Err(std::move(x).TakeError());
        auto y = reader.ReadF32();
        if (y.IsErr())
            return Result<std::vector<std::byte>>::Err(std::move(y).TakeError());
        auto z = reader.ReadF32();
        if (z.IsErr())
            return Result<std::vector<std::byte>>::Err(std::move(z).TakeError());
        auto w = reader.ReadF32();
        if (w.IsErr())
            return Result<std::vector<std::byte>>::Err(std::move(w).TakeError());
        return CopyToStorage(duct::math::Quat{x.Unwrap(), y.Unwrap(), z.Unwrap(), w.Unwrap()},
                             storageSize, "Quat");
    }
    default:
        return Result<std::vector<std::byte>>::Err(
            ErrorCode::InvalidData, "Replication value codec does not support this property type",
            duct::ErrorSubsystem::Networking);
    }
}

} // namespace duct::replication
