#include "engine/replication/replication_schema.h"

#include "engine/core/hash/stable_type_hash.h"
#include "engine/replication/replication_value_codec.h"

#include <algorithm>
#include <iomanip>
#include <sstream>
#include <string>
#include <utility>

namespace duct::replication {

namespace {

[[nodiscard]] auto Hex(std::uint64_t value) -> std::string {
    std::ostringstream stream;
    stream << "0x" << std::hex << std::nouppercase << value;
    return stream.str();
}

[[nodiscard]] auto HasReplicatedProperty(const core::ComponentTypeDesc& desc) noexcept -> bool {
    return std::any_of(desc.properties.begin(), desc.properties.end(),
                       [](const core::PropertyInfo& property) {
                           return property.HasHint(core::PropertyHints::Replicated);
                       });
}

[[nodiscard]] auto MissingRegistrationError(const core::ComponentTypeDesc& desc) -> Result<Schema> {
    return Result<Schema>::Err(
        ErrorCode::ComponentTypeNotFound,
        "TypeRegistry contains Replicated properties for unregistered component '" + desc.typeName +
            "' (typeHash=" + Hex(desc.typeHash) + ")",
        duct::ErrorSubsystem::Networking);
}

} // namespace

Schema::Schema(std::vector<ReplicatedComponentSchema> components)
    : components_(std::move(components)) {}

auto Schema::FindComponent(std::uint64_t typeHash) const -> const ReplicatedComponentSchema* {
    auto it = std::find_if(components_.begin(), components_.end(),
                           [typeHash](const ReplicatedComponentSchema& component) {
                               return component.typeHash == typeHash;
                           });
    return it == components_.end() ? nullptr : &*it;
}

auto Schema::Components() const noexcept -> std::span<const ReplicatedComponentSchema> {
    return components_;
}

auto ComputeSchemaHash(const ReplicatedComponentSchema& component) -> Result<std::uint64_t> {
    std::ostringstream canonical;
    canonical << "type=" << Hex(component.typeHash) << "|count=" << component.properties.size()
              << "|";

    for (const auto& property : component.properties) {
        if (property.name.empty()) {
            return Result<std::uint64_t>::Err(ErrorCode::InvalidData,
                                              "Replication schema property name is empty",
                                              duct::ErrorSubsystem::Networking);
        }
        canonical << property.name << ":" << static_cast<int>(property.type) << ":"
                  << property.wireSize << ":" << Hex(property.enumHash) << ":" << property.version
                  << ";";
    }

    return Result<std::uint64_t>::Ok(core::StableTypeHash(canonical.str()));
}

auto BuildSchema(const core::TypeRegistry& typeRegistry, const ComponentSet& componentSet)
    -> Result<Schema> {
    if (componentSet.RegisteredTypeHashes().empty()) {
        const core::ComponentTypeDesc* missingRegistration = nullptr;
        typeRegistry.ForEachComponent([&](const core::ComponentTypeDesc& desc) {
            if (missingRegistration == nullptr && HasReplicatedProperty(desc)) {
                missingRegistration = &desc;
            }
        });
        if (missingRegistration != nullptr) {
            return MissingRegistrationError(*missingRegistration);
        }
        return Result<Schema>::Err(ErrorCode::InvalidData,
                                   "Replication schema requires at least one registered component",
                                   duct::ErrorSubsystem::Networking);
    }

    std::vector<ReplicatedComponentSchema> components;

    for (const std::uint64_t typeHash : componentSet.RegisteredTypeHashes()) {
        auto descResult = typeRegistry.GetComponentType(typeHash);
        if (descResult.IsErr()) {
            return Result<Schema>::Err(
                ErrorCode::ComponentTypeNotFound,
                "Replication schema registered component type is missing from TypeRegistry",
                duct::ErrorSubsystem::Networking);
        }

        const auto& desc = descResult.Unwrap().get();
        ReplicatedComponentSchema component;
        component.typeHash = desc.typeHash;
        component.typeName = desc.typeName;

        for (const auto& property : desc.properties) {
            if (!property.HasHint(core::PropertyHints::Replicated)) {
                continue;
            }

            const bool hasWriteAccess =
                property.access.kind == core::PropertyAccessKind::OffsetTrivialCopy ||
                (property.access.kind == core::PropertyAccessKind::Callback &&
                 property.access.setter != nullptr);
            if (!property.CanWrite() || !hasWriteAccess) {
                return Result<Schema>::Err(
                    ErrorCode::InvalidData,
                    "Replicated property must be writable: " + std::string(desc.typeName) + "." +
                        std::string(property.name),
                    duct::ErrorSubsystem::Networking);
            }

            auto wireSize = GetWireSize(property.type);
            if (wireSize.IsErr()) {
                return Result<Schema>::Err(std::move(wireSize).TakeError());
            }

            component.properties.push_back(ReplicatedPropertySchema{
                .property = &property,
                .name = property.name,
                .type = property.type,
                .enumHash = property.enumHash,
                .version = property.version,
                .offset = property.offset,
                .storageSize = property.size,
                .wireSize = wireSize.Unwrap(),
            });
        }

        if (component.properties.empty()) {
            return Result<Schema>::Err(
                ErrorCode::InvalidData,
                "Registered replication component has no Replicated properties",
                duct::ErrorSubsystem::Networking);
        }

        auto hashResult = ComputeSchemaHash(component);
        if (hashResult.IsErr()) {
            return Result<Schema>::Err(std::move(hashResult).TakeError());
        }
        component.schemaHash = hashResult.Unwrap();
        components.push_back(std::move(component));
    }

    const core::ComponentTypeDesc* missingRegistration = nullptr;
    typeRegistry.ForEachComponent([&](const core::ComponentTypeDesc& desc) {
        if (missingRegistration == nullptr && HasReplicatedProperty(desc) &&
            !componentSet.Contains(desc.typeHash)) {
            missingRegistration = &desc;
        }
    });
    if (missingRegistration != nullptr) {
        return MissingRegistrationError(*missingRegistration);
    }

    return Result<Schema>::Ok(Schema{std::move(components)});
}

} // namespace duct::replication
