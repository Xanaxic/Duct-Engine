#include "engine/jobs/jobs.h"

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>

using duct::ErrorCode;
using duct::jobs::JobContext;
using duct::jobs::JobDesc;
using duct::jobs::JobSystem;
using duct::jobs::JobSystemDesc;

TEST(JobSystemShutdown, SubmitAfterShutdownReturnsShuttingDown) {
    JobSystem system;
    ASSERT_TRUE(system.Initialize(JobSystemDesc{}).IsOk());
    ASSERT_TRUE(system.Shutdown().IsOk());

    auto submitResult = system.Submit(JobDesc{.body = [](JobContext&) {}, .debugName = "after-shutdown"});
    ASSERT_TRUE(submitResult.IsErr());
    EXPECT_TRUE(submitResult.GetError() == ErrorCode::JobSystemShuttingDown);
}

TEST(JobSystemShutdown, ShutdownWaitsForPendingJobsWithoutDeadlock) {
    JobSystem system;
    ASSERT_TRUE(system.Initialize(JobSystemDesc{.workerCount = 2}).IsOk());

    std::mutex mutex;
    std::condition_variable cv;
    bool started = false;
    bool allowExit = false;
    std::atomic<bool> finished = false;

    auto submitResult = system.Submit(JobDesc{
        .body =
            [&](JobContext&) {
                {
                    std::lock_guard lock(mutex);
                    started = true;
                }
                cv.notify_all();

                std::unique_lock lock(mutex);
                cv.wait(lock, [&] { return allowExit; });
                finished.store(true, std::memory_order_release);
            },
        .debugName = "blocking-job",
    });
    ASSERT_TRUE(submitResult.IsOk());

    {
        std::unique_lock lock(mutex);
        cv.wait(lock, [&] { return started; });
    }

    std::thread releaseThread([&] {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        {
            std::lock_guard lock(mutex);
            allowExit = true;
        }
        cv.notify_all();
    });

    auto shutdownResult = system.Shutdown();
    releaseThread.join();

    ASSERT_TRUE(shutdownResult.IsOk());
    EXPECT_TRUE(finished.load(std::memory_order_acquire));
}
