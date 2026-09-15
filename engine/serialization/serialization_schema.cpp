#include "serialization_schema.h"

#include "engine/core/identity/asset_id.h"
#include "engine/core/identity/entity_handle.h"
#include "engine/core/identity/scene_entity_id.h"

#include <cstddef>
#include <string>
#include <string_view>
#include <utility>

namespace duct::serial {

namespace {

[[nodiscard]] auto IsKnownSchemaKind(SchemaKind schemaKind) noexcept -> bool {
    switch (schemaKind) {
    case SchemaKind::Persistent:
    case SchemaKind::Transient:
    case SchemaKind::TestOnly:
        return true;
    }
    return false;
}

[[nodiscard]] auto IsPersistentSchema(SchemaKind schemaKind) noexcept -> bool {
    return schemaKind == SchemaKind::Persistent;
}

[[nodiscard]] auto IsRuntimeHandleType(duct::core::PropertyType type) noexcept -> bool {
    return type == duct::core::PropertyType::EntityHandle ||
           type == duct::core::PropertyType::ResourceHandle;
}

[[nodiscard]] auto IsSupportedEnumWidth(std::size_t width) noexcept -> bool {
    return width == 1 || width == 2 || width == 4 || width == 8;
}

/// In-memory bytes required by the reader's decoded C++ value for one property type (`String`
/// decodes to `std::string`, so its storage requirement is `sizeof(std::string)`). This is a
/// storage-layout fact used to validate `PropertyInfo::size`, not a wire width; the wire widths
/// used by `BinaryReader::SkipPropertyValue` live in `SerializedCodecWidth`. `Enum` is validated
/// against `PropertyInfo::size` directly, and unsupported types return 0.
[[nodiscard]] auto DecodedValueStorageWidth(duct::core::PropertyType type) noexcept -> std::size_t {
    switch (type) {
    case duct::core::PropertyType::Bool:
    case duct::core::PropertyType::Int8:
    case duct::core::PropertyType::Uint8:
        return 1;
    case duct::core::PropertyType::Int16:
    case duct::core::PropertyType::Uint16:
        return 2;
    case duct::core::PropertyType::Int32:
    case duct::core::PropertyType::Uint32:
    case duct::core::PropertyType::Float32:
        return 4;
    case duct::core::PropertyType::Int64:
    case duct::core::PropertyType::Uint64:
    case duct::core::PropertyType::Float64:
        return 8;
    case duct::core::PropertyType::String:
        return sizeof(std::string);
    case duct::core::PropertyType::Float2:
        return sizeof(float) * 2U;
    case duct::core::PropertyType::Float3:
        return sizeof(float) * 3U;
    case duct::core::PropertyType::Float4:
    case duct::core::PropertyType::Quat:
        return sizeof(float) * 4U;
    case duct::core::PropertyType::EntityHandle:
        return sizeof(duct::ecs::EntityHandle);
    case duct::core::PropertyType::AssetId:
        return sizeof(duct::core::AssetId);
    case duct::core::PropertyType::SceneEntityId:
        return sizeof(duct::core::SceneEntityId);
    case duct::core::PropertyType::Enum:
    case duct::core::PropertyType::Unknown:
    case duct::core::PropertyType::Double2:
    case duct::core::PropertyType::Double3:
    case duct::core::PropertyType::Double4:
    case duct::core::PropertyType::ResourceHandle:
        return 0;
    }
    return 0;
}

[[nodiscard]] auto IsBinaryCodecAvailable(duct::core::PropertyType type,
                                          SchemaKind schemaKind) noexcept -> bool {
    switch (type) {
    case duct::core::PropertyType::Bool:
    case duct::core::PropertyType::Int8:
    case duct::core::PropertyType::Int16:
    case duct::core::PropertyType::Int32:
    case duct::core::PropertyType::Int64:
    case duct::core::PropertyType::Uint8:
    case duct::core::PropertyType::Uint16:
    case duct::core::PropertyType::Uint32:
    case duct::core::PropertyType::Uint64:
    case duct::core::PropertyType::Float32:
    case duct::core::PropertyType::Float64:
    case duct::core::PropertyType::String:
    case duct::core::PropertyType::Float2:
    case duct::core::PropertyType::Float3:
    case duct::core::PropertyType::Float4:
    case duct::core::PropertyType::Quat:
    case duct::core::PropertyType::AssetId:
    case duct::core::PropertyType::SceneEntityId:
    case duct::core::PropertyType::Enum:
        return true;
    case duct::core::PropertyType::EntityHandle:
        return !IsPersistentSchema(schemaKind);
    case duct::core::PropertyType::Unknown:
    case duct::core::PropertyType::Double2:
    case duct::core::PropertyType::Double3:
    case duct::core::PropertyType::Double4:
    case duct::core::PropertyType::ResourceHandle:
        return false;
    }
    return false;
}

[[nodiscard]] auto IsOffsetTrivialCopyAllowed(duct::core::PropertyType type,
                                              SchemaKind schemaKind) noexcept -> bool {
    switch (type) {
    case duct::core::PropertyType::Bool:
    case duct::core::PropertyType::Int8:
    case duct::core::PropertyType::Int16:
    case duct::core::PropertyType::Int32:
    case duct::core::PropertyType::Int64:
    case duct::core::PropertyType::Uint8:
    case duct::core::PropertyType::Uint16:
    case duct::core::PropertyType::Uint32:
    case duct::core::PropertyType::Uint64:
    case duct::core::PropertyType::Float32:
    case duct::core::PropertyType::Float64:
    case duct::core::PropertyType::Enum:
        return true;
    case duct::core::PropertyType::EntityHandle:
        return !IsPersistentSchema(schemaKind);
    case duct::core::PropertyType::Unknown:
    case duct::core::PropertyType::String:
    case duct::core::PropertyType::Float2:
    case duct::core::PropertyType::Float3:
    case duct::core::PropertyType::Float4:
    case duct::core::PropertyType::Double2:
    case duct::core::PropertyType::Double3:
    case duct::core::PropertyType::Double4:
    case duct::core::PropertyType::Quat:
    case duct::core::PropertyType::ResourceHandle:
    case duct::core::PropertyType::AssetId:
    case duct::core::PropertyType::SceneEntityId:
        return false;
    }
    return false;
}

[[nodiscard]] auto PropertyTypeName(duct::core::PropertyType type) noexcept -> std::string_view {
    switch (type) {
    case duct::core::PropertyType::Unknown:
        return "Unknown";
    case duct::core::PropertyType::Bool:
        return "Bool";
    case duct::core::PropertyType::Int8:
        return "Int8";
    case duct::core::PropertyType::Int16:
        return "Int16";
    case duct::core::PropertyType::Int32:
        return "Int32";
    case duct::core::PropertyType::Int64:
        return "Int64";
    case duct::core::PropertyType::Uint8:
        return "Uint8";
    case duct::core::PropertyType::Uint16:
        return "Uint16";
    case duct::core::PropertyType::Uint32:
        return "Uint32";
    case duct::core::PropertyType::Uint64:
        return "Uint64";
    case duct::core::PropertyType::Float32:
        return "Float32";
    case duct::core::PropertyType::Float64:
        return "Float64";
    case duct::core::PropertyType::String:
        return "String";
    case duct::core::PropertyType::Float2:
        return "Float2";
    case duct::core::PropertyType::Float3:
        return "Float3";
    case duct::core::PropertyType::Float4:
        return "Float4";
    case duct::core::PropertyType::Double2:
        return "Double2";
    case duct::core::PropertyType::Double3:
        return "Double3";
    case duct::core::PropertyType::Double4:
        return "Double4";
    case duct::core::PropertyType::Quat:
        return "Quat";
    case duct::core::PropertyType::EntityHandle:
        return "EntityHandle";
    case duct::core::PropertyType::ResourceHandle:
        return "ResourceHandle";
    case duct::core::PropertyType::AssetId:
        return "AssetId";
    case duct::core::PropertyType::SceneEntityId:
        return "SceneEntityId";
    case duct::core::PropertyType::Enum:
        return "Enum";
    }
    return "Invalid";
}

[[nodiscard]] auto IsTransient(const duct::core::PropertyInfo& property) noexcept -> bool {
    return property.HasHint(duct::core::PropertyHints::Transient);
}

[[nodiscard]] auto MakePropertyError(duct::ErrorCode code, std::string_view typeName,
                                     std::string_view propertyName, std::string_view message)
    -> duct::Result<void> {
    std::string fullMessage = "Serialization schema '";
    fullMessage += typeName;
    fullMessage += "' property '";
    fullMessage += propertyName;
    fullMessage += "': ";
    fullMessage += message;
    return duct::Result<void>::Err(code, std::move(fullMessage),
                                   duct::ErrorSubsystem::Serialization);
}

[[nodiscard]] auto ValidateEnumProperty(const duct::core::ComponentTypeDesc& desc,
                                        const duct::core::PropertyInfo& property,
                                        const duct::core::TypeRegistry* registry)
    -> duct::Result<void> {
    if (property.enumHash == 0) {
        return MakePropertyError(duct::ErrorCode::InvalidData, desc.typeName, property.name,
                                 "enumHash must not be 0 for PropertyType::Enum");
    }
    if (!IsSupportedEnumWidth(property.size)) {
        return MakePropertyError(duct::ErrorCode::InvalidData, desc.typeName, property.name,
                                 "enum storage width must be 1, 2, 4, or 8 bytes");
    }
    if (property.access.kind != duct::core::PropertyAccessKind::OffsetTrivialCopy) {
        return MakePropertyError(
            duct::ErrorCode::InvalidData, desc.typeName, property.name,
            "PropertyType::Enum requires OffsetTrivialCopy underlying storage");
    }

    if (registry == nullptr) {
        return MakePropertyError(duct::ErrorCode::InvalidData, desc.typeName, property.name,
                                 "enum schema validation requires TypeRegistry");
    }

    auto enumResult = registry->GetEnumType(property.enumHash);
    if (enumResult.IsErr()) {
        return MakePropertyError(duct::ErrorCode::InvalidData, desc.typeName, property.name,
                                 "enum metadata is not registered");
    }

    const auto& enumDesc = enumResult.Unwrap().get();
    if (enumDesc.underlyingSize != property.size) {
        return MakePropertyError(duct::ErrorCode::InvalidData, desc.typeName, property.name,
                                 "enum property size does not match registered enum metadata");
    }
    return duct::Result<void>::Ok();
}

[[nodiscard]] auto ValidateSerializablePropertyImpl(const duct::core::ComponentTypeDesc& desc,
                                                    const duct::core::PropertyInfo& property,
                                                    SchemaKind schemaKind,
                                                    const duct::core::TypeRegistry* registry)
    -> duct::Result<void> {
    if (!IsKnownSchemaKind(schemaKind)) {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                       "Unknown serialization schema kind",
                                       duct::ErrorSubsystem::Serialization);
    }

    if (property.name.empty()) {
        return MakePropertyError(duct::ErrorCode::InvalidData, desc.typeName, property.name,
                                 "property name must not be empty");
    }

    if (IsPersistentSchema(schemaKind) && IsRuntimeHandleType(property.type)) {
        return MakePropertyError(
            duct::ErrorCode::InvalidData, desc.typeName, property.name,
            "runtime handles are forbidden in Persistent serialization schemas");
    }

    if (!IsBinaryCodecAvailable(property.type, schemaKind)) {
        std::string message = "no binary serialization codec is available for PropertyType::";
        message += PropertyTypeName(property.type);
        return MakePropertyError(duct::ErrorCode::InvalidData, desc.typeName, property.name,
                                 message);
    }

    if (property.size == 0) {
        return MakePropertyError(duct::ErrorCode::InvalidData, desc.typeName, property.name,
                                 "property size must be greater than zero");
    }

    if (property.type == duct::core::PropertyType::Enum) {
        auto enumResult = ValidateEnumProperty(desc, property, registry);
        if (enumResult.IsErr()) {
            return enumResult;
        }
    } else {
        const auto storageWidth = DecodedValueStorageWidth(property.type);
        if (storageWidth == 0 || property.size < storageWidth) {
            return MakePropertyError(duct::ErrorCode::InvalidData, desc.typeName, property.name,
                                     "property storage is smaller than the decoded value");
        }
    }

    switch (property.access.kind) {
    case duct::core::PropertyAccessKind::OffsetTrivialCopy:
        if (!IsOffsetTrivialCopyAllowed(property.type, schemaKind)) {
            std::string message = "OffsetTrivialCopy is not valid for PropertyType::";
            message += PropertyTypeName(property.type);
            message += "; use callback getter/setter access";
            return MakePropertyError(duct::ErrorCode::InvalidData, desc.typeName, property.name,
                                     message);
        }
        break;
    case duct::core::PropertyAccessKind::Callback:
        if (property.access.getter == nullptr || property.access.setter == nullptr) {
            return MakePropertyError(duct::ErrorCode::InvalidData, desc.typeName, property.name,
                                     "callback property requires getter and setter");
        }
        break;
    case duct::core::PropertyAccessKind::None:
        return MakePropertyError(duct::ErrorCode::InvalidData, desc.typeName, property.name,
                                 "property accessor is not registered");
    }

    if (property.offset > desc.size || property.size > desc.size - property.offset) {
        return MakePropertyError(duct::ErrorCode::InvalidData, desc.typeName, property.name,
                                 "offset property storage extends beyond component size");
    }

    return duct::Result<void>::Ok();
}

[[nodiscard]] auto ValidateSerializationSchemaImpl(const duct::core::ComponentTypeDesc& desc,
                                                   SchemaKind schemaKind,
                                                   const duct::core::TypeRegistry* registry)
    -> duct::Result<void> {
    if (!IsKnownSchemaKind(schemaKind)) {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                       "Unknown serialization schema kind",
                                       duct::ErrorSubsystem::Serialization);
    }

    if (IsPersistentSchema(schemaKind) && !desc.hasStableTypeName) {
        return duct::Result<void>::Err(
            duct::ErrorCode::InvalidData,
            "Persistent serialization schema requires a stable type name",
            duct::ErrorSubsystem::Serialization);
    }

    for (const auto& property : desc.properties) {
        if (IsPersistentSchema(schemaKind) && IsTransient(property)) {
            continue;
        }

        auto propertyResult =
            ValidateSerializablePropertyImpl(desc, property, schemaKind, registry);
        if (propertyResult.IsErr()) {
            return propertyResult;
        }
    }

    return duct::Result<void>::Ok();
}

} // namespace

auto SerializedCodecWidth(duct::core::PropertyType type) noexcept -> std::size_t {
    switch (type) {
    case duct::core::PropertyType::Bool:
    case duct::core::PropertyType::Int8:
    case duct::core::PropertyType::Uint8:
        return 1;
    case duct::core::PropertyType::Int16:
    case duct::core::PropertyType::Uint16:
        return 2;
    case duct::core::PropertyType::Int32:
    case duct::core::PropertyType::Uint32:
    case duct::core::PropertyType::Float32:
        return 4;
    case duct::core::PropertyType::Int64:
    case duct::core::PropertyType::Uint64:
    case duct::core::PropertyType::Float64:
        return 8;
    case duct::core::PropertyType::EntityHandle:
        // Wire layout is PackEntityHandle's u64: low 32 bits index, high 32 bits generation.
        return 8;
    case duct::core::PropertyType::String:
        // Length-prefixed (u32 byte count + raw bytes); SkipPropertyValue advances explicitly.
        return 0;
    case duct::core::PropertyType::Float2:
        return sizeof(float) * 2U;
    case duct::core::PropertyType::Float3:
        return sizeof(float) * 3U;
    case duct::core::PropertyType::Float4:
    case duct::core::PropertyType::Quat:
        return sizeof(float) * 4U;
    case duct::core::PropertyType::AssetId:
        return sizeof(duct::core::AssetId);
    case duct::core::PropertyType::SceneEntityId:
        return sizeof(duct::core::SceneEntityId);
    case duct::core::PropertyType::Enum:
        // Width follows the property's underlying storage (PropertyInfo::size).
        return 0;
    case duct::core::PropertyType::Unknown:
    case duct::core::PropertyType::Double2:
    case duct::core::PropertyType::Double3:
    case duct::core::PropertyType::Double4:
    case duct::core::PropertyType::ResourceHandle:
        return 0;
    }
    return 0;
}

auto ValidateProperty(const duct::core::ComponentTypeDesc& desc,
                      const duct::core::PropertyInfo& property, SchemaKind schemaKind)
    -> duct::Result<void> {
    return ValidateSerializablePropertyImpl(desc, property, schemaKind, nullptr);
}

auto ValidateProperty(const duct::core::ComponentTypeDesc& desc,
                      const duct::core::PropertyInfo& property, SchemaKind schemaKind,
                      const duct::core::TypeRegistry& registry) -> duct::Result<void> {
    return ValidateSerializablePropertyImpl(desc, property, schemaKind, &registry);
}

auto ValidateSchema(const duct::core::ComponentTypeDesc& desc, SchemaKind schemaKind)
    -> duct::Result<void> {
    return ValidateSerializationSchemaImpl(desc, schemaKind, nullptr);
}

auto ValidateSchema(const duct::core::ComponentTypeDesc& desc, SchemaKind schemaKind,
                    const duct::core::TypeRegistry& registry) -> duct::Result<void> {
    return ValidateSerializationSchemaImpl(desc, schemaKind, &registry);
}

} // namespace duct::serial
