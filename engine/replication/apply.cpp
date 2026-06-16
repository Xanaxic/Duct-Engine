#include "engine/replication/apply.h"

#include "engine/networking/packet_reader.h"
#include "engine/replication/replication_value_codec.h"
#include "engine/replication/snapshot.h"
#include "engine/scene/components/transform.h"
#include "engine/scene/transform_dirty.h"

#include <string>
#include <vector>

namespace duct::replication {

namespace {

struct DecodedPropertyValue {
    const core::PropertyInfo* property = nullptr;
    std::vector<std::byte> storage;
};

[[nodiscard]] auto DecodeComponentPayload(const ReplicatedComponentSchema& componentSchema,
                                          std::span<const std::byte> payload)
    -> Result<std::vector<DecodedPropertyValue>> {
    std::size_t expectedSize = 0;
    for (const auto& propertySchema : componentSchema.properties) {
        if (propertySchema.property == nullptr) {
            return Result<std::vector<DecodedPropertyValue>>::Err(
                ErrorCode::InvalidData, "Replication schema property pointer is null");
        }
        expectedSize += propertySchema.wireSize;
    }
    if (payload.size() != expectedSize) {
        return Result<std::vector<DecodedPropertyValue>>::Err(
            ErrorCode::InvalidData, "Snapshot component payload size does not match schema");
    }

    networking::PacketReader payloadReader(payload);
    std::vector<DecodedPropertyValue> values;
    values.reserve(componentSchema.properties.size());
    for (const auto& propertySchema : componentSchema.properties) {
        auto storageResult = DecodeReplicatedValue(payloadReader,
                                                   propertySchema.type,
                                                   propertySchema.storageSize);
        if (storageResult.IsErr()) {
            return Result<std::vector<DecodedPropertyValue>>::Err(
                storageResult.GetError(), std::string(storageResult.GetMessage()));
        }
        values.push_back(DecodedPropertyValue{
            .property = propertySchema.property,
            .storage = storageResult.Unwrap(),
        });
    }

    if (!payloadReader.AtEnd()) {
        return Result<std::vector<DecodedPropertyValue>>::Err(
            ErrorCode::InvalidData, "Snapshot component payload has trailing bytes");
    }
    return Result<std::vector<DecodedPropertyValue>>::Ok(std::move(values));
}

} // namespace

auto ApplySnapshot(std::span<const std::byte> bytes,
                   ecs::World& clientWorld,
                   const ReplicationSchema& schema,
                   const ReplicationComponentSet& componentSet,
                   const ReplicationIdMap& idMap) -> Result<void> {
    auto snapshotResult = DecodeSnapshot(bytes);
    if (snapshotResult.IsErr()) {
        return Result<void>::Err(snapshotResult.GetError(),
                                 std::string(snapshotResult.GetMessage()));
    }

    for (const auto& entityPayload : snapshotResult.Unwrap().entities) {
        auto entityResult = idMap.Resolve(entityPayload.networkId);
        if (entityResult.IsErr()) {
            return Result<void>::Err(entityResult.GetError(),
                                     std::string(entityResult.GetMessage()));
        }
        const ecs::EntityHandle entity = entityResult.Unwrap();

        for (const auto& componentPayload : entityPayload.components) {
            const auto* componentSchema = schema.FindComponent(componentPayload.typeHash);
            if (componentSchema == nullptr) {
                return Result<void>::Err(ErrorCode::ComponentTypeNotFound,
                                         "Snapshot component type is not in local schema");
            }
            if (componentSchema->schemaHash != componentPayload.schemaHash) {
                return Result<void>::Err(ErrorCode::InvalidData,
                                         "Snapshot component schema hash mismatch");
            }

            auto decodedValues = DecodeComponentPayload(*componentSchema, componentPayload.payload);
            if (decodedValues.IsErr()) {
                return Result<void>::Err(decodedValues.GetError(),
                                         std::string(decodedValues.GetMessage()));
            }

            auto instanceResult = componentSet.GetMutableInstance(
                clientWorld, entity, componentPayload.typeHash);
            if (instanceResult.IsErr()) {
                return Result<void>::Err(instanceResult.GetError(),
                                         std::string(instanceResult.GetMessage()));
            }
            auto instance = instanceResult.Unwrap();
            if (!instance.IsPresent()) {
                return Result<void>::Err(ErrorCode::ComponentRequired,
                                         "Replicated component is missing on client entity");
            }

            for (const auto& value : decodedValues.Unwrap()) {
                auto setResult = value.property->SetRawValue(instance.instance,
                                                             value.storage.data());
                if (setResult.IsErr()) {
                    return Result<void>::Err(setResult.GetError(),
                                             std::string(setResult.GetMessage()));
                }
            }

            if (componentPayload.typeHash == scene::Transform::StaticTypeHash()) {
                // This is the client-side dirty protocol closure: replicated
                // Transform writes are invisible to render matrices until the
                // entity is queued for ComputeWorldTransforms.
                auto dirtyResult = scene::MarkTransformDirty(clientWorld, entity);
                if (dirtyResult.IsErr()) {
                    return dirtyResult;
                }
            }
        }
    }

    return Result<void>::Ok();
}

} // namespace duct::replication
