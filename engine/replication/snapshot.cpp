#include "engine/replication/snapshot.h"

#include "engine/replication/replication_wire.h"

namespace duct::replication {

auto EncodeSnapshot(const SnapshotPayload& snapshot) -> Result<std::vector<std::byte>> {
    networking::PacketWriter writer;
    if (auto result = WriteHeader(writer, PacketKind::Snapshot); result.IsErr()) {
        return Result<std::vector<std::byte>>::Err(std::move(result).TakeError());
    }
    if (auto result = writer.WriteU64(snapshot.tick.Value()); result.IsErr()) {
        return Result<std::vector<std::byte>>::Err(std::move(result).TakeError());
    }
    if (auto result = CheckCountFitsU32(snapshot.entities.size(), "Snapshot entity");
        result.IsErr()) {
        return Result<std::vector<std::byte>>::Err(std::move(result).TakeError());
    }
    if (auto result = writer.WriteU32(static_cast<std::uint32_t>(snapshot.entities.size()));
        result.IsErr()) {
        return Result<std::vector<std::byte>>::Err(std::move(result).TakeError());
    }

    for (const auto& entity : snapshot.entities) {
        if (auto result = WriteNetworkEntityId(writer, entity.networkId); result.IsErr()) {
            return Result<std::vector<std::byte>>::Err(std::move(result).TakeError());
        }
        if (auto result = CheckCountFitsU32(entity.components.size(), "Snapshot component");
            result.IsErr()) {
            return Result<std::vector<std::byte>>::Err(std::move(result).TakeError());
        }
        if (auto result = writer.WriteU32(static_cast<std::uint32_t>(entity.components.size()));
            result.IsErr()) {
            return Result<std::vector<std::byte>>::Err(std::move(result).TakeError());
        }
        for (const auto& component : entity.components) {
            if (auto result = writer.WriteU64(component.typeHash); result.IsErr()) {
                return Result<std::vector<std::byte>>::Err(std::move(result).TakeError());
            }
            if (auto result = writer.WriteU64(component.schemaHash); result.IsErr()) {
                return Result<std::vector<std::byte>>::Err(std::move(result).TakeError());
            }
            if (auto result = CheckCountFitsU32(component.payload.size(), "Snapshot payload byte");
                result.IsErr()) {
                return Result<std::vector<std::byte>>::Err(std::move(result).TakeError());
            }
            if (auto result = writer.WriteU32(static_cast<std::uint32_t>(component.payload.size()));
                result.IsErr()) {
                return Result<std::vector<std::byte>>::Err(std::move(result).TakeError());
            }
            if (auto result = writer.WriteBytes(component.payload); result.IsErr()) {
                return Result<std::vector<std::byte>>::Err(std::move(result).TakeError());
            }
        }
    }

    auto bytes = writer.Bytes();
    return Result<std::vector<std::byte>>::Ok(std::vector<std::byte>{bytes.begin(), bytes.end()});
}

auto DecodeSnapshot(std::span<const std::byte> bytes) -> Result<SnapshotPayload> {
    if (auto sizeCheck = ValidatePacketSize(bytes.size(), "Snapshot packet"); sizeCheck.IsErr()) {
        return Result<SnapshotPayload>::Err(std::move(sizeCheck).TakeError());
    }

    networking::PacketReader reader(bytes);
    auto kindResult = ReadHeader(reader);
    if (kindResult.IsErr()) {
        return Result<SnapshotPayload>::Err(std::move(kindResult).TakeError());
    }
    if (kindResult.Unwrap() != PacketKind::Snapshot) {
        return Result<SnapshotPayload>::Err(ErrorCode::InvalidData, "Expected snapshot packet",
                                            duct::ErrorSubsystem::Networking);
    }

    auto tickResult = reader.ReadU64();
    if (tickResult.IsErr()) {
        return Result<SnapshotPayload>::Err(std::move(tickResult).TakeError());
    }
    auto entityCountResult = reader.ReadU32();
    if (entityCountResult.IsErr()) {
        return Result<SnapshotPayload>::Err(std::move(entityCountResult).TakeError());
    }

    SnapshotPayload snapshot;
    snapshot.tick = networking::NetworkTick{tickResult.Unwrap()};
    const auto entityCount = entityCountResult.Unwrap();
    auto entityCountValidation =
        ValidateCountFitsRemaining(reader, entityCount, 8, "Snapshot entity");
    if (entityCountValidation.IsErr()) {
        return Result<SnapshotPayload>::Err(std::move(entityCountValidation).TakeError());
    }
    snapshot.entities.reserve(entityCount);

    for (std::uint32_t entityIndex = 0; entityIndex < entityCount; ++entityIndex) {
        auto networkId = ReadNetworkEntityId(reader);
        if (networkId.IsErr()) {
            return Result<SnapshotPayload>::Err(std::move(networkId).TakeError());
        }
        auto componentCount = reader.ReadU32();
        if (componentCount.IsErr()) {
            return Result<SnapshotPayload>::Err(std::move(componentCount).TakeError());
        }

        SnapshotEntityPayload entity;
        entity.networkId = networkId.Unwrap();
        const auto componentCountValue = componentCount.Unwrap();
        auto componentCountValidation =
            ValidateCountFitsRemaining(reader, componentCountValue, 20, "Snapshot component");
        if (componentCountValidation.IsErr()) {
            return Result<SnapshotPayload>::Err(std::move(componentCountValidation).TakeError());
        }
        entity.components.reserve(componentCountValue);
        for (std::uint32_t componentIndex = 0; componentIndex < componentCountValue;
             ++componentIndex) {
            auto typeHash = reader.ReadU64();
            if (typeHash.IsErr()) {
                return Result<SnapshotPayload>::Err(std::move(typeHash).TakeError());
            }
            auto schemaHash = reader.ReadU64();
            if (schemaHash.IsErr()) {
                return Result<SnapshotPayload>::Err(std::move(schemaHash).TakeError());
            }
            auto payloadSize = reader.ReadU32();
            if (payloadSize.IsErr()) {
                return Result<SnapshotPayload>::Err(std::move(payloadSize).TakeError());
            }
            auto payloadBytes = reader.ReadBytes(payloadSize.Unwrap());
            if (payloadBytes.IsErr()) {
                return Result<SnapshotPayload>::Err(std::move(payloadBytes).TakeError());
            }
            auto payloadSpan = payloadBytes.Unwrap();
            entity.components.push_back(SnapshotComponentPayload{
                .typeHash = typeHash.Unwrap(),
                .schemaHash = schemaHash.Unwrap(),
                .payload = std::vector<std::byte>{payloadSpan.begin(), payloadSpan.end()},
            });
        }
        snapshot.entities.push_back(std::move(entity));
    }

    if (auto endCheck = ValidateAtEnd(reader, "Snapshot packet"); endCheck.IsErr()) {
        return Result<SnapshotPayload>::Err(std::move(endCheck).TakeError());
    }
    return Result<SnapshotPayload>::Ok(std::move(snapshot));
}

} // namespace duct::replication
