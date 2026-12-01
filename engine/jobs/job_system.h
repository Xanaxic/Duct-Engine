#pragma once

#include "engine/jobs/job_types.h"

#include <cstddef>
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
    // reports any unfinished non-cancelable jobs instead of dropping them silently. A completed job
    // whose failure was never consumed by Wait() is still unobserved and is reported here.
    auto Shutdown() -> Result<void>;

    [[nodiscard]] bool IsInitialized() const noexcept;
    [[nodiscard]] std::uint32_t WorkerCount() const noexcept;

    // Read-only slot accounting. Each call takes the same internal lock as IsInitialized() and
    // WorkerCount(), so any thread may call it while work is in flight; the three values are
    // separate snapshots, not one atomic view. SlotCount is the allocated slot high-water mark
    // (slots are reused, never shrunk until Shutdown), FreeSlotCount is the reusable subset, and
    // FailedSlotCount counts in-use slots whose recorded failure Wait() has not consumed yet.
    [[nodiscard]] std::size_t SlotCount() const noexcept;
    [[nodiscard]] std::size_t FreeSlotCount() const noexcept;
    [[nodiscard]] std::size_t FailedSlotCount() const noexcept;

    // Regular jobs may be submitted from the owning thread or from a worker currently executing
    // a job for this JobSystem. Another instance's worker and unregistered threads are rejected
    // with JobSubmitFailed.
    auto Submit(JobDesc desc) -> Result<JobCounter>;
    // Pins work to a background scheduler worker. Single-thread mode rejects the job.
    auto SubmitWorker(JobDesc desc) -> Result<JobCounter>;
    // ParallelFor follows the same submission-thread rule as Submit.
    auto ParallelFor(ParallelForDesc desc) -> Result<JobCounter>;
    // Drives owner-thread-only pinned work. Only the thread that called Initialize may pump it;
    // failures remain observable through the corresponding counter, and a completed pinned failure
    // is reported on every pump until that counter is waited.
    auto PumpMainThreadJobs() -> Result<void>;
    // Wait consumes the counter: the first call observes a recorded failure and recycles the slot,
    // so a later wait on the same counter is a no-op. PumpMainThreadJobs re-reports an unobserved
    // pinned failure on every pump until this call consumes it.
    auto Wait(const JobCounter& counter) -> Result<void>;
    // IsComplete only means the task body finished, including a body that threw. It does not
    // consume or clear the recorded failure; use Wait() to observe the original failure.
    [[nodiscard]] bool IsComplete(const JobCounter& counter) const noexcept;

  private:
    // The implementation scheduler stays behind the pimpl so the public jobs facade remains a
    // Duct-owned contract.
    class Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace duct::jobs
