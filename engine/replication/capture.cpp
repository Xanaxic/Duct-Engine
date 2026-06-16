#include "engine/replication/capture.h"

#include "engine/replication/replication_value_codec.h"

#include <string>

namespace duct::replication {

auto CaptureSnapshot(const ecs::World& world,
                     const ReplicationSchema& schema,
                     const ReplicationComponentSet& componentSet,
                     const ReplicationIdMap& idMap,
                     networking::NetworkTick tick) -> Result<SnapshotPayload> {
    SnapshotPayload snapshot;
    snapshot.tick = tick;

    for (const auto& mapped : idMap.Entries()) {
        SnapshotEntityPayload entityPayload;
        entityPayload.networkId = mapped.networkId;

        for (const auto& componentSchema : schema.Components()) {
            auto instanceResult = componentSet.GetReadOnlyInstance(
                world, mapped.entity, componentSchema.typeHash);
            if (instanceResult.IsErr()) {
                return Result<SnapshotPayload>::Err(instanceResult.GetError(),
                                                    std::string(instanceResult.GetMessage()));
            }

            auto instance = instanceResult.Unwrap();
            if (!instance.IsPresent()) {
                continue;
            }

            networking::PacketWriter payloadWriter;
            for (const auto& propertySchema : componentSchema.properties) {
                if (propertySchema.property == nullptr) {
                    return Result<SnapshotPayload>::Err(
                        ErrorCode::InvalidData,
                        "Replication schema property pointer is null");
                }
                std::vector<std::byte> storage(propertySchema.storageSize);
                auto copyResult = propertySchema.property->CopyValue(instance.instance,
                                                                     storage.data());
                if (copyResult.IsErr()) {
                    return Result<SnapshotPayload>::Err(copyResult.GetError(),
                                                        std::string(copyResult.GetMessage()));
                }
                auto encodeResult = EncodeReplicatedValue(payloadWriter,
                                                          propertySchema.type,
                                                          storage);
                if (encodeResult.IsErr()) {
                    return Result<SnapshotPayload>::Err(
                        encodeResult.GetError(), std::string(encodeResult.GetMessage()));
                }
            }

            auto payloadBytes = payloadWriter.Bytes();
            entityPayload.components.push_back(SnapshotComponentPayload{
                .typeHash = componentSchema.typeHash,
                .schemaHash = componentSchema.schemaHash,
                .payload = std::vector<std::byte>{payloadBytes.begin(), payloadBytes.end()},
            });
        }

        if (!entityPayload.components.empty()) {
            snapshot.entities.push_back(std::move(entityPayload));
        }
    }

    return Result<SnapshotPayload>::Ok(std::move(snapshot));
}

} // namespace duct::replication
