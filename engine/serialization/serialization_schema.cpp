#include "serialization_schema.h"

#include "engine/core/identity/asset_id.h"
#include "engine/core/identity/entity_handle.h"
#include "engine/core/identity/scene_entity_id.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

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

[[nodiscard]] auto IsSupportedEnumWidth(std::size_t width) noexcept -> bool {
    return width == 1 || width == 2 || width == 4 || width == 8;
}

/// Which schema kinds may use a capability for one property type.
enum class SchemaSupport : std::uint8_t { Never, NonPersistent, Always };

/// Per-type facts shared by schema validation and the binary reader. One row per PropertyType.
/// `decodedStorageWidth` is the in-memory size of the decoded C++ value (`String` is
/// `sizeof(std::string)`), used to validate `PropertyInfo::size`. `wireWidth` is the fixed
/// on-wire size used by `BinaryReader::SkipPropertyValue`; 0 means variable length,
/// size-dependent, or no codec. `Enum` storage is checked against `PropertyInfo::size` directly.
struct PropertyCodecTraits {
    std::string_view name;
    std::size_t decodedStorageWidth = 0;
    std::size_t wireWidth = 0;
    SchemaSupport codec = SchemaSupport::Never;
    SchemaSupport offsetTrivialCopy = SchemaSupport::Never;
    bool runtimeHandle = false;
};

[[nodiscard]] constexpr auto IsSupported(SchemaSupport support, SchemaKind schemaKind) noexcept
    -> bool {
    switch (support) {
    case SchemaSupport::Never:
        return false;
    case SchemaSupport::NonPersistent:
        return schemaKind != SchemaKind::Persistent;
    case SchemaSupport::Always:
        return true;
    }
    return false;
}

[[nodiscard]] constexpr auto CodecTraits(duct::core::PropertyType type) noexcept
    -> PropertyCodecTraits {
    switch (type) {
    case duct::core::PropertyType::Unknown:
        return {"Unknown", 0, 0, SchemaSupport::Never, SchemaSupport::Never, false};
    case duct::core::PropertyType::Bool:
        return {"Bool", 1, 1, SchemaSupport::Always, SchemaSupport::Always, false};
    case duct::core::PropertyType::Int8:
        return {"Int8", 1, 1, SchemaSupport::Always, SchemaSupport::Always, false};
    case duct::core::PropertyType::Int16:
        return {"Int16", 2, 2, SchemaSupport::Always, SchemaSupport::Always, false};
    case duct::core::PropertyType::Int32:
        return {"Int32", 4, 4, SchemaSupport::Always, SchemaSupport::Always, false};
    case duct::core::PropertyType::Int64:
        return {"Int64", 8, 8, SchemaSupport::Always, SchemaSupport::Always, false};
    case duct::core::PropertyType::Uint8:
        return {"Uint8", 1, 1, SchemaSupport::Always, SchemaSupport::Always, false};
    case duct::core::PropertyType::Uint16:
        return {"Uint16", 2, 2, SchemaSupport::Always, SchemaSupport::Always, false};
    case duct::core::PropertyType::Uint32:
        return {"Uint32", 4, 4, SchemaSupport::Always, SchemaSupport::Always, false};
    case duct::core::PropertyType::Uint64:
        return {"Uint64", 8, 8, SchemaSupport::Always, SchemaSupport::Always, false};
    case duct::core::PropertyType::Float32:
        return {"Float32", 4, 4, SchemaSupport::Always, SchemaSupport::Always, false};
    case duct::core::PropertyType::Float64:
        return {"Float64", 8, 8, SchemaSupport::Always, SchemaSupport::Always, false};
    case duct::core::PropertyType::String:
        // Length-prefixed (u32 byte count + raw bytes); SkipPropertyValue advances explicitly.
        return {"String", sizeof(std::string), 0, SchemaSupport::Always, SchemaSupport::Never,
                false};
    case duct::core::PropertyType::Float2:
        return {"Float2",
                sizeof(float) * 2U,
                sizeof(float) * 2U,
                SchemaSupport::Always,
                SchemaSupport::Never,
                false};
    case duct::core::PropertyType::Float3:
        return {"Float3",
                sizeof(float) * 3U,
                sizeof(float) * 3U,
                SchemaSupport::Always,
                SchemaSupport::Never,
                false};
    case duct::core::PropertyType::Float4:
        return {"Float4",
                sizeof(float) * 4U,
                sizeof(float) * 4U,
                SchemaSupport::Always,
                SchemaSupport::Never,
                false};
    case duct::core::PropertyType::Double2:
        return {"Double2", 0, 0, SchemaSupport::Never, SchemaSupport::Never, false};
    case duct::core::PropertyType::Double3:
        return {"Double3", 0, 0, SchemaSupport::Never, SchemaSupport::Never, false};
    case duct::core::PropertyType::Double4:
        return {"Double4", 0, 0, SchemaSupport::Never, SchemaSupport::Never, false};
    case duct::core::PropertyType::Quat:
        return {"Quat",
                sizeof(float) * 4U,
                sizeof(float) * 4U,
                SchemaSupport::Always,
                SchemaSupport::Never,
                false};
    case duct::core::PropertyType::EntityHandle:
        // Wire layout is PackEntityHandle's u64: low 32 bits index, high 32 bits generation.
        return {"EntityHandle",
                sizeof(duct::ecs::EntityHandle),
                8,
                SchemaSupport::NonPersistent,
                SchemaSupport::NonPersistent,
                true};
    case duct::core::PropertyType::ResourceHandle:
        return {"ResourceHandle", 0, 0, SchemaSupport::Never, SchemaSupport::Never, true};
    case duct::core::PropertyType::AssetId:
        return {"AssetId",
                sizeof(duct::core::AssetId),
                sizeof(duct::core::AssetId),
                SchemaSupport::Always,
                SchemaSupport::Never,
                false};
    case duct::core::PropertyType::SceneEntityId:
        return {"SceneEntityId",
                sizeof(duct::core::SceneEntityId),
                sizeof(duct::core::SceneEntityId),
                SchemaSupport::Always,
                SchemaSupport::Never,
                false};
    case duct::core::PropertyType::Enum:
        // Width follows the property's underlying storage (PropertyInfo::size).
        return {"Enum", 0, 0, SchemaSupport::Always, SchemaSupport::Always, false};
    case duct::core::PropertyType::Array:
        return {"Array",
                sizeof(std::vector<duct::core::AssetId>),
                0,
                SchemaSupport::Always,
                SchemaSupport::Never,
                false};
    }
    return {"Invalid"};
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

    const auto traits = CodecTraits(property.type);
    if (IsPersistentSchema(schemaKind) && traits.runtimeHandle) {
        return MakePropertyError(
            duct::ErrorCode::InvalidData, desc.typeName, property.name,
            "runtime handles are forbidden in Persistent serialization schemas");
    }

    if (!IsSupported(traits.codec, schemaKind)) {
        std::string message = "no binary serialization codec is available for PropertyType::";
        message += traits.name;
        return MakePropertyError(duct::ErrorCode::InvalidData, desc.typeName, property.name,
                                 message);
    }

    if (property.type == duct::core::PropertyType::Array &&
        property.elementType != duct::core::PropertyType::AssetId) {
        std::string message = "Array element type ";
        message += CodecTraits(property.elementType).name;
        message += " is not supported";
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
        const auto storageWidth = traits.decodedStorageWidth;
        if (storageWidth == 0 || property.size < storageWidth) {
            return MakePropertyError(duct::ErrorCode::InvalidData, desc.typeName, property.name,
                                     "property storage is smaller than the decoded value");
        }
    }

    switch (property.access.kind) {
    case duct::core::PropertyAccessKind::OffsetTrivialCopy:
        if (!IsSupported(traits.offsetTrivialCopy, schemaKind)) {
            std::string message = "OffsetTrivialCopy is not valid for PropertyType::";
            message += traits.name;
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
    return CodecTraits(type).wireWidth;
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
