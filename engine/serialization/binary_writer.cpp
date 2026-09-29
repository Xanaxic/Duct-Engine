#include "binary_writer.h"

#include "engine/core/error/assert.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/hash/crc32.h"
#include "engine/core/identity/asset_id.h"
#include "engine/core/identity/entity_handle.h"
#include "engine/core/identity/scene_entity_id.h"
#include "engine/core/math/quat.h"
#include "engine/core/math/vec2.h"
#include "engine/core/math/vec3.h"
#include "engine/core/math/vec4.h"
#include "engine/serialization/serialization_enum_utils.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <limits>
#include <string>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <vector>

namespace duct::serial {

namespace {
enum class DocumentState : std::uint8_t {
    Idle,
    Building,
    Finalized,
};

template <typename T>
auto ReadPropertyForWrite(const duct::core::PropertyInfo& prop, const void* object)
    -> duct::Result<T> {
    if (object == nullptr) {
        return duct::Result<T>::Err(duct::ErrorCode::InvalidData,
                                    "WritePropertyValue: object must not be null",
                                    duct::ErrorSubsystem::Serialization);
    }
    if (prop.size < sizeof(T)) {
        return duct::Result<T>::Err(duct::ErrorCode::InvalidData,
                                    "WritePropertyValue: property size is too small",
                                    duct::ErrorSubsystem::Serialization);
    }

    switch (prop.access.kind) {
    case duct::core::PropertyAccessKind::OffsetTrivialCopy: {
        if constexpr (!std::is_trivially_copyable_v<T>) {
            return duct::Result<T>::Err(
                duct::ErrorCode::InvalidData,
                "WritePropertyValue: OffsetTrivialCopy requires a trivially copyable type",
                duct::ErrorSubsystem::Serialization);
        } else {
            const auto* propertyBytes = static_cast<const std::byte*>(object) + prop.offset;
            T value{};
            std::memcpy(&value, propertyBytes, sizeof(T));
            return duct::Result<T>::Ok(std::move(value));
        }
    }
    case duct::core::PropertyAccessKind::Callback: {
        if (prop.access.getter == nullptr) {
            return duct::Result<T>::Err(duct::ErrorCode::InvalidData,
                                        "WritePropertyValue: property getter is not registered",
                                        duct::ErrorSubsystem::Serialization);
        }
        T value{};
        DUCT_TRY(prop.access.getter(object, &value));
        return duct::Result<T>::Ok(std::move(value));
    }
    case duct::core::PropertyAccessKind::None:
        break;
    }

    return duct::Result<T>::Err(duct::ErrorCode::InvalidData,
                                "WritePropertyValue: unknown property access kind",
                                duct::ErrorSubsystem::Serialization);
}

template <typename T, typename WriteFn>
auto WriteWithPropertyValue(const duct::core::PropertyInfo& prop, const void* object, WriteFn write)
    -> duct::Result<void> {
    auto valueResult = ReadPropertyForWrite<T>(prop, object);
    if (valueResult.IsErr()) {
        return duct::Result<void>::Err(std::move(valueResult).TakeError());
    }
    write(valueResult.Unwrap());
    return duct::Result<void>::Ok();
}

template <typename T>
auto ReadEnumRawValueForWrite(const duct::core::TypeRegistry& registry,
                              const duct::core::PropertyInfo& prop, const void* object)
    -> duct::Result<T> {
    auto valueResult = ReadPropertyForWrite<T>(prop, object);
    if (valueResult.IsErr()) {
        return valueResult;
    }

    const auto rawValue = static_cast<std::uint64_t>(valueResult.Unwrap());
    auto enumResult =
        detail::ValidateRegisteredEnumRawValue(registry, prop, rawValue, "WritePropertyValue");
    if (enumResult.IsErr()) {
        return duct::Result<T>::Err(std::move(enumResult).TakeError());
    }

    return valueResult;
}
} // namespace

class BinaryWriter::Impl {
  public:
    duct::core::TypeRegistry& registry;
    BinaryWriterLimits limits;
    std::vector<std::byte> buffer;
    std::unordered_map<std::uint64_t, std::uint16_t> typeIndexMap;
    std::uint32_t objectCount = 0;
    DocumentState state = DocumentState::Idle;

    Impl(duct::core::TypeRegistry& r, BinaryWriterLimits writerLimits)
        : registry(r), limits(writerLimits) {}
};

BinaryWriter::BinaryWriter(duct::core::TypeRegistry& registry)
    : BinaryWriter(registry, BinaryWriterLimits{}) {}

BinaryWriter::BinaryWriter(duct::core::TypeRegistry& registry, BinaryWriterLimits limits)
    : impl_(std::make_unique<Impl>(registry, limits)) {}

BinaryWriter::~BinaryWriter() = default;

void BinaryWriter::BeginDocument() {
    impl_->buffer.clear();
    impl_->typeIndexMap.clear();
    impl_->objectCount = 0;
    impl_->state = DocumentState::Building;
    impl_->buffer.resize(sizeof(BinaryHeader), std::byte{0});
}

void BinaryWriter::WriteU32(std::uint32_t value) {
    impl_->buffer.push_back(static_cast<std::byte>(value & 0xFF));
    impl_->buffer.push_back(static_cast<std::byte>((value >> 8) & 0xFF));
    impl_->buffer.push_back(static_cast<std::byte>((value >> 16) & 0xFF));
    impl_->buffer.push_back(static_cast<std::byte>((value >> 24) & 0xFF));
}

void BinaryWriter::WriteU64(std::uint64_t value) {
    for (int i = 0; i < 8; ++i) {
        impl_->buffer.push_back(static_cast<std::byte>((value >> (i * 8)) & 0xFF));
    }
}

void BinaryWriter::WriteU16(std::uint16_t value) {
    impl_->buffer.push_back(static_cast<std::byte>(value & 0xFF));
    impl_->buffer.push_back(static_cast<std::byte>((value >> 8) & 0xFF));
}

void BinaryWriter::WriteBytes(const void* data, std::size_t size) {
    auto* bytes = static_cast<const std::byte*>(data);
    impl_->buffer.insert(impl_->buffer.end(), bytes, bytes + size);
}

auto BinaryWriter::WriteObject(const void* object, std::uint64_t typeHash) -> duct::Result<void> {
    return WriteObject(object, typeHash, SchemaKind::Persistent);
}

auto BinaryWriter::WriteObject(const void* object, std::uint64_t typeHash, SchemaKind schemaKind)
    -> duct::Result<void> {
    if (impl_->state != DocumentState::Building) {
        return duct::Result<void>::Err(
            duct::ErrorCode::InvalidState,
            "WriteObject requires an active document; call BeginDocument first",
            duct::ErrorSubsystem::Serialization);
    }

    if (object == nullptr) {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                       "WriteObject: object must not be null",
                                       duct::ErrorSubsystem::Serialization);
    }

    if (impl_->objectCount == std::numeric_limits<std::uint32_t>::max() ||
        impl_->objectCount >= impl_->limits.maxObjectCount) {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                       "WriteObject: object count exceeds u32 format limit",
                                       duct::ErrorSubsystem::Serialization);
    }

    auto typeResult = impl_->registry.GetComponentType(typeHash);
    if (typeResult.IsErr()) {
        return duct::Result<void>::Err(duct::ErrorCode::ComponentTypeNotFound,
                                       "WriteObject: typeHash not registered",
                                       duct::ErrorSubsystem::Serialization);
    }
    const auto& typeDesc = typeResult.Unwrap().get();

    auto schemaResult = ValidateSchema(typeDesc, schemaKind, impl_->registry);
    if (schemaResult.IsErr()) {
        return schemaResult;
    }

    auto tiResult = EnsureTypeRegistered(typeHash);
    if (tiResult.IsErr())
        return duct::Result<void>::Err(std::move(tiResult).TakeError());
    auto typeIndex = tiResult.Unwrap();

    if (typeDesc.schemaVersion > std::numeric_limits<std::uint16_t>::max()) {
        return duct::Result<void>::Err(duct::ErrorCode::SchemaVersionMismatch,
                                       "WriteObject: schemaVersion exceeds u16 max",
                                       duct::ErrorSubsystem::Serialization);
    }

    auto payloadStart = impl_->buffer.size();
    WriteU16(typeIndex);
    WriteU16(static_cast<std::uint16_t>(typeDesc.schemaVersion));
    auto dataSizePos = impl_->buffer.size();
    WriteU32(0);

    auto dataStart = impl_->buffer.size();
    for (const auto& prop : typeDesc.properties) {
        if (schemaKind == SchemaKind::Persistent &&
            (prop.hints & duct::core::PropertyHints::Transient) ==
                duct::core::PropertyHints::Transient) {
            continue;
        }
        auto propResult = WritePropertyValue(prop, object);
        if (propResult.IsErr()) {
            impl_->buffer.resize(payloadStart);
            return propResult;
        }
    }

    auto dataEnd = impl_->buffer.size();
    const auto payloadBytes = static_cast<std::uint64_t>(dataEnd - dataStart);
    if (payloadBytes > std::numeric_limits<std::uint32_t>::max() ||
        payloadBytes > impl_->limits.maxObjectPayloadBytes) {
        impl_->buffer.resize(payloadStart);
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                       "WriteObject: object payload exceeds u32 format limit",
                                       duct::ErrorSubsystem::Serialization);
    }

    auto dataSize = static_cast<std::uint32_t>(payloadBytes);

    impl_->buffer[dataSizePos] = static_cast<std::byte>(dataSize & 0xFF);
    impl_->buffer[dataSizePos + 1] = static_cast<std::byte>((dataSize >> 8) & 0xFF);
    impl_->buffer[dataSizePos + 2] = static_cast<std::byte>((dataSize >> 16) & 0xFF);
    impl_->buffer[dataSizePos + 3] = static_cast<std::byte>((dataSize >> 24) & 0xFF);

    ++impl_->objectCount;
    return duct::Result<void>::Ok();
}

auto BinaryWriter::EndDocument() -> duct::Result<std::vector<std::byte>> {
    if (impl_->state != DocumentState::Building) {
        return duct::Result<std::vector<std::byte>>::Err(
            duct::ErrorCode::InvalidState,
            "EndDocument requires an active document; call BeginDocument first",
            duct::ErrorSubsystem::Serialization);
    }

    // Avoid potential alignment UB: impl_->buffer is std::vector<std::byte> (byte-aligned).
    BinaryHeader header{};
    header.magic = kBinaryMagic;
    header.version = kBinaryFormatVersion;
    header.flags = 0;
    std::memcpy(impl_->buffer.data(), &header, sizeof(header));

    auto typeTableStart = impl_->buffer.size();
    WriteU32(static_cast<std::uint32_t>(impl_->typeIndexMap.size()));

    std::vector<std::pair<std::uint64_t, std::string>> typeEntries(impl_->typeIndexMap.size());
    for (const auto& [hash, index] : impl_->typeIndexMap) {
        typeEntries[index] = {hash, impl_->registry.GetComponentType(hash).Unwrap().get().typeName};
    }

    for (const auto& [hash, name] : typeEntries) {
        WriteU64(hash);
        if (name.length() > std::numeric_limits<std::uint16_t>::max()) {
            return duct::Result<std::vector<std::byte>>::Err(duct::ErrorCode::InvalidData,
                                                             "Type name too long for u16",
                                                             duct::ErrorSubsystem::Serialization);
        }
        WriteU16(static_cast<std::uint16_t>(name.length()));
        WriteBytes(name.data(), name.length());
    }
    auto typeTableEnd = impl_->buffer.size();
    auto typeTableSize = typeTableEnd - typeTableStart;

    // Copy type table to temp — can't insert from own iterators (UB on realloc)
    std::vector<std::byte> tempTypeTable(
        impl_->buffer.begin() + static_cast<std::ptrdiff_t>(typeTableStart),
        impl_->buffer.begin() + static_cast<std::ptrdiff_t>(typeTableEnd));
    impl_->buffer.erase(impl_->buffer.begin() + static_cast<std::ptrdiff_t>(typeTableStart),
                        impl_->buffer.begin() + static_cast<std::ptrdiff_t>(typeTableEnd));

    auto headerEnd = sizeof(BinaryHeader);
    impl_->buffer.insert(impl_->buffer.begin() + static_cast<std::ptrdiff_t>(headerEnd),
                         tempTypeTable.begin(), tempTypeTable.end());

    auto dataSectionStart = headerEnd + typeTableSize;
    std::byte ocBytes[4];
    auto oc = impl_->objectCount;
    ocBytes[0] = static_cast<std::byte>(oc & 0xFF);
    ocBytes[1] = static_cast<std::byte>((oc >> 8) & 0xFF);
    ocBytes[2] = static_cast<std::byte>((oc >> 16) & 0xFF);
    ocBytes[3] = static_cast<std::byte>((oc >> 24) & 0xFF);
    impl_->buffer.insert(impl_->buffer.begin() + static_cast<std::ptrdiff_t>(dataSectionStart),
                         ocBytes, ocBytes + 4);

    // CRC-32/ISO-HDLC over all bytes after the header (type table + object count + object data).
    // Stored as uint64 with high 32 bits zero to keep the 8-byte footer width unchanged.
    const auto crc =
        duct::core::Crc32(impl_->buffer.data() + headerEnd, impl_->buffer.size() - headerEnd);
    WriteU64(static_cast<std::uint64_t>(crc));

    impl_->state = DocumentState::Finalized;
    return duct::Result<std::vector<std::byte>>::Ok(std::move(impl_->buffer));
}

auto BinaryWriter::WritePropertyValue(const duct::core::PropertyInfo& prop, const void* data)
    -> duct::Result<void> {
    switch (prop.type) {
    case duct::core::PropertyType::Bool:
        return WriteWithPropertyValue<bool>(prop, data, [this](bool value) {
            impl_->buffer.push_back(value ? std::byte{1} : std::byte{0});
        });
    case duct::core::PropertyType::Int8:
        return WriteWithPropertyValue<std::int8_t>(prop, data, [this](std::int8_t value) {
            impl_->buffer.push_back(static_cast<std::byte>(value));
        });
    case duct::core::PropertyType::Int16:
        return WriteWithPropertyValue<std::int16_t>(prop, data, [this](std::int16_t value) {
            WriteU16(static_cast<std::uint16_t>(value));
        });
    case duct::core::PropertyType::Int32:
        return WriteWithPropertyValue<std::int32_t>(prop, data, [this](std::int32_t value) {
            WriteU32(static_cast<std::uint32_t>(value));
        });
    case duct::core::PropertyType::Int64:
        return WriteWithPropertyValue<std::int64_t>(prop, data, [this](std::int64_t value) {
            WriteU64(static_cast<std::uint64_t>(value));
        });
    case duct::core::PropertyType::Uint8:
        return WriteWithPropertyValue<std::uint8_t>(prop, data, [this](std::uint8_t value) {
            impl_->buffer.push_back(static_cast<std::byte>(value));
        });
    case duct::core::PropertyType::Uint16:
        return WriteWithPropertyValue<std::uint16_t>(
            prop, data, [this](std::uint16_t value) { WriteU16(value); });
    case duct::core::PropertyType::Uint32:
        return WriteWithPropertyValue<std::uint32_t>(
            prop, data, [this](std::uint32_t value) { WriteU32(value); });
    case duct::core::PropertyType::Uint64:
        return WriteWithPropertyValue<std::uint64_t>(
            prop, data, [this](std::uint64_t value) { WriteU64(value); });
    case duct::core::PropertyType::Float32: {
        return WriteWithPropertyValue<float>(prop, data, [this](float value) {
            std::uint32_t bits = 0;
            std::memcpy(&bits, &value, sizeof(float));
            WriteU32(bits);
        });
    }
    case duct::core::PropertyType::Float64: {
        return WriteWithPropertyValue<double>(prop, data, [this](double value) {
            std::uint64_t bits = 0;
            std::memcpy(&bits, &value, sizeof(double));
            WriteU64(bits);
        });
    }
    case duct::core::PropertyType::String: {
        auto stringResult = ReadPropertyForWrite<std::string>(prop, data);
        if (stringResult.IsErr()) {
            return duct::Result<void>::Err(std::move(stringResult).TakeError());
        }
        const auto& str = stringResult.Unwrap();
        if (str.length() > std::numeric_limits<std::uint32_t>::max()) {
            return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                           "String too long for u32 length",
                                           duct::ErrorSubsystem::Serialization);
        }
        WriteU32(static_cast<std::uint32_t>(str.length()));
        WriteBytes(str.data(), str.length());
        return duct::Result<void>::Ok();
    }
    case duct::core::PropertyType::Float2: {
        auto valueResult = ReadPropertyForWrite<duct::math::float2>(prop, data);
        if (valueResult.IsErr()) {
            return duct::Result<void>::Err(std::move(valueResult).TakeError());
        }
        const auto& value = valueResult.Unwrap();
        std::array<float, 2> f{value.x, value.y};
        for (float component : f) {
            std::uint32_t bits = 0;
            std::memcpy(&bits, &component, sizeof(float));
            WriteU32(bits);
        }
        return duct::Result<void>::Ok();
    }
    case duct::core::PropertyType::Float3: {
        auto valueResult = ReadPropertyForWrite<duct::math::float3>(prop, data);
        if (valueResult.IsErr()) {
            return duct::Result<void>::Err(std::move(valueResult).TakeError());
        }
        const auto& value = valueResult.Unwrap();
        std::array<float, 3> f{value.x, value.y, value.z};
        for (float component : f) {
            std::uint32_t bits = 0;
            std::memcpy(&bits, &component, sizeof(float));
            WriteU32(bits);
        }
        return duct::Result<void>::Ok();
    }
    case duct::core::PropertyType::Float4: {
        auto valueResult = ReadPropertyForWrite<duct::math::float4>(prop, data);
        if (valueResult.IsErr()) {
            return duct::Result<void>::Err(std::move(valueResult).TakeError());
        }
        const auto& value = valueResult.Unwrap();
        std::array<float, 4> f{value.x, value.y, value.z, value.w};
        for (float component : f) {
            std::uint32_t bits = 0;
            std::memcpy(&bits, &component, sizeof(float));
            WriteU32(bits);
        }
        return duct::Result<void>::Ok();
    }
    case duct::core::PropertyType::Quat: {
        auto valueResult = ReadPropertyForWrite<duct::math::Quat>(prop, data);
        if (valueResult.IsErr()) {
            return duct::Result<void>::Err(std::move(valueResult).TakeError());
        }
        const auto& value = valueResult.Unwrap();
        std::array<float, 4> f{value.x, value.y, value.z, value.w};
        for (float component : f) {
            std::uint32_t bits = 0;
            std::memcpy(&bits, &component, sizeof(float));
            WriteU32(bits);
        }
        return duct::Result<void>::Ok();
    }
    case duct::core::PropertyType::EntityHandle: {
        return WriteWithPropertyValue<duct::ecs::EntityHandle>(
            prop, data,
            [this](const duct::ecs::EntityHandle& h) { WriteU64(PackEntityHandle(h)); });
    }
    case duct::core::PropertyType::AssetId: {
        return WriteWithPropertyValue<duct::core::AssetId>(prop, data,
                                                           [this](const duct::core::AssetId& id) {
                                                               WriteU64(id.hi);
                                                               WriteU64(id.lo);
                                                           });
    }
    case duct::core::PropertyType::SceneEntityId: {
        return WriteWithPropertyValue<duct::core::SceneEntityId>(
            prop, data, [this](const duct::core::SceneEntityId& id) {
                WriteU64(id.hi);
                WriteU64(id.lo);
            });
    }
    case duct::core::PropertyType::Array: {
        if (prop.elementType != duct::core::PropertyType::AssetId) {
            return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                           "Array element type is not supported",
                                           duct::ErrorSubsystem::Serialization);
        }
        auto idsResult = ReadPropertyForWrite<std::vector<duct::core::AssetId>>(prop, data);
        if (idsResult.IsErr()) {
            return duct::Result<void>::Err(std::move(idsResult).TakeError());
        }
        const auto& ids = idsResult.Unwrap();
        if (ids.size() > std::numeric_limits<std::uint32_t>::max()) {
            return duct::Result<void>::Err(duct::ErrorCode::InvalidData, "Array count exceeds u32",
                                           duct::ErrorSubsystem::Serialization);
        }
        WriteU32(static_cast<std::uint32_t>(ids.size()));
        for (const auto& id : ids) {
            WriteU64(id.hi);
            WriteU64(id.lo);
        }
        return duct::Result<void>::Ok();
    }
    case duct::core::PropertyType::Enum: {
        switch (prop.size) {
        case 1: {
            auto valueResult = ReadEnumRawValueForWrite<std::uint8_t>(impl_->registry, prop, data);
            if (valueResult.IsErr()) {
                return duct::Result<void>::Err(std::move(valueResult).TakeError());
            }
            impl_->buffer.push_back(static_cast<std::byte>(valueResult.Unwrap()));
            return duct::Result<void>::Ok();
        }
        case 2: {
            auto valueResult = ReadEnumRawValueForWrite<std::uint16_t>(impl_->registry, prop, data);
            if (valueResult.IsErr()) {
                return duct::Result<void>::Err(std::move(valueResult).TakeError());
            }
            WriteU16(valueResult.Unwrap());
            return duct::Result<void>::Ok();
        }
        case 4: {
            auto valueResult = ReadEnumRawValueForWrite<std::uint32_t>(impl_->registry, prop, data);
            if (valueResult.IsErr()) {
                return duct::Result<void>::Err(std::move(valueResult).TakeError());
            }
            WriteU32(valueResult.Unwrap());
            return duct::Result<void>::Ok();
        }
        case 8: {
            auto valueResult = ReadEnumRawValueForWrite<std::uint64_t>(impl_->registry, prop, data);
            if (valueResult.IsErr()) {
                return duct::Result<void>::Err(std::move(valueResult).TakeError());
            }
            WriteU64(valueResult.Unwrap());
            return duct::Result<void>::Ok();
        }
        default:
            return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                           "Unsupported enum storage width in WritePropertyValue",
                                           duct::ErrorSubsystem::Serialization);
        }
    }
    default:
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                       "Unsupported PropertyType in WritePropertyValue",
                                       duct::ErrorSubsystem::Serialization);
    }
}

auto BinaryWriter::EnsureTypeRegistered(std::uint64_t typeHash) -> duct::Result<std::uint16_t> {
    auto it = impl_->typeIndexMap.find(typeHash);
    if (it != impl_->typeIndexMap.end()) {
        return duct::Result<std::uint16_t>::Ok(it->second);
    }

    auto typeResult = impl_->registry.GetComponentType(typeHash);
    if (typeResult.IsErr()) {
        return duct::Result<std::uint16_t>::Err(duct::ErrorCode::ComponentTypeNotFound,
                                                "EnsureTypeRegistered: typeHash not found",
                                                duct::ErrorSubsystem::Serialization);
    }

    const auto& typeDesc = typeResult.Unwrap().get();
    if (typeDesc.typeName.length() > std::numeric_limits<std::uint16_t>::max()) {
        return duct::Result<std::uint16_t>::Err(duct::ErrorCode::InvalidData,
                                                "Type name too long for u16 length prefix",
                                                duct::ErrorSubsystem::Serialization);
    }

    if (impl_->typeIndexMap.size() > std::numeric_limits<std::uint16_t>::max()) {
        return duct::Result<std::uint16_t>::Err(duct::ErrorCode::InvalidData,
                                                "Too many component types for u16 type index",
                                                duct::ErrorSubsystem::Serialization);
    }

    auto index = static_cast<std::uint16_t>(impl_->typeIndexMap.size());
    impl_->typeIndexMap[typeHash] = index;
    return duct::Result<std::uint16_t>::Ok(index);
}

} // namespace duct::serial
