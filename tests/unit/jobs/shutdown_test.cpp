#include "engine/jobs/jobs.h"

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <stdexcept>
#include <thread>

using duct::ErrorCode;
using duct::jobs::JobContext;
using duct::jobs::JobCounter;
using duct::jobs::JobDesc;
using duct::jobs::JobSystem;
using duct::jobs::JobSystemDesc;

namespace {

auto WaitUntilComplete(JobSystem& system, const JobCounter& counter) -> bool {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (!system.IsComplete(counter)) {
        if (std::chrono::steady_clock::now() >= deadline) {
            return false;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return true;
}

} // namespace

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
    std::atomic<bool> shutdownOk = false;

    std::thread controlThread([&] {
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
        shutdownThread.join();
    });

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
    controlThread.join();

    EXPECT_TRUE(submitResult.IsOk());
    EXPECT_TRUE(shutdownOk.load(std::memory_order_acquire));
    EXPECT_TRUE(finished.load(std::memory_order_acquire));
}

TEST(JobSystemShutdown, ShutdownReportsUnobservedWorkerBodyFailure) {
    JobSystem system;
    ASSERT_TRUE(system.Initialize(JobSystemDesc{.workerCount = 2}).IsOk());

    auto submitResult = system.Submit(JobDesc{
        .body = [](JobContext&) { throw std::runtime_error("unobserved worker job failed"); },
        .debugName = "unobserved-throwing-worker-job",
    });
    ASSERT_TRUE(submitResult.IsOk());

    auto counter = std::move(submitResult).Unwrap();
    ASSERT_TRUE(WaitUntilComplete(system, counter));
    EXPECT_TRUE(system.IsComplete(counter));

    auto shutdownResult = system.Shutdown();
    ASSERT_TRUE(shutdownResult.IsErr());
    EXPECT_EQ(shutdownResult.GetError().Code(), ErrorCode::JobExecutionFailed);
}

TEST(JobSystemShutdown, DoubleShutdownIsIdempotentAndKeepsRejectingWork) {
    JobSystem system;
    ASSERT_TRUE(system.Initialize(JobSystemDesc{}).IsOk());
    ASSERT_TRUE(system.Shutdown().IsOk());

    EXPECT_TRUE(system.Shutdown().IsOk());
    EXPECT_FALSE(system.IsInitialized());

    auto submitResult =
        system.Submit(JobDesc{.body = [](JobContext&) {}, .debugName = "after-double-shutdown"});
    ASSERT_TRUE(submitResult.IsErr());
    EXPECT_EQ(submitResult.GetError().Code(), ErrorCode::JobSystemShuttingDown);
}

TEST(JobSystemShutdown, ShutdownFromNonOwnerThreadIsRejectedWithoutStateChange) {
    JobSystem system;
    ASSERT_TRUE(system.Initialize(JobSystemDesc{.workerCount = 2}).IsOk());

    std::atomic<ErrorCode> shutdownError = ErrorCode::Unknown;
    std::thread shutdownThread([&] {
        auto shutdownResult = system.Shutdown();
        if (shutdownResult.IsErr()) {
            shutdownError.store(shutdownResult.GetError().Code(), std::memory_order_release);
        }
    });
    shutdownThread.join();

    EXPECT_EQ(shutdownError.load(std::memory_order_acquire), ErrorCode::JobWaitFailed);
    EXPECT_TRUE(system.IsInitialized());
    EXPECT_TRUE(system.Shutdown().IsOk());
    EXPECT_FALSE(system.IsInitialized());
}

TEST(JobSystemShutdown, RegularSubmitFromUnregisteredThreadIsRejected) {
    JobSystem system;
    ASSERT_TRUE(system.Initialize(JobSystemDesc{.workerCount = 2}).IsOk());

    std::atomic<ErrorCode> submitError = ErrorCode::Unknown;
    std::atomic_bool submitOk = false;
    std::thread externalThread([&] {
        auto submitResult = system.Submit(JobDesc{
            .body = [](JobContext&) {},
            .debugName = "unregistered-thread-submit",
        });
        if (submitResult.IsOk()) {
            submitOk.store(true, std::memory_order_release);
        } else {
            submitError.store(submitResult.GetError().Code(), std::memory_order_release);
        }
    });
    externalThread.join();

    EXPECT_FALSE(submitOk.load(std::memory_order_acquire));
    EXPECT_EQ(submitError.load(std::memory_order_acquire), ErrorCode::JobSubmitFailed);
    EXPECT_TRUE(system.Shutdown().IsOk());
}

TEST(JobSystemShutdown, SubmitFromWorkerInterleavedWithShutdownIsSafeAndDrainsAcceptedWork) {
    JobSystem system;
    ASSERT_TRUE(system.Initialize(JobSystemDesc{.workerCount = 2}).IsOk());

    std::mutex mutex;
    std::condition_variable cv;
    bool acceptedOne = false;
    std::atomic<std::uint32_t> accepted = 0;
    std::atomic<std::uint32_t> executed = 0;
    std::atomic<ErrorCode> unexpectedSubmitError = ErrorCode::Unknown;

    auto submitterResult = system.Submit(JobDesc{
        .body =
            [&](JobContext&) {
                while (true) {
                    auto submitResult = system.Submit(JobDesc{
                        .body =
                            [&](JobContext&) { executed.fetch_add(1U, std::memory_order_relaxed); },
                        .debugName = "shutdown-interleave-job",
                    });
                    if (submitResult.IsOk()) {
                        const auto count = accepted.fetch_add(1U, std::memory_order_relaxed) + 1U;
                        if (count == 1U) {
                            {
                                std::lock_guard lock(mutex);
                                acceptedOne = true;
                            }
                            cv.notify_all();
                        }
                        continue;
                    }
                    if (submitResult.GetError().Code() != ErrorCode::JobSystemShuttingDown) {
                        unexpectedSubmitError.store(submitResult.GetError().Code(),
                                                    std::memory_order_release);
                    }
                    return;
                }
            },
        .debugName = "shutdown-interleave-submitter",
    });
    ASSERT_TRUE(submitterResult.IsOk());

    {
        std::unique_lock lock(mutex);
        cv.wait(lock, [&] { return acceptedOne; });
    }

    auto shutdownResult = system.Shutdown();

    ASSERT_TRUE(shutdownResult.IsOk());
    EXPECT_EQ(unexpectedSubmitError.load(std::memory_order_acquire), ErrorCode::Unknown);
    EXPECT_GE(accepted.load(std::memory_order_relaxed), 1U);
    EXPECT_EQ(executed.load(std::memory_order_relaxed), accepted.load(std::memory_order_relaxed));
}

TEST(JobSystemShutdown, RegularSubmitFromAnotherJobSystemWorkerIsRejected) {
    JobSystem host;
    JobSystem foreign;
    ASSERT_TRUE(host.Initialize(JobSystemDesc{.workerCount = 2}).IsOk());
    ASSERT_TRUE(foreign.Initialize(JobSystemDesc{.workerCount = 2}).IsOk());

    std::atomic<ErrorCode> submitError = ErrorCode::Unknown;
    std::atomic_bool submitOk = false;
    auto submitterResult = host.Submit(JobDesc{
        .body =
            [&](JobContext&) {
                auto submitResult = foreign.Submit(JobDesc{
                    .body = [](JobContext&) {},
                    .debugName = "cross-instance-submit",
                });
                if (submitResult.IsOk()) {
                    submitOk.store(true, std::memory_order_release);
                } else {
                    submitError.store(submitResult.GetError().Code(), std::memory_order_release);
                }
            },
        .debugName = "cross-instance-submitter",
    });
    ASSERT_TRUE(submitterResult.IsOk());
    ASSERT_TRUE(host.Wait(std::move(submitterResult).Unwrap()).IsOk());

    EXPECT_FALSE(submitOk.load(std::memory_order_acquire));
    EXPECT_EQ(submitError.load(std::memory_order_acquire), ErrorCode::JobSubmitFailed);
    EXPECT_TRUE(foreign.Shutdown().IsOk());
    EXPECT_TRUE(host.Shutdown().IsOk());
}
