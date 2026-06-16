#pragma once

#include "engine/core/error/result.h"
#include "engine/core/reflection/type_registry.h"
#include "engine/replication/replication_component_set.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace duct::replication {

/// One replicated reflected property.
///
/// `property` is a borrowed pointer into TypeRegistry-owned metadata. A schema
/// object must not outlive the TypeRegistry used to build it.
struct ReplicatedPropertySchema {
    const core::PropertyInfo* property = nullptr;
    std::string name;
    core::PropertyType type = core::PropertyType::Unknown;
    std::uint64_t enumHash = 0;
    std::uint32_t version = 1;
    std::size_t offset = 0;
    std::size_t storageSize = 0;
    std::uint32_t wireSize = 0;
};

/// One replicated component schema derived from reflection metadata.
///
/// Offsets and storage sizes are process-local and never written to wire. The
/// wire stream contains only type hash, schema hash, payload length, and values
/// encoded in this schema order.
struct ReplicatedComponentSchema {
    std::uint64_t typeHash = 0;
    std::string typeName;
    std::uint64_t schemaHash = 0;
    std::vector<ReplicatedPropertySchema> properties;
};

class ReplicationSchema {
public:
    ReplicationSchema() = default;
    explicit ReplicationSchema(std::vector<ReplicatedComponentSchema> components);

    [[nodiscard]] auto FindComponent(std::uint64_t typeHash) const
        -> const ReplicatedComponentSchema*;
    [[nodiscard]] auto Components() const noexcept
        -> std::span<const ReplicatedComponentSchema>;

private:
    std::vector<ReplicatedComponentSchema> components_;
};

[[nodiscard]] auto BuildReplicationSchema(const core::TypeRegistry& typeRegistry,
                                          const ReplicationComponentSet& componentSet)
    -> Result<ReplicationSchema>;

[[nodiscard]] auto ComputeSchemaHash(const ReplicatedComponentSchema& component)
    -> Result<std::uint64_t>;

} // namespace duct::replication
