#pragma once

#include "engine/core/error/result.h"
#include "engine/core/reflection/type_registry.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <utility>

namespace duct::serial::detail {

[[nodiscard]] inline auto MakeEnumRawValueError(std::string_view operation,
                                                std::string_view propertyName,
                                                std::string_view message) -> duct::Result<void> {
    std::string fullMessage;
    fullMessage.reserve(operation.size() + propertyName.size() + message.size() + 32U);
    fullMessage += operation;
    fullMessage += ": enum property '";
    fullMessage += propertyName;
    fullMessage += "': ";
    fullMessage += message;
    return duct::Result<void>::Err(duct::ErrorCode::InvalidData, std::move(fullMessage),
                                   duct::ErrorSubsystem::Serialization);
}

[[nodiscard]] inline auto ValidateRegisteredEnumRawValue(const duct::core::TypeRegistry& registry,
                                                         const duct::core::PropertyInfo& prop,
                                                         std::uint64_t rawValue,
                                                         std::string_view operation)
    -> duct::Result<void> {
    if (prop.enumHash == 0) {
        return MakeEnumRawValueError(operation, prop.name,
                                     "enumHash must not be 0 for PropertyType::Enum");
    }

    auto enumResult = registry.GetEnumType(prop.enumHash);
    if (enumResult.IsErr()) {
        return MakeEnumRawValueError(operation, prop.name, "enum metadata is not registered");
    }

    auto nameResult = enumResult.Unwrap().get().GetName(rawValue);
    if (nameResult.IsErr()) {
        return MakeEnumRawValueError(operation, prop.name, "enum raw value is not registered");
    }

    return duct::Result<void>::Ok();
}

} // namespace duct::serial::detail
