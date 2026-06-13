#include "engine/core/identity/asset_id.h"
#include "engine/core/identity/entity_handle.h"
#include "engine/core/identity/scene_entity_id.h"
#include "engine/serialization/binary_writer.h"
#include "engine/serialization/reflection_registry.h"
#include "engine/serialization/serialization_schema.h"

#include "../math/bench_utils.h"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <gtest/gtest.h>
#include <string>
#include <utility>
#include <vector>

static const bool kFlushEnvRegistered = [] {
    duct::bench::RegisterBenchmarkFlush();
    return true;
}();

namespace {

struct BenchPilotComponent {
    std::int32_t id = 0;
    float weight = 0.0F;
    duct::core::AssetId asset{};
    duct::core::SceneEntityId sceneEntity{};
    duct::ecs::EntityHandle runtimeOnly{};
};

constexpr std::string_view kBenchPilotTypeName = "duct::bench::serialization::BenchPilotComponent";
constexpr std::uint64_t kBenchPilotTypeHash = duct::core::StableTypeHash(kBenchPilotTypeName);

[[nodiscard]] auto MakeBenchPilotDesc() -> duct::core::ComponentTypeDesc {
    duct::core::ComponentTypeDesc desc;
    desc.typeHash = kBenchPilotTypeHash;
    desc.typeName = std::string{kBenchPilotTypeName};
    desc.hasStableTypeName = true;
    desc.size = sizeof(BenchPilotComponent);
    desc.alignment = alignof(BenchPilotComponent);
    desc.properties.reserve(5);

    desc.properties.push_back(duct::core::PropertyInfo{
        .name = "id",
        .offset = offsetof(BenchPilotComponent, id),
        .size = sizeof(BenchPilotComponent::id),
        .type = duct::core::PropertyType::Int32,
        .hints = duct::core::PropertyHints::None,
        .version = 1,
        .access = duct::core::MakePropertyAccessor<BenchPilotComponent, std::int32_t,
                                                   &BenchPilotComponent::id>(),
    });
    desc.properties.push_back(duct::core::PropertyInfo{
        .name = "weight",
        .offset = offsetof(BenchPilotComponent, weight),
        .size = sizeof(BenchPilotComponent::weight),
        .type = duct::core::PropertyType::Float32,
        .hints = duct::core::PropertyHints::None,
        .version = 1,
        .access = duct::core::MakePropertyAccessor<BenchPilotComponent, float,
                                                   &BenchPilotComponent::weight>(),
    });
    desc.properties.push_back(duct::core::PropertyInfo{
        .name = "asset",
        .offset = offsetof(BenchPilotComponent, asset),
        .size = sizeof(BenchPilotComponent::asset),
        .type = duct::core::PropertyType::AssetId,
        .hints = duct::core::PropertyHints::None,
        .version = 1,
        .access = duct::core::MakePropertyAccessor<BenchPilotComponent, duct::core::AssetId,
                                                   &BenchPilotComponent::asset>(),
    });
    desc.properties.push_back(duct::core::PropertyInfo{
        .name = "sceneEntity",
        .offset = offsetof(BenchPilotComponent, sceneEntity),
        .size = sizeof(BenchPilotComponent::sceneEntity),
        .type = duct::core::PropertyType::SceneEntityId,
        .hints = duct::core::PropertyHints::None,
        .version = 1,
        .access = duct::core::MakePropertyAccessor<BenchPilotComponent, duct::core::SceneEntityId,
                                                   &BenchPilotComponent::sceneEntity>(),
    });
    desc.properties.push_back(duct::core::PropertyInfo{
        .name = "runtimeOnly",
        .offset = offsetof(BenchPilotComponent, runtimeOnly),
        .size = sizeof(BenchPilotComponent::runtimeOnly),
        .type = duct::core::PropertyType::EntityHandle,
        .hints = duct::core::PropertyHints::Transient,
        .version = 1,
        .access = duct::core::MakePropertyAccessor<BenchPilotComponent, duct::ecs::EntityHandle,
                                                   &BenchPilotComponent::runtimeOnly>(),
    });

    return desc;
}

void AppendU32(std::vector<std::byte>& data, std::uint32_t value) {
    data.push_back(static_cast<std::byte>(value & 0xFFU));
    data.push_back(static_cast<std::byte>((value >> 8) & 0xFFU));
    data.push_back(static_cast<std::byte>((value >> 16) & 0xFFU));
    data.push_back(static_cast<std::byte>((value >> 24) & 0xFFU));
}

void AppendU64(std::vector<std::byte>& data, std::uint64_t value) {
    for (int i = 0; i < 8; ++i) {
        data.push_back(static_cast<std::byte>((value >> (i * 8)) & 0xFFU));
    }
}

void AppendFloat(std::vector<std::byte>& data, float value) {
    std::uint32_t bits = 0;
    std::memcpy(&bits, &value, sizeof(bits));
    AppendU32(data, bits);
}

[[nodiscard]] auto MakeWideDesc() -> duct::core::ComponentTypeDesc {
    duct::core::ComponentTypeDesc desc;
    desc.typeHash = duct::core::StableTypeHash("duct::bench::serialization::WideSchema");
    desc.typeName = "duct::bench::serialization::WideSchema";
    desc.hasStableTypeName = true;
    desc.size = sizeof(std::uint32_t) * 64U;
    desc.alignment = alignof(std::uint32_t);
    desc.properties.reserve(64);
    for (std::uint32_t i = 0; i < 64; ++i) {
        desc.properties.push_back({
            .name = "field" + std::to_string(i),
            .offset = sizeof(std::uint32_t) * static_cast<std::size_t>(i),
            .size = sizeof(std::uint32_t),
            .type = duct::core::PropertyType::Uint32,
            .hints = duct::core::PropertyHints::None,
            .version = 1,
            .access =
                duct::core::PropertyAccessor{
                    .kind = duct::core::PropertyAccessKind::OffsetTrivialCopy,
                },
        });
    }
    return desc;
}

} // namespace

TEST(SerializationReflectionMarshalBenchmark, RecordsTiming) {
    constexpr int kIterations = 2'000;
    constexpr int kValidationIterations = 100'000;
    constexpr std::size_t kBatches = 7;

    duct::core::TypeRegistry typeRegistry;
    duct::serial::ReflectionRegistry reflection(typeRegistry);
    ASSERT_TRUE(reflection.Register(MakeBenchPilotDesc()).IsOk());

    auto typeResult = typeRegistry.GetComponentType(kBenchPilotTypeHash);
    ASSERT_TRUE(typeResult.IsOk());
    const auto& typeDesc = typeResult.Unwrap().get();

    BenchPilotComponent component;
    component.id = 123;
    component.weight = 4.5F;
    component.asset = duct::core::AssetId{10, 20};
    component.sceneEntity = duct::core::SceneEntityId{30, 40};
    component.runtimeOnly = duct::ecs::EntityHandle{50, 60};

    bool benchmarkFailed = false;
    const char* failureMessage = nullptr;

    {
        const auto summary = duct::bench::Measure<kBatches>(kIterations, [&](int iterations) {
            double checksum = 0.0;
            for (int i = 0; i < iterations; ++i) {
                duct::serial::BinaryWriter writer(typeRegistry);
                writer.BeginDocument();
                auto writeResult = writer.WriteObject(&component, kBenchPilotTypeHash);
                if (writeResult.IsErr()) {
                    benchmarkFailed = true;
                    failureMessage = "reflection marshal failed";
                    break;
                }
                auto dataResult = writer.EndDocument();
                if (dataResult.IsErr()) {
                    benchmarkFailed = true;
                    failureMessage = "reflection marshal finalization failed";
                    break;
                }
                const auto data = std::move(dataResult).Unwrap();
                checksum += static_cast<double>(data.size());
            }
            return checksum;
        });
        ASSERT_FALSE(benchmarkFailed) << failureMessage;
        duct::bench::PrintResult("reflect marshal", summary);
        duct::bench::Record("reflection marshal", "serialization", summary, kIterations);
    }

    {
        const auto summary = duct::bench::Measure<kBatches>(kIterations, [&](int iterations) {
            double checksum = 0.0;
            std::vector<std::byte> data;
            data.reserve(40);
            for (int i = 0; i < iterations; ++i) {
                data.clear();
                AppendU32(data, static_cast<std::uint32_t>(component.id));
                AppendFloat(data, component.weight);
                AppendU64(data, component.asset.hi);
                AppendU64(data, component.asset.lo);
                AppendU64(data, component.sceneEntity.hi);
                AppendU64(data, component.sceneEntity.lo);
                checksum += static_cast<double>(data.size());
            }
            return checksum;
        });
        duct::bench::PrintResult("manual marshal", summary);
        duct::bench::Record("manual marshal", "serialization", summary, kIterations);
    }

    {
        const auto summary =
            duct::bench::Measure<kBatches>(kValidationIterations, [&](int iterations) {
                double checksum = 0.0;
                for (int i = 0; i < iterations; ++i) {
                    auto result = duct::serial::ValidateSerializationSchema(
                        typeDesc, duct::serial::SerializationSchemaKind::Persistent);
                    if (result.IsErr()) {
                        benchmarkFailed = true;
                        failureMessage = "schema validation failed";
                        break;
                    }
                    checksum += static_cast<double>(typeDesc.properties.size());
                }
                return checksum;
            });
        ASSERT_FALSE(benchmarkFailed) << failureMessage;
        duct::bench::PrintResult("schema check", summary);
        duct::bench::Record("schema validation", "serialization", summary, kValidationIterations);
    }

    {
        const auto summary =
            duct::bench::Measure<kBatches>(kValidationIterations, [&](int iterations) {
                double checksum = 0.0;
                for (int i = 0; i < iterations; ++i) {
                    auto result = typeRegistry.ValidateStoredTypeIdentity(kBenchPilotTypeHash,
                                                                          kBenchPilotTypeName);
                    if (result.IsErr()) {
                        benchmarkFailed = true;
                        failureMessage = "type-name cross-check failed";
                        break;
                    }
                    checksum += static_cast<double>(kBenchPilotTypeHash & 0xFFFFU);
                }
                return checksum;
            });
        ASSERT_FALSE(benchmarkFailed) << failureMessage;
        duct::bench::PrintResult("type check", summary);
        duct::bench::Record("type-name cross-check", "serialization", summary,
                            kValidationIterations);
    }

    {
        const auto wideDesc = MakeWideDesc();
        const auto summary =
            duct::bench::Measure<kBatches>(kValidationIterations, [&](int iterations) {
                double checksum = 0.0;
                for (int i = 0; i < iterations; ++i) {
                    auto result = duct::serial::ValidateSerializationSchema(
                        wideDesc, duct::serial::SerializationSchemaKind::Persistent);
                    if (result.IsErr()) {
                        benchmarkFailed = true;
                        failureMessage = "wide whitelist validation failed";
                        break;
                    }
                    checksum += static_cast<double>(wideDesc.properties.size());
                }
                return checksum;
            });
        ASSERT_FALSE(benchmarkFailed) << failureMessage;
        duct::bench::PrintResult("whitelist", summary);
        duct::bench::Record("persistent whitelist validation", "serialization", summary,
                            kValidationIterations);
    }
}
