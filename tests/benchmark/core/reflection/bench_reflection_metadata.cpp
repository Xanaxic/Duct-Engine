#include "engine/core/hash/stable_type_hash.h"
#include "engine/core/reflection/type_registry.h"

#include "../../math/bench_utils.h"

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

static const bool kFlushEnvRegistered = [] {
    duct::bench::RegisterBenchmarkFlush();
    return true;
}();

namespace {

struct PodComponent {
    int count = 1;
    float scale = 1.0F;
};

struct TextComponent {
    std::string label = "initial";
};

[[nodiscard]] auto MakeCountProperty() -> duct::core::PropertyInfo {
    return duct::core::PropertyInfo{
        .name = "count",
        .offset = offsetof(PodComponent, count),
        .size = sizeof(PodComponent::count),
        .type = duct::core::PropertyType::Int32,
        .hints = duct::core::PropertyHints::None,
        .access = duct::core::MakePropertyAccessor<PodComponent, int, &PodComponent::count>(),
    };
}

[[nodiscard]] auto MakeLabelProperty() -> duct::core::PropertyInfo {
    return duct::core::PropertyInfo{
        .name = "label",
        .offset = 0,
        .size = sizeof(TextComponent::label),
        .type = duct::core::PropertyType::String,
        .hints = duct::core::PropertyHints::None,
        .access =
            duct::core::MakePropertyAccessor<TextComponent, std::string, &TextComponent::label>(),
    };
}

[[nodiscard]] auto MakeDesc(std::uint64_t hash, std::string name) -> duct::core::ComponentTypeDesc {
    return duct::core::ComponentTypeDesc{
        .typeHash = hash,
        .typeName = std::move(name),
        .size = sizeof(PodComponent),
        .alignment = alignof(PodComponent),
        .properties = {MakeCountProperty()},
    };
}

} // namespace

TEST(CoreReflectionMetadataBenchmark, RecordsTiming) {
    constexpr int kIterations = 100'000;
    constexpr int kRegistrationIterations = 2'000;
    constexpr std::size_t kBatches = 7;

    const auto countProperty = MakeCountProperty();
    const auto labelProperty = MakeLabelProperty();
    bool benchmarkFailed = false;
    const char* failureMessage = nullptr;

    {
        PodComponent component;
        const auto summary = duct::bench::Measure<kBatches>(kIterations, [&](int iterations) {
            double checksum = 0.0;
            for (int i = 0; i < iterations; ++i) {
                auto value = countProperty.GetValue<int>(&component);
                if (value.IsErr()) {
                    benchmarkFailed = true;
                    failureMessage = "property offset get failed";
                    break;
                }
                checksum += static_cast<double>(value.Unwrap());
            }
            return checksum;
        });
        ASSERT_FALSE(benchmarkFailed) << failureMessage;
        duct::bench::PrintResult("prop get", summary);
        duct::bench::Record("property offset get", "core-reflection", summary, kIterations);
    }

    {
        TextComponent component;
        const std::string value = "updated";
        const auto summary = duct::bench::Measure<kBatches>(kIterations, [&](int iterations) {
            double checksum = 0.0;
            for (int i = 0; i < iterations; ++i) {
                auto setResult = labelProperty.SetValue<std::string>(&component, value);
                if (setResult.IsErr()) {
                    benchmarkFailed = true;
                    failureMessage = "property callback set failed";
                    break;
                }
                checksum += static_cast<double>(component.label.size());
            }
            return checksum;
        });
        ASSERT_FALSE(benchmarkFailed) << failureMessage;
        duct::bench::PrintResult("prop set", summary);
        duct::bench::Record("property callback set", "core-reflection", summary, kIterations);
    }

    {
        duct::core::TypeRegistry registry;
        constexpr int kTypeCount = 256;
        for (int i = 0; i < kTypeCount; ++i) {
            const std::string name = "bench::Component" + std::to_string(i);
            ASSERT_TRUE(registry.RegisterComponent(MakeDesc(duct::core::StableTypeHash(name), name))
                            .IsOk());
        }

        std::vector<std::uint64_t> hashes;
        hashes.reserve(kTypeCount);
        for (int i = 0; i < kTypeCount; ++i) {
            const std::string name = "bench::Component" + std::to_string(i);
            hashes.push_back(duct::core::StableTypeHash(name));
        }

        const auto summary = duct::bench::Measure<kBatches>(kIterations, [&](int iterations) {
            double checksum = 0.0;
            for (int i = 0; i < iterations; ++i) {
                auto type =
                    registry.GetComponentType(hashes[static_cast<std::size_t>(i % kTypeCount)]);
                if (type.IsErr()) {
                    benchmarkFailed = true;
                    failureMessage = "type registry hash lookup failed";
                    break;
                }
                checksum += static_cast<double>(type.Unwrap().get().size);
            }
            return checksum;
        });
        ASSERT_FALSE(benchmarkFailed) << failureMessage;
        duct::bench::PrintResult("type lookup", summary);
        duct::bench::Record("type registry hash lookup", "core-reflection", summary, kIterations);
    }

    {
        duct::core::TypeRegistry registry;
        duct::core::EnumTypeDesc desc;
        desc.enumHash = duct::core::StableTypeHash("bench::Enum");
        desc.enumName = "bench::Enum";
        desc.isFlags = true;
        desc.underlyingSize = sizeof(std::uint32_t);
        desc.underlyingIsSigned = false;
        desc.values = {
            duct::core::EnumValueInfo{.name = "A", .rawValue = 1},
            duct::core::EnumValueInfo{.name = "B", .rawValue = 2},
            duct::core::EnumValueInfo{.name = "C", .rawValue = 4},
        };
        ASSERT_TRUE(registry.RegisterEnum(std::move(desc)).IsOk());
        const auto enumType = registry.GetEnumType("bench::Enum");
        ASSERT_TRUE(enumType.IsOk());

        const auto summary = duct::bench::Measure<kBatches>(kIterations, [&](int iterations) {
            double checksum = 0.0;
            for (int i = 0; i < iterations; ++i) {
                auto value = enumType.Unwrap().get().GetRawValue("B");
                if (value.IsErr()) {
                    benchmarkFailed = true;
                    failureMessage = "enum name lookup failed";
                    break;
                }
                checksum += static_cast<double>(value.Unwrap());
            }
            return checksum;
        });
        ASSERT_FALSE(benchmarkFailed) << failureMessage;
        duct::bench::PrintResult("enum lookup", summary);
        duct::bench::Record("enum name lookup", "core-reflection", summary, kIterations);
    }

    {
        const auto summary =
            duct::bench::Measure<kBatches>(kRegistrationIterations, [&](int iterations) {
                double checksum = 0.0;
                duct::core::TypeRegistry registry;
                for (int i = 0; i < iterations; ++i) {
                    const std::string name = "bench::Register" + std::to_string(i);
                    auto registerResult = registry.RegisterComponent(
                        MakeDesc(duct::core::StableTypeHash(name), name));
                    if (registerResult.IsErr()) {
                        benchmarkFailed = true;
                        failureMessage = "component registration failed";
                        break;
                    }
                    checksum += static_cast<double>(registry.GetCount());
                }
                return checksum;
            });
        ASSERT_FALSE(benchmarkFailed) << failureMessage;
        duct::bench::PrintResult("register", summary);
        duct::bench::Record("component registration", "core-reflection", summary,
                            kRegistrationIterations);
    }
}
