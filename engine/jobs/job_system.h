#pragma once

#include "engine/jobs/job_types.h"

#include <memory>

namespace duct::jobs {

class JobSystem {
  public:
    JobSystem();
    // Last-resort cleanup only. Call Shutdown() explicitly on the owning thread and check the
    // Result; implicit destructor shutdown terminates on failure.
    ~JobSystem();

    JobSystem(const JobSystem&) = delete;
    auto operator=(const JobSystem&) -> JobSystem& = delete;

    auto Initialize(const JobSystemDesc& desc) -> Result<void>;
    // Shutdown flips the system into submit-rejecting mode first, then drains outstanding work and
    // reports any unfinished non-cancelable jobs instead of dropping them silently.
    auto Shutdown() -> Result<void>;

    [[nodiscard]] bool IsInitialized() const noexcept;
    [[nodiscard]] std::uint32_t WorkerCount() const noexcept;

    auto Submit(JobDesc desc) -> Result<JobCounter>;
    auto ParallelFor(ParallelForDesc desc) -> Result<JobCounter>;
    // Drives owner-thread-only pinned work. Only the thread that called Initialize may pump it;
    // failures remain observable through the corresponding counter.
    auto PumpMainThreadJobs() -> Result<void>;
    auto Wait(const JobCounter& counter) -> Result<void>;
    [[nodiscard]] bool IsComplete(const JobCounter& counter) const noexcept;

  private:
    // The implementation scheduler stays behind the pimpl so the public jobs facade remains a
    // Duct-owned contract.
    class Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace duct::jobs
