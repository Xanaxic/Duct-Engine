#include "engine/jobs/jobs.h"

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <stdexcept>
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

    auto submitResult =
        system.Submit(JobDesc{.body = [](JobContext&) {}, .debugName = "after-shutdown"});
    ASSERT_TRUE(submitResult.IsErr());
    EXPECT_TRUE(submitResult.GetError().Code() == ErrorCode::JobSystemShuttingDown);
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

TEST(JobSystemShutdown, PinnedBodyExceptionIsReportedByShutdownWhenUnobserved) {
    JobSystem system;
    ASSERT_TRUE(system.Initialize(JobSystemDesc{.workerCount = 2}).IsOk());

    auto submitResult = system.Submit(JobDesc{
        .body = [](JobContext&) { throw std::runtime_error("unobserved pinned job failed"); },
        .debugName = "unobserved-throwing-pinned-job",
        .mainThreadOnly = true,
    });
    ASSERT_TRUE(submitResult.IsOk());

    auto shutdownResult = system.Shutdown();
    ASSERT_TRUE(shutdownResult.IsErr());
    EXPECT_TRUE(shutdownResult.GetError().Code() == ErrorCode::JobExecutionFailed);
}

TEST(JobSystemShutdown, ShutdownWaitsForConcurrentWaitBeforeSchedulerTeardown) {
    for (int iteration = 0; iteration < 10; ++iteration) {
        JobSystem system;
        ASSERT_TRUE(system.Initialize(JobSystemDesc{.workerCount = 2}).IsOk());

        std::mutex mutex;
        std::condition_variable cv;
        bool started = false;
        bool allowExit = false;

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
                },
            .debugName = "concurrent-wait-shutdown-job",
        });
        ASSERT_TRUE(submitResult.IsOk());
        auto counter = std::move(submitResult).Unwrap();

        {
            std::unique_lock lock(mutex);
            cv.wait(lock, [&] { return started; });
        }

        std::atomic<bool> waitReturned = false;
        std::atomic<bool> waitOk = false;
        std::thread waiter([&] {
            auto waitResult = system.Wait(counter);
            waitOk.store(waitResult.IsOk(), std::memory_order_release);
            waitReturned.store(true, std::memory_order_release);
        });

        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        std::thread releaseThread([&] {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
            {
                std::lock_guard lock(mutex);
                allowExit = true;
            }
            cv.notify_all();
        });

        auto shutdownResult = system.Shutdown();
        releaseThread.join();
        waiter.join();

        ASSERT_TRUE(shutdownResult.IsOk()) << "iteration " << iteration;
        EXPECT_TRUE(waitReturned.load(std::memory_order_acquire));
        EXPECT_TRUE(waitOk.load(std::memory_order_acquire));
    }
}

TEST(JobSystemShutdown, SingleThreadShutdownWaitsForActiveInlineJob) {
    JobSystem system;
    ASSERT_TRUE(system.Initialize(JobSystemDesc{.singleThread = true}).IsOk());

    std::mutex mutex;
    std::condition_variable cv;
    bool started = false;
    bool allowExit = false;
    std::atomic<bool> finished = false;
    std::atomic<bool> shutdownReturned = false;
    std::atomic<bool> submitOk = false;
    std::atomic<bool> shutdownOk = false;

    std::thread submitThread([&] {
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
            .debugName = "blocking-inline-job",
        });
        submitOk.store(submitResult.IsOk(), std::memory_order_release);
    });

    {
        std::unique_lock lock(mutex);
        cv.wait(lock, [&] { return started; });
    }

    std::thread shutdownThread([&] {
        auto shutdownResult = system.Shutdown();
        shutdownOk.store(shutdownResult.IsOk(), std::memory_order_release);
        shutdownReturned.store(true, std::memory_order_release);
    });

    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    EXPECT_FALSE(shutdownReturned.load(std::memory_order_acquire));

    {
        std::lock_guard lock(mutex);
        allowExit = true;
    }
    cv.notify_all();

    submitThread.join();
    shutdownThread.join();

    EXPECT_TRUE(submitOk.load(std::memory_order_acquire));
    EXPECT_TRUE(shutdownOk.load(std::memory_order_acquire));
    EXPECT_TRUE(finished.load(std::memory_order_acquire));
}
