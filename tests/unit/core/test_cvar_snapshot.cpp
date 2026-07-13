#include "engine/core/config/cvar.h"
#include "engine/core/config/cvar_snapshot.h"

#include <atomic>
#include <filesystem>
#include <fstream>
#include <gtest/gtest.h>
#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace {

using duct::config::CVar;
using duct::config::CVarFlags;
using duct::config::CVarRegistry;
using duct::config::CVarSnapshot;
using duct::config::CVarSnapshotStore;
using duct::config::HasFlag;
using duct::math::float4;

[[nodiscard]] auto MakeTempPath(const char* name) -> std::filesystem::path {
    return std::filesystem::temp_directory_path() / name;
}

[[nodiscard]] bool AlmostEqual(float lhs, float rhs, float epsilon = 1.0e-5F) {
    return lhs > rhs - epsilon && lhs < rhs + epsilon;
}

[[nodiscard]] CVarSnapshot BuildSnapshotOrFail() {
    auto snapshot = CVarRegistry::Instance().BuildSnapshot();
    if (snapshot.IsErr()) {
        ADD_FAILURE() << snapshot.GetError().Message();
        return CVarSnapshot{};
    }
    return std::move(snapshot).Unwrap();
}

} // namespace

TEST(CVarSnapshot, CapturesSupportedValueTypes) {
    CVar<int> intValue("snapshot.types.int", 7);
    CVar<float> floatValue("snapshot.types.float", 1.25F);
    CVar<bool> boolValue("snapshot.types.bool", true);
    CVar<std::string> stringValue("snapshot.types.string", "value");
    CVar<float4> vecValue("snapshot.types.float4", float4{1.0F, 2.0F, 3.0F, 4.0F});

    const CVarSnapshot snapshot = BuildSnapshotOrFail();

    EXPECT_EQ(snapshot.GetAs<int>("snapshot.types.int").Unwrap(), 7);
    EXPECT_TRUE(AlmostEqual(snapshot.GetAs<float>("snapshot.types.float").Unwrap(), 1.25F));
    EXPECT_TRUE(snapshot.GetAs<bool>("snapshot.types.bool").Unwrap());
    EXPECT_EQ(snapshot.GetAs<std::string>("snapshot.types.string").Unwrap(), "value");

    const auto vec = snapshot.GetAs<float4>("snapshot.types.float4").Unwrap();
    EXPECT_TRUE(AlmostEqual(vec.x, 1.0F));
    EXPECT_TRUE(AlmostEqual(vec.y, 2.0F));
    EXPECT_TRUE(AlmostEqual(vec.z, 3.0F));
    EXPECT_TRUE(AlmostEqual(vec.w, 4.0F));
}

TEST(CVarSnapshot, OwnsStringsAndOutlivesLiveCVar) {
    CVarSnapshot snapshot;
    {
        CVar<std::string> value("snapshot.owned.string", "original");
        snapshot = BuildSnapshotOrFail();
        ASSERT_TRUE(value.Set("mutated").IsOk());
    }

    EXPECT_EQ(snapshot.GetAs<std::string>("snapshot.owned.string").Unwrap(), "original");
    EXPECT_TRUE(CVarRegistry::Instance().Get("snapshot.owned.string").IsErr());
}

TEST(CVarSnapshot, DoesNotReflectLaterMutationUntilRepublished) {
    CVar<int> value("snapshot.publish.int", 1);
    const CVarSnapshot first = BuildSnapshotOrFail();

    ASSERT_TRUE(value.Set(2).IsOk());
    const CVarSnapshot second = BuildSnapshotOrFail();

    EXPECT_EQ(first.GetAs<int>("snapshot.publish.int").Unwrap(), 1);
    EXPECT_EQ(second.GetAs<int>("snapshot.publish.int").Unwrap(), 2);
}

TEST(CVarSnapshot, MissingAndTypeMismatchReturnErr) {
    CVar<int> value("snapshot.errors.int", 11);
    const CVarSnapshot snapshot = BuildSnapshotOrFail();

    EXPECT_TRUE(snapshot.GetAs<float>("snapshot.errors.int").IsErr());
    EXPECT_TRUE(snapshot.GetAs<int>("snapshot.errors.missing").IsErr());
}

TEST(CVarSnapshot, ReadOnlyStillRejectsSet) {
    CVar<int> value("snapshot.readonly.int", 5, "", CVarFlags::ReadOnly);

    EXPECT_TRUE(value.Set(6).IsErr());
    const CVarSnapshot snapshot = BuildSnapshotOrFail();
    EXPECT_EQ(snapshot.GetAs<int>("snapshot.readonly.int").Unwrap(), 5);
}

TEST(CVarSnapshot, RequiresRestartSetDoesNotEnterRuntimeSnapshot) {
    CVar<int> value("snapshot.restart.int", 10, "",
                    CVarFlags::Archive | CVarFlags::RequiresRestart);

    CVarSnapshotStore store;
    ASSERT_TRUE(store.PublishFromRegistry(CVarRegistry::Instance()).IsOk());
    auto before = store.Acquire();
    ASSERT_NE(before, nullptr);
    EXPECT_EQ(before->GetAs<int>("snapshot.restart.int").Unwrap(), 10);

    ASSERT_TRUE(value.Set(20).IsOk());
    ASSERT_TRUE(store.PublishFromRegistry(CVarRegistry::Instance()).IsOk());
    auto after = store.Acquire();
    ASSERT_NE(after, nullptr);

    EXPECT_EQ(value.Get(), 20);
    EXPECT_EQ(after->GetAs<int>("snapshot.restart.int").Unwrap(), 10);
    const auto* entry = after->Find("snapshot.restart.int");
    ASSERT_NE(entry, nullptr);
    EXPECT_TRUE(HasFlag(entry->flags, CVarFlags::RequiresRestart));
}

TEST(CVarSnapshot, RequiresRestartPendingValueIsSavedForNextStartup) {
    const auto path = MakeTempPath("duct_cvar_restart_snapshot.toml");
    {
        CVar<int> value("snapshot_restart.value", 10, "",
                        CVarFlags::Archive | CVarFlags::RequiresRestart);
        ASSERT_TRUE(value.Set(20).IsOk());
        const std::string pathString = path.string();
        ASSERT_TRUE(duct::config::SaveConfigToTOML(pathString.c_str()).IsOk());
    }

    std::ifstream stream(path);
    const std::string content((std::istreambuf_iterator<char>(stream)),
                              std::istreambuf_iterator<char>());
    EXPECT_NE(content.find("value = 20"), std::string::npos);
    stream.close();
    std::filesystem::remove(path);
}

TEST(CVarSnapshot, RequiresRestartConfigLoadBecomesStartupSnapshotValue) {
    const auto path = MakeTempPath("duct_cvar_restart_load_snapshot.toml");
    {
        std::ofstream stream(path);
        stream << "[snapshot_restart]\n";
        stream << "loaded_value = 20\n";
    }

    CVar<int> value("snapshot_restart.loaded_value", 10, "",
                    CVarFlags::Archive | CVarFlags::RequiresRestart);
    const std::string pathString = path.string();

    ASSERT_TRUE(duct::config::LoadConfigFromTOML(pathString.c_str()).IsOk());
    EXPECT_EQ(value.Get(), 20);

    CVarSnapshotStore store;
    ASSERT_TRUE(store.PublishFromRegistry(CVarRegistry::Instance()).IsOk());
    auto loaded = store.Acquire();
    ASSERT_NE(loaded, nullptr);
    EXPECT_EQ(loaded->GetAs<int>("snapshot_restart.loaded_value").Unwrap(), 20);

    ASSERT_TRUE(value.Set(30).IsOk());
    ASSERT_TRUE(store.PublishFromRegistry(CVarRegistry::Instance()).IsOk());
    auto runtime = store.Acquire();
    ASSERT_NE(runtime, nullptr);
    EXPECT_EQ(value.Get(), 30);
    EXPECT_EQ(runtime->GetAs<int>("snapshot_restart.loaded_value").Unwrap(), 20);

    std::filesystem::remove(path);
}

TEST(CVarSnapshot, StorePublishesImmutableSnapshotToReaders) {
    CVar<int> value("snapshot.store.int", 42);
    CVarSnapshotStore store;
    ASSERT_TRUE(store.PublishFromRegistry(CVarRegistry::Instance()).IsOk());

    ASSERT_TRUE(value.Set(84).IsOk());

    constexpr int kReaderCount = 8;
    std::atomic<int> successes{0};
    std::vector<std::thread> readers;
    readers.reserve(kReaderCount);
    for (int i = 0; i < kReaderCount; ++i) {
        readers.emplace_back([&store, &successes]() {
            auto snapshot = store.Acquire();
            if (snapshot != nullptr && snapshot->GetAs<int>("snapshot.store.int").Unwrap() == 42) {
                successes.fetch_add(1, std::memory_order_relaxed);
            }
        });
    }

    for (std::thread& reader : readers) {
        reader.join();
    }
    EXPECT_EQ(successes.load(std::memory_order_relaxed), kReaderCount);

    ASSERT_TRUE(store.PublishFromRegistry(CVarRegistry::Instance()).IsOk());
    auto next = store.Acquire();
    ASSERT_NE(next, nullptr);
    EXPECT_EQ(next->GetAs<int>("snapshot.store.int").Unwrap(), 84);
}

#if defined(DUCT_DEBUG) || defined(DUCT_DEVELOPMENT)
TEST(CVarSnapshot, RegistryRejectsCrossThreadLiveAccess) {
    ::testing::FLAGS_gtest_death_test_style = "threadsafe";
    CVar<int> value("snapshot.owner_thread.int", 1);
    (void)value;
    EXPECT_DEATH(
        {
            std::thread worker([]() { (void)CVarRegistry::Instance().Count(); });
            worker.join();
        },
        "cross-thread access detected");
}
#endif
