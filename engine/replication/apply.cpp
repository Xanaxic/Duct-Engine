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

/// One component's decoded values plus the borrowed client instance they will be
/// written into during the commit phase. Instances are resolved in staging and
/// stay valid until the first structural mutation of the client World: staging
/// never mutates, and the commit write loop only stores values through the view
/// without changing World structure. The dirty-marking loop that follows no
/// longer touches the view, it uses only `entity`.
struct StagedComponentWrite {
    ecs::EntityHandle entity;
    ecs::MutableComponentInstanceView instance;
    std::vector<DecodedPropertyValue> values;
    bool markTransformDirty = false;
};

[[nodiscard]] auto DecodeComponentPayload(const ReplicatedComponentSchema& componentSchema,
                                          std::span<const std::byte> payload)
    -> Result<std::vector<DecodedPropertyValue>> {
    std::size_t expectedSize = 0;
    for (const auto& propertySchema : componentSchema.properties) {
        if (propertySchema.property == nullptr) {
            return Result<std::vector<DecodedPropertyValue>>::Err(
                ErrorCode::InvalidData, "Replication schema property pointer is null",
                duct::ErrorSubsystem::Networking);
        }
        expectedSize += propertySchema.wireSize;
    }
    if (payload.size() != expectedSize) {
        return Result<std::vector<DecodedPropertyValue>>::Err(
            ErrorCode::InvalidData, "Snapshot component payload size does not match schema",
            duct::ErrorSubsystem::Networking);
    }

    networking::PacketReader payloadReader(payload);
    std::vector<DecodedPropertyValue> values;
    values.reserve(componentSchema.properties.size());
    for (const auto& propertySchema : componentSchema.properties) {
        auto storageResult =
            DecodeValue(payloadReader, propertySchema.type, propertySchema.storageSize);
        if (storageResult.IsErr()) {
            return Result<std::vector<DecodedPropertyValue>>::Err(
                std::move(storageResult).TakeError());
        }
        values.push_back(DecodedPropertyValue{
            .property = propertySchema.property,
            .storage = storageResult.Unwrap(),
        });
    }

    if (!payloadReader.AtEnd()) {
        return Result<std::vector<DecodedPropertyValue>>::Err(
            ErrorCode::InvalidData, "Snapshot component payload has trailing bytes",
            duct::ErrorSubsystem::Networking);
    }
    return Result<std::vector<DecodedPropertyValue>>::Ok(std::move(values));
}

} // namespace

auto ApplySnapshot(std::span<const std::byte> bytes, ecs::World& clientWorld, const Schema& schema,
                   const ComponentSet& componentSet, const IdMap& idMap) -> Result<void> {
    auto snapshotResult = DecodeSnapshot(bytes);
    if (snapshotResult.IsErr()) {
        return Result<void>::Err(std::move(snapshotResult).TakeError());
    }

    // Phase 1 — resolve and decode into staging without writing any component
    // value. Every packet-level failure (unknown network id, unknown type hash,
    // schema hash mismatch, bad payload, missing component, invalid Transform
    // dirty target) is decided here, so a failed apply leaves the client world
    // exactly as it was instead of half-applying earlier entities or components.
    std::vector<StagedComponentWrite> stagedWrites;
    for (const auto& entityPayload : snapshotResult.Unwrap().entities) {
        auto entityResult = idMap.Resolve(entityPayload.networkId);
        if (entityResult.IsErr()) {
            return Result<void>::Err(std::move(entityResult).TakeError());
        }
        const ecs::EntityHandle entity = entityResult.Unwrap();

        for (const auto& componentPayload : entityPayload.components) {
            const auto* componentSchema = schema.FindComponent(componentPayload.typeHash);
            if (componentSchema == nullptr) {
                return Result<void>::Err(ErrorCode::ComponentTypeNotFound,
                                         "Snapshot component type is not in local schema",
                                         duct::ErrorSubsystem::Networking);
            }
            if (componentSchema->schemaHash != componentPayload.schemaHash) {
                return Result<void>::Err(ErrorCode::InvalidData,
                                         "Snapshot component schema hash mismatch",
                                         duct::ErrorSubsystem::Networking);
            }

            auto decodedValues = DecodeComponentPayload(*componentSchema, componentPayload.payload);
            if (decodedValues.IsErr()) {
                return Result<void>::Err(std::move(decodedValues).TakeError());
            }

            auto instanceResult =
                componentSet.GetMutableInstance(clientWorld, entity, componentPayload.typeHash);
            if (instanceResult.IsErr()) {
                return Result<void>::Err(std::move(instanceResult).TakeError());
            }
            auto instance = instanceResult.Unwrap();
            if (!instance.IsPresent()) {
                return Result<void>::Err(ErrorCode::ComponentRequired,
                                         "Replicated component is missing on client entity",
                                         duct::ErrorSubsystem::Networking);
            }

            // Commit calls scene::MarkTransformDirty for this write. Establish
            // its target precondition here, while staging is still write-free,
            // so the commit phase cannot fail on the Transform pilot path.
            const bool markTransformDirty =
                componentPayload.typeHash == scene::Transform::StaticTypeHash();
            if (markTransformDirty) {
                auto dirtyTargetResult = scene::ValidateTransformDirtyTarget(clientWorld, entity);
                if (dirtyTargetResult.IsErr()) {
                    return Result<void>::Err(std::move(dirtyTargetResult).TakeError());
                }
            }

            stagedWrites.push_back(StagedComponentWrite{
                .entity = entity,
                .instance = instance,
                .values = std::move(decodedValues).Unwrap(),
                .markTransformDirty = markTransformDirty,
            });
        }
    }

    // Phase 2 — commit the fully staged packet. All values are written before
    // any dirty mark, so the cached instance views are used only for value
    // writes, which do not change World structure and leave every other cached
    // view valid. The dirty-marking loop afterwards no longer touches those
    // views: it needs only the staged entity handles.
    for (const auto& staged : stagedWrites) {
        for (const auto& value : staged.values) {
            auto setResult =
                value.property->SetRawValue(staged.instance.instance, value.storage.data());
            if (setResult.IsErr()) {
                return Result<void>::Err(std::move(setResult).TakeError());
            }
        }
    }

    for (const auto& staged : stagedWrites) {
        if (!staged.markTransformDirty) {
            continue;
        }
        // This is the client-side dirty protocol closure: replicated Transform
        // writes are invisible to render matrices until the entity is queued for
        // ComputeWorldTransforms. The target was validated in staging, so this
        // cannot fail on the Transform pilot path.
        auto dirtyResult = scene::MarkTransformDirty(clientWorld, staged.entity);
        if (dirtyResult.IsErr()) {
            return dirtyResult;
        }
    }

    return Result<void>::Ok();
}

} // namespace duct::replication
