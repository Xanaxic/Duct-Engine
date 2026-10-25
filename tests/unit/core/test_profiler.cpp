#include "engine/core/profiler/profiler.h"

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <semaphore>
#include <thread>
#include <utility>

TEST(Profiler, MigratedCases) {
    using namespace duct::profiler;

    // Init returns Ok and is safe to call
    {
        auto result = Init();
        EXPECT_TRUE(result.IsOk());
    }

    // Init is idempotent — calling again is safe
    {
        auto result = Init();
        EXPECT_TRUE(result.IsOk());
    }

    // IsEnabled returns false when DUCT_ENABLE_PROFILING is not defined
    {
        bool enabled = IsEnabled();
#ifdef DUCT_ENABLE_PROFILING
        EXPECT_TRUE(enabled == true);
#else
        EXPECT_TRUE(enabled == false);
#endif
    }

    // FrameMark does not crash
    {
        FrameMark();
    }

    // DUCT_PROFILE_SCOPE can be used in a function body
    {
        DUCT_PROFILE_SCOPE("test_scope", Owner::Scene);
    }

    // DUCT_PROFILE_FUNCTION can be used in a function body
    {
        DUCT_PROFILE_FUNCTION();
    }

    // DUCT_PROFILE_FRAME can be used
    {
        DUCT_PROFILE_FRAME();
    }

    // Shutdown is safe to call
    {
        Shutdown();
    }

    // Shutdown is idempotent — calling again is safe
    {
        Shutdown();
    }

    // Init can be called again after Shutdown
    {
        auto result = Init();
        EXPECT_TRUE(result.IsOk());
        Shutdown();
    }
}

namespace {
std::atomic<std::uint64_t> scopeClock{100}, scopeClockReads{0};
struct ScopeClockBarrier {
    std::binary_semaphore entered{0}, release{0};
};
thread_local ScopeClockBarrier* scopeClockBarrier = nullptr;
auto ReadScopeClock() noexcept -> std::uint64_t {
    ++scopeClockReads;
    if (auto* barrier = std::exchange(scopeClockBarrier, nullptr)) {
        barrier->entered.release();
        barrier->release.acquire();
    }
    return scopeClock.load();
}
class CpuScopeRecording : public ::testing::Test {
  protected:
    std::unique_ptr<duct::profiler::Recorder> recorder;
    void SetUp() override {
        duct::profiler::RegisterThread(0);
        scopeClock = 100;
        scopeClockReads = 0;
        auto created = duct::profiler::Recorder::Create(ReadScopeClock, 2);
        ASSERT_TRUE(created.IsOk());
        recorder = std::move(created).Unwrap();
        recorder->SetEnabled(true);
        (void)recorder->BeginFrame(false);
    }
    void TearDown() override {
        recorder.reset();
        duct::profiler::UnregisterThread();
    }
};
} // namespace

TEST_F(CpuScopeRecording, NestedExclusiveTimeSubtractsOnlyDirectChildren) {
    using namespace duct::profiler;
    scopeClock = 110;
    {
        DUCT_PROFILE_SCOPE("parent", Owner::Scene);
        scopeClock = 120;
        {
            DUCT_PROFILE_SCOPE("child", Owner::Editor);
            scopeClock = 130;
            {
                DUCT_PROFILE_SCOPE("grandchild", Owner::Scene);
                scopeClock = 140;
            }
            scopeClock = 150;
        }
        scopeClock = 180;
    }
    (void)recorder->BeginFrame(true);
    const auto threads = recorder->Latest();
    ASSERT_TRUE(threads.has_value());
    const auto records = (*threads)[0].scopes;
    ASSERT_EQ(records.size(), 3);
    EXPECT_STREQ(records[0].name, "grandchild");
    EXPECT_EQ(records[0].depth, 2);
    EXPECT_EQ(records[0].SelfNs(), 10);
    EXPECT_EQ(records[1].SelfNs(), 20);
    EXPECT_EQ(records[1].owner, Owner::Editor);
    EXPECT_EQ(records[2].endNs - records[2].beginNs, 70);
    EXPECT_EQ(records[2].SelfNs(), 40);
}

TEST_F(CpuScopeRecording, SameScopeNameKeepsActualMainAndWorkerIdentity) {
    using namespace duct::profiler;
    {
        DUCT_PROFILE_SCOPE("shared", Owner::Scene);
    }
    std::jthread worker([] {
        RegisterThread(1);
        {
            DUCT_PROFILE_SCOPE("shared", Owner::Scene);
        }
        UnregisterThread();
    });
    worker.join();
    (void)recorder->BeginFrame(true);
    ASSERT_TRUE(recorder->Latest().has_value());
    const auto threads = *recorder->Latest();
    EXPECT_EQ(threads[0].thread, 0);
    EXPECT_EQ(threads[1].thread, 1);
    ASSERT_EQ(threads[0].scopes.size(), 1);
    ASSERT_EQ(threads[1].scopes.size(), 1);
    EXPECT_EQ(threads[0].scopes[0].depth, 0);
    EXPECT_EQ(threads[1].scopes[0].depth, 0);
}

TEST(CpuScopePublication, OneWorkersClockSampleDoesNotHoldOtherWorkersPublication) {
    using namespace duct::profiler;
    auto created = Recorder::Create(ReadScopeClock, 3);
    ASSERT_TRUE(created.IsOk());
    auto recorder = std::move(created).Unwrap();
    RegisterThread(0);
    recorder->SetEnabled(true);
    (void)recorder->BeginFrame(false);
    ScopeClockBarrier barrier;
    std::binary_semaphore completed{0};
    std::jthread first([&] {
        RegisterThread(1);
        {
            DUCT_PROFILE_SCOPE("first worker", Owner::Scene);
            scopeClockBarrier = &barrier;
        }
        UnregisterThread();
    });
    barrier.entered.acquire();
    std::jthread second([&] {
        RegisterThread(2);
        {
            DUCT_PROFILE_SCOPE("second worker", Owner::Scene);
        }
        UnregisterThread();
        completed.release();
    });
    const bool independent = completed.try_acquire_for(std::chrono::seconds(3));
    barrier.release.release();
    first.join();
    second.join();
    (void)recorder->BeginFrame(true);
    EXPECT_TRUE(independent);
    ASSERT_TRUE(recorder->Latest().has_value());
    const auto threads = *recorder->Latest();
    EXPECT_EQ(threads[1].scopes.size(), 1U);
    EXPECT_EQ(threads[2].scopes.size(), 1U);
    recorder->SetEnabled(false);
    (void)recorder->BeginFrame(false);
    UnregisterThread();
}

TEST_F(CpuScopeRecording, WorkerScopeBelongsToItsEndingFrameWithoutSplitting) {
    using namespace duct::profiler;
    std::binary_semaphore began{0}, finish{0};
    scopeClock = 110;
    std::jthread worker([&] {
        RegisterThread(1);
        {
            DUCT_PROFILE_SCOPE("across frames", Owner::Editor);
            began.release();
            finish.acquire();
        }
        UnregisterThread();
    });
    began.acquire();
    scopeClock = 150;
    EXPECT_EQ(recorder->BeginFrame(true), 150);
    ASSERT_TRUE(recorder->Latest().has_value());
    EXPECT_TRUE((*recorder->Latest())[1].scopes.empty());
    scopeClock = 180;
    finish.release();
    worker.join();
    scopeClock = 200;
    EXPECT_EQ(recorder->BeginFrame(true), 200);
    const auto records = (*recorder->Latest())[1].scopes;
    ASSERT_EQ(records.size(), 1);
    EXPECT_EQ(records[0].beginNs, 110);
    EXPECT_EQ(records[0].endNs, 180);
}

TEST_F(CpuScopeRecording, ParentExclusiveTimeIncludesChildrenSealedInEarlierFrame) {
    using namespace duct::profiler;
    scopeClock = 110;
    {
        DUCT_PROFILE_SCOPE("parent", Owner::Scene);
        scopeClock = 120;
        {
            DUCT_PROFILE_SCOPE("child", Owner::Scene);
            scopeClock = 140;
        }
        scopeClock = 150;
        (void)recorder->BeginFrame(true);
        ASSERT_EQ((*recorder->Latest())[0].scopes.size(), 1);
        scopeClock = 180;
    }
    (void)recorder->BeginFrame(true);
    const auto records = (*recorder->Latest())[0].scopes;
    ASSERT_EQ(records.size(), 1);
    EXPECT_STREQ(records[0].name, "parent");
    EXPECT_EQ(records[0].SelfNs(), 50);
}

TEST_F(CpuScopeRecording, LimitTruncatesTheFirstExcessCompletionAndResetsForNextFrame) {
    using namespace duct::profiler;
    for (std::size_t i = 0; i <= kScopesPerThread; ++i) {
        DUCT_PROFILE_SCOPE("bounded", Owner::Scene);
    }
    (void)recorder->BeginFrame(true);
    const auto first = (*recorder->Latest())[0];
    EXPECT_EQ(first.scopes.size(), kScopesPerThread);
    EXPECT_EQ(first.dropped, 1);
    {
        DUCT_PROFILE_SCOPE("next frame", Owner::Scene);
    }
    (void)recorder->BeginFrame(true);
    EXPECT_EQ((*recorder->Latest())[0].scopes.size(), 1);
    EXPECT_EQ((*recorder->Latest())[0].dropped, 0);
}

TEST_F(CpuScopeRecording, DisabledScopesDoNotReadTheClockOrPublishRecords) {
    using namespace duct::profiler;
    recorder->SetEnabled(false);
    (void)recorder->BeginFrame(true);
    const auto before = scopeClockReads.load();
    for (int i = 0; i < 100; ++i) {
        DUCT_PROFILE_SCOPE("off", Owner::Editor);
    }
    EXPECT_EQ(scopeClockReads.load(), before);
    EXPECT_FALSE(recorder->Latest().has_value());
}

TEST_F(CpuScopeRecording, ReenableDoesNotPublishAnEarlierCaptureGuard) {
    using namespace duct::profiler;
    {
        DUCT_PROFILE_SCOPE("earlier capture", Owner::Scene);
        recorder->SetEnabled(false);
        (void)recorder->BeginFrame(true);
        recorder->SetEnabled(true);
        (void)recorder->BeginFrame(true);
    }
    (void)recorder->BeginFrame(true);
    EXPECT_TRUE((*recorder->Latest())[0].scopes.empty());
}
