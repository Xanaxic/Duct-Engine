#include "engine/jobs/job_system.h"

#include "engine/core/error/assert.h"
#include "engine/core/memory/scratch_allocator.h"
#include "engine/core/profiler/profiler.h"

#include <TaskScheduler.h>

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <memory>
#include <mutex>
#include <sstream>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace duct::jobs {

namespace {

constexpr std::uint32_t kMainThreadIndex = 0;

auto MakeJobFailureMessage(std::string_view prefix, std::exception_ptr failure) -> std::string {
    std::ostringstream stream;
    stream << prefix;
    if (failure == nullptr) {
        return stream.str();
    }

    try {
        std::rethrow_exception(failure);
    } catch (const std::exception& exception) {
        stream << ": " << exception.what();
    } catch (...) {
        stream << ": non-standard exception";
    }
    return stream.str();
}

auto NextGeneration(std::uint32_t generation) noexcept -> std::uint32_t {
    ++generation;
    if (generation == 0) {
        generation = 1;
    }
    return generation;
}

} // namespace

class detail::JobCounterAccess {
  public:
    static auto Make(std::size_t slotIndex, std::uint32_t generation) -> JobCounter {
        JobCounter counter;
        counter.index_ = static_cast<std::uint32_t>(slotIndex + 1);
        counter.generation_ = generation;
        return counter;
    }

    static auto SlotIndex(const JobCounter& counter) noexcept -> std::size_t {
        return static_cast<std::size_t>(counter.index_ - 1);
    }

    static auto Generation(const JobCounter& counter) noexcept -> std::uint32_t {
        return counter.generation_;
    }
};

class JobSystem::Impl {
  public:
    auto Initialize(const JobSystemDesc& desc) -> Result<void>;
    auto Shutdown() -> Result<void>;

    [[nodiscard]] bool IsInitialized() const noexcept;
    [[nodiscard]] bool RequiresOwnerThreadShutdown() const noexcept;
    [[nodiscard]] std::uint32_t WorkerCount() const noexcept;
    [[nodiscard]] std::size_t SlotCount() const noexcept;
    [[nodiscard]] std::size_t FreeSlotCount() const noexcept;
    [[nodiscard]] std::size_t FailedSlotCount() const noexcept;

    auto Submit(JobDesc desc, bool workerOnly = false) -> Result<JobCounter>;
    auto ParallelFor(ParallelForDesc desc) -> Result<JobCounter>;
    auto PumpMainThreadJobs() -> Result<void>;
    auto Wait(const JobCounter& counter) -> Result<void>;
    [[nodiscard]] bool IsComplete(const JobCounter& counter) const noexcept;

  private:
    class TaskRecord;
    class SchedulerUse;
    class ActiveWait;
    void MarkTaskFailed(TaskRecord* task, std::exception_ptr failure);
    void FinishSchedulerUse() noexcept;
    void FinishWait() noexcept;

    enum class LifecycleState : std::uint8_t {
        Uninitialized,
        Running,
        ShuttingDown,
        ShutdownComplete,
    };

    class TaskRecord {
      public:
        virtual ~TaskRecord() = default;

        [[nodiscard]] virtual auto GetCompletable() noexcept -> enki::ICompletable* = 0;
        [[nodiscard]] virtual auto GetCompletable() const noexcept -> const enki::ICompletable* = 0;
        [[nodiscard]] virtual bool RequiresOwnerThreadPump() const noexcept { return false; }

        [[nodiscard]] bool IsComplete() const noexcept { return GetCompletable()->GetIsComplete(); }
    };

    class SchedulerUse final {
      public:
        SchedulerUse() noexcept = default;
        explicit SchedulerUse(Impl& owner) noexcept : owner_(&owner) {}

        SchedulerUse(const SchedulerUse&) = delete;
        auto operator=(const SchedulerUse&) -> SchedulerUse& = delete;

        SchedulerUse(SchedulerUse&& other) noexcept
            : owner_(std::exchange(other.owner_, nullptr)) {}

        auto operator=(SchedulerUse&& other) noexcept -> SchedulerUse& {
            if (this != &other) {
                Reset();
                owner_ = std::exchange(other.owner_, nullptr);
            }
            return *this;
        }

        ~SchedulerUse() { Reset(); }

        explicit operator bool() const noexcept { return owner_ != nullptr; }

        void Reset() noexcept {
            if (owner_ != nullptr) {
                owner_->FinishSchedulerUse();
                owner_ = nullptr;
            }
        }

      private:
        Impl* owner_ = nullptr;
    };

    class ActiveWait final {
      public:
        ActiveWait() noexcept = default;
        explicit ActiveWait(Impl& owner) noexcept : owner_(&owner) {}

        ActiveWait(const ActiveWait&) = delete;
        auto operator=(const ActiveWait&) -> ActiveWait& = delete;

        ActiveWait(ActiveWait&& other) noexcept : owner_(std::exchange(other.owner_, nullptr)) {}

        auto operator=(ActiveWait&& other) noexcept -> ActiveWait& {
            if (this != &other) {
                Reset();
                owner_ = std::exchange(other.owner_, nullptr);
            }
            return *this;
        }

        ~ActiveWait() { Reset(); }

        explicit operator bool() const noexcept { return owner_ != nullptr; }

        void Reset() noexcept {
            if (owner_ != nullptr) {
                owner_->FinishWait();
                owner_ = nullptr;
            }
        }

      private:
        Impl* owner_ = nullptr;
    };

    class ExecutingScope final {
      public:
        explicit ExecutingScope(Impl& owner) noexcept : previous_(executingJobSystem_) {
            executingJobSystem_ = &owner;
        }

        ExecutingScope(const ExecutingScope&) = delete;
        auto operator=(const ExecutingScope&) -> ExecutingScope& = delete;

        ~ExecutingScope() { executingJobSystem_ = previous_; }

      private:
        Impl* previous_ = nullptr;
    };

    class FunctionTask final : public TaskRecord,
                               public enki::ITaskSet,
                               public std::enable_shared_from_this<FunctionTask> {
      public:
        FunctionTask(Impl& owner, std::function<void(JobContext&)> body, const char* debugName)
            : enki::ITaskSet(1), owner_(owner), body_(std::move(body)), debugName_(debugName) {}

        [[nodiscard]] auto GetCompletable() noexcept -> enki::ICompletable* override {
            return this;
        }

        [[nodiscard]] auto GetCompletable() const noexcept -> const enki::ICompletable* override {
            return this;
        }

        void ExecuteRange(enki::TaskSetPartition /*range*/, std::uint32_t threadnum) override {
            auto keepAlive = shared_from_this();
            ExecutingScope executing(owner_);
            {
                auto context = owner_.MakeContext(threadnum);
                auto* scratch = static_cast<memory::ScratchAllocator*>(context.scratchAllocator);
                memory::ScratchScope scratchScope(*scratch);
                try {
                    body_(context);
                } catch (...) {
                    owner_.MarkTaskFailed(this, std::current_exception());
                }
            }
            owner_.NotifyTaskProgress();
        }

      private:
        Impl& owner_;
        std::function<void(JobContext&)> body_;
        [[maybe_unused]] const char* debugName_ = nullptr;
    };

    class ParallelForTask final : public TaskRecord,
                                  public enki::ITaskSet,
                                  public std::enable_shared_from_this<ParallelForTask> {
      public:
        ParallelForTask(Impl& owner, ParallelForDesc desc)
            : enki::ITaskSet(desc.count, desc.grainSize == 0 ? 1U : desc.grainSize), owner_(owner),
              body_(std::move(desc.body)), debugName_(desc.debugName) {}

        [[nodiscard]] auto GetCompletable() noexcept -> enki::ICompletable* override {
            return this;
        }

        [[nodiscard]] auto GetCompletable() const noexcept -> const enki::ICompletable* override {
            return this;
        }

        void ExecuteRange(enki::TaskSetPartition range, std::uint32_t threadnum) override {
            auto keepAlive = shared_from_this();
            ExecutingScope executing(owner_);
            {
                auto context = owner_.MakeContext(threadnum);
                auto* scratch = static_cast<memory::ScratchAllocator*>(context.scratchAllocator);
                memory::ScratchScope scratchScope(*scratch);
                try {
                    body_(context, range.start, range.end);
                } catch (...) {
                    owner_.MarkTaskFailed(this, std::current_exception());
                }
            }
            owner_.NotifyTaskProgress();
        }

      private:
        Impl& owner_;
        std::function<void(JobContext&, std::uint32_t, std::uint32_t)> body_;
        [[maybe_unused]] const char* debugName_ = nullptr;
    };

    class PinnedFunctionTask final : public TaskRecord,
                                     public enki::IPinnedTask,
                                     public std::enable_shared_from_this<PinnedFunctionTask> {
      public:
        PinnedFunctionTask(Impl& owner, std::function<void(JobContext&)> body,
                           const char* debugName, std::uint32_t target)
            : enki::IPinnedTask(target), target_(target), owner_(owner), body_(std::move(body)),
              debugName_(debugName) {}

        [[nodiscard]] auto GetCompletable() noexcept -> enki::ICompletable* override {
            return this;
        }

        [[nodiscard]] auto GetCompletable() const noexcept -> const enki::ICompletable* override {
            return this;
        }

        [[nodiscard]] bool RequiresOwnerThreadPump() const noexcept override {
            return target_ == kMainThreadIndex;
        }

        void Execute() override {
            auto keepAlive = shared_from_this();
            ExecutingScope executing(owner_);
            {
                auto context = owner_.MakeContext(owner_.CurrentThreadIndex());
                auto* scratch = static_cast<memory::ScratchAllocator*>(context.scratchAllocator);
                memory::ScratchScope scratchScope(*scratch);
                try {
                    body_(context);
                } catch (...) {
                    owner_.MarkTaskFailed(this, std::current_exception());
                }
            }
            owner_.NotifyTaskProgress();
        }

      private:
        std::uint32_t target_;
        Impl& owner_;
        std::function<void(JobContext&)> body_;
        [[maybe_unused]] const char* debugName_ = nullptr;
    };

    // Slot ownership is where the counter contract becomes real: generation snapshots are handed
    // out to callers, and generation only advances when the slot is recycled back into the free
    // list, turning every old copy into a safe "already complete" stale handle.
    // MSVC warns that alignas(64) introduces padding; that padding is the point here because the
    // hot completion state lives on separate cache lines instead of false-sharing across workers.
#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable : 4324)
#endif
    struct alignas(64) Slot {
        std::uint32_t generation = 1;
        bool inUse = false;
        bool inlineComplete = false;
        std::exception_ptr failure;
        std::shared_ptr<TaskRecord> task;
    };
#ifdef _MSC_VER
#pragma warning(pop)
#endif

    static_assert(alignof(Slot) == 64, "Slot must stay cache-line aligned");

    [[nodiscard]] auto MakeContext(std::uint32_t workerIndex) const -> JobContext;
    [[nodiscard]] auto CurrentThreadIndex() const noexcept -> std::uint32_t;
    [[nodiscard]] bool IsOwnerThreadUnlocked() const noexcept;
    [[nodiscard]] bool CanSubmitRegularWorkUnlocked() const noexcept;

    [[nodiscard]] auto MakeCounter(std::size_t slotIndex, std::uint32_t generation) const
        -> JobCounter;
    [[nodiscard]] auto ResolveSlotUnlocked(const JobCounter& counter) -> Slot*;
    [[nodiscard]] auto ResolveSlotUnlocked(const JobCounter& counter) const -> const Slot*;

    auto AcquireSlotUnlocked() -> std::size_t;
    void RecycleCompletedSlotsUnlocked();
    void RecycleSlotUnlocked(std::size_t slotIndex);
    void SetSlotFailureUnlocked(Slot& slot, std::exception_ptr failure) noexcept;
    void MarkInlineCompletedUnlocked(std::size_t slotIndex, std::uint32_t generation,
                                     std::exception_ptr failure);
    auto TakeCompletedSlotUnlocked(std::size_t slotIndex) -> std::exception_ptr;
    auto ReportConsumedJobFailure(std::exception_ptr failure) -> Result<void>;
    [[nodiscard]] auto CountIncompleteSlotsUnlocked() const -> std::size_t;
    [[nodiscard]] auto FindFailedOwnerThreadJobUnlocked() const -> std::exception_ptr;
    [[nodiscard]] auto BeginSchedulerUseUnlocked() -> SchedulerUse;
    [[nodiscard]] auto BeginWaitUnlocked() -> ActiveWait;
    [[nodiscard]] bool IsResolvedCounterCompleteUnlocked(const JobCounter& counter) const;
    void NotifyTaskProgress() noexcept;
    void RunInlineParallelFor(const ParallelForDesc& desc);
    void FinishInlineJob(std::size_t slotIndex, std::uint32_t generation,
                         std::exception_ptr failure);

    mutable std::mutex mutex_;
    std::condition_variable idleCv_;
    enki::TaskScheduler scheduler_;
    LifecycleState state_ = LifecycleState::Uninitialized;
    bool singleThread_ = false;
    bool schedulerInitialized_ = false;
    std::uint32_t workerCount_ = 0;
    std::thread::id ownerThreadId_;
    std::vector<std::unique_ptr<memory::ScratchAllocator>> scratchArenas_;
    std::size_t pendingEnqueues_ = 0;
    std::size_t activeInlineJobs_ = 0;
    std::size_t activeWaits_ = 0;
    std::size_t activeSchedulerUsers_ = 0;
    std::vector<Slot> slots_;
    std::vector<std::size_t> freeSlots_;
    // Kept in step with slot.failure so FailedSlotCount() stays O(1); every failure write goes
    // through SetSlotFailureUnlocked (or RecycleSlotUnlocked, which clears through it).
    std::size_t failedSlotCount_ = 0;

    static thread_local Impl* executingJobSystem_;
};

thread_local JobSystem::Impl* JobSystem::Impl::executingJobSystem_ = nullptr;

auto JobSystem::Impl::Initialize(const JobSystemDesc& desc) -> Result<void> {
    std::lock_guard lock(mutex_);
    if (state_ == LifecycleState::Running || state_ == LifecycleState::ShuttingDown) {
        return Result<void>::Err(ErrorCode::JobSystemAlreadyInitialized,
                                 "JobSystem is already initialized", duct::ErrorSubsystem::Jobs);
    }

    slots_.clear();
    freeSlots_.clear();
    failedSlotCount_ = 0;
    pendingEnqueues_ = 0;
    activeInlineJobs_ = 0;
    activeWaits_ = 0;
    activeSchedulerUsers_ = 0;
    singleThread_ = desc.singleThread;
    ownerThreadId_ = std::this_thread::get_id();
    scratchArenas_.clear();

    if (desc.scratchArenaBytes == 0) {
        return Result<void>::Err(ErrorCode::InvalidData, "scratchArenaBytes must be greater than 0",
                                 duct::ErrorSubsystem::Jobs);
    }

    if (singleThread_) {
        schedulerInitialized_ = false;
        workerCount_ = 1;
        try {
            scratchArenas_.push_back(
                std::make_unique<memory::ScratchAllocator>(desc.scratchArenaBytes));
        } catch (...) {
            workerCount_ = 0;
            return Result<void>::Err(ErrorCode::OutOfMemory,
                                     MakeJobFailureMessage("Failed to allocate job scratch arena",
                                                           std::current_exception()),
                                     duct::ErrorSubsystem::Jobs);
        }
        state_ = LifecycleState::Running;
        return Result<void>::Ok();
    }

    const auto hardwareThreads = std::max(1U, std::thread::hardware_concurrency());
    std::uint32_t taskThreadsToCreate =
        desc.workerCount != 0 ? desc.workerCount : (hardwareThreads > 1 ? hardwareThreads - 1 : 1);
    if (taskThreadsToCreate == 0) {
        taskThreadsToCreate = 1;
    }

    enki::TaskSchedulerConfig config;
    config.numTaskThreadsToCreate = taskThreadsToCreate;
    config.profilerCallbacks.threadStart = [](std::uint32_t index) {
        profiler::RegisterThread(index);
    };
    config.profilerCallbacks.threadStop = [](std::uint32_t) { profiler::UnregisterThread(); };
    scheduler_.Initialize(config);

    schedulerInitialized_ = true;
    workerCount_ = taskThreadsToCreate + 1;
    try {
        scratchArenas_.reserve(workerCount_);
        for (std::uint32_t index = 0; index < workerCount_; ++index) {
            scratchArenas_.push_back(
                std::make_unique<memory::ScratchAllocator>(desc.scratchArenaBytes));
        }
    } catch (...) {
        scheduler_.WaitforAllAndShutdown();
        schedulerInitialized_ = false;
        workerCount_ = 0;
        scratchArenas_.clear();
        return Result<void>::Err(ErrorCode::OutOfMemory,
                                 MakeJobFailureMessage("Failed to allocate job scratch arenas",
                                                       std::current_exception()),
                                 duct::ErrorSubsystem::Jobs);
    }
    state_ = LifecycleState::Running;
    return Result<void>::Ok();
}

auto JobSystem::Impl::Shutdown() -> Result<void> {
    bool schedulerWasInitialized = false;
    {
        std::unique_lock lock(mutex_);
        if (state_ == LifecycleState::Uninitialized || state_ == LifecycleState::ShutdownComplete) {
            state_ = LifecycleState::ShutdownComplete;
            schedulerInitialized_ = false;
            singleThread_ = false;
            workerCount_ = 0;
            pendingEnqueues_ = 0;
            activeInlineJobs_ = 0;
            activeWaits_ = 0;
            activeSchedulerUsers_ = 0;
            ownerThreadId_ = std::thread::id{};
            scratchArenas_.clear();
            slots_.clear();
            freeSlots_.clear();
            failedSlotCount_ = 0;
            return Result<void>::Ok();
        }

        if (schedulerInitialized_ && !IsOwnerThreadUnlocked()) {
            return Result<void>::Err(ErrorCode::JobWaitFailed,
                                     "JobSystem shutdown must be called from the owning thread",
                                     duct::ErrorSubsystem::Jobs);
        }

        state_ = LifecycleState::ShuttingDown;
        schedulerWasInitialized = schedulerInitialized_;
        idleCv_.wait(lock, [&] {
            return pendingEnqueues_ == 0 && activeInlineJobs_ == 0 && activeWaits_ == 0 &&
                   activeSchedulerUsers_ == 0;
        });
    }

    if (schedulerWasInitialized) {
        scheduler_.RunPinnedTasks();
        scheduler_.WaitforAll();
        scheduler_.RunPinnedTasks();
    }

    std::size_t incompleteJobs = 0;
    std::size_t failedJobs = 0;
    {
        std::lock_guard lock(mutex_);
        RecycleCompletedSlotsUnlocked();
        incompleteJobs = CountIncompleteSlotsUnlocked();
        failedJobs = failedSlotCount_;
    }

    if (schedulerWasInitialized) {
        scheduler_.WaitforAllAndShutdown();
    }

    {
        std::lock_guard lock(mutex_);
        slots_.clear();
        freeSlots_.clear();
        failedSlotCount_ = 0;
        schedulerInitialized_ = false;
        singleThread_ = false;
        workerCount_ = 0;
        pendingEnqueues_ = 0;
        activeInlineJobs_ = 0;
        activeWaits_ = 0;
        activeSchedulerUsers_ = 0;
        ownerThreadId_ = std::thread::id{};
        scratchArenas_.clear();
        state_ = LifecycleState::ShutdownComplete;
    }

    if (incompleteJobs != 0) {
        std::ostringstream stream;
        stream << "Shutdown finished with " << incompleteJobs << " unfinished job(s)";
        return Result<void>::Err(ErrorCode::JobWaitFailed, stream.str(),
                                 duct::ErrorSubsystem::Jobs);
    }
    if (failedJobs != 0) {
        std::ostringstream stream;
        stream << "Shutdown finished with " << failedJobs << " failed job(s)";
        return Result<void>::Err(ErrorCode::JobExecutionFailed, stream.str(),
                                 duct::ErrorSubsystem::Jobs);
    }

    return Result<void>::Ok();
}

bool JobSystem::Impl::IsInitialized() const noexcept {
    std::lock_guard lock(mutex_);
    return state_ == LifecycleState::Running;
}

bool JobSystem::Impl::RequiresOwnerThreadShutdown() const noexcept {
    std::lock_guard lock(mutex_);
    if (!schedulerInitialized_) {
        return false;
    }
    if (state_ == LifecycleState::Uninitialized || state_ == LifecycleState::ShutdownComplete) {
        return false;
    }
    return !IsOwnerThreadUnlocked();
}

std::uint32_t JobSystem::Impl::WorkerCount() const noexcept {
    std::lock_guard lock(mutex_);
    if (state_ != LifecycleState::Running) {
        return 0;
    }
    return workerCount_;
}

std::size_t JobSystem::Impl::SlotCount() const noexcept {
    std::lock_guard lock(mutex_);
    return slots_.size();
}

std::size_t JobSystem::Impl::FreeSlotCount() const noexcept {
    std::lock_guard lock(mutex_);
    return freeSlots_.size();
}

std::size_t JobSystem::Impl::FailedSlotCount() const noexcept {
    std::lock_guard lock(mutex_);
    return failedSlotCount_;
}

auto JobSystem::Impl::Submit(JobDesc desc, bool workerOnly) -> Result<JobCounter> {
    if (!desc.body) {
        return Result<JobCounter>::Err(ErrorCode::JobSubmitFailed, "Job body must be set",
                                       duct::ErrorSubsystem::Jobs);
    }

    JobCounter counter;
    std::shared_ptr<TaskRecord> task;
    std::shared_ptr<FunctionTask> functionTask;
    std::shared_ptr<PinnedFunctionTask> pinnedTask;
    bool runInline = false;
    std::size_t slotIndex = 0;
    std::uint32_t generation = 0;

    {
        std::lock_guard lock(mutex_);
        if (state_ == LifecycleState::Uninitialized) {
            return Result<JobCounter>::Err(ErrorCode::JobSystemNotInitialized,
                                           "JobSystem must be initialized before Submit",
                                           duct::ErrorSubsystem::Jobs);
        }
        if (state_ != LifecycleState::Running) {
            return Result<JobCounter>::Err(ErrorCode::JobSystemShuttingDown,
                                           "JobSystem is shutting down and rejects new jobs",
                                           duct::ErrorSubsystem::Jobs);
        }
        if (workerOnly && (singleThread_ || desc.mainThreadOnly)) {
            return Result<JobCounter>::Err(
                ErrorCode::JobSubmitFailed,
                "Worker-only work requires a background scheduler worker", ErrorSubsystem::Jobs);
        }
        if (singleThread_ && desc.mainThreadOnly && !IsOwnerThreadUnlocked()) {
            return Result<JobCounter>::Err(
                ErrorCode::JobSubmitFailed,
                "mainThreadOnly jobs must be submitted from the owning thread in single-thread "
                "mode",
                duct::ErrorSubsystem::Jobs);
        }
        if (!desc.mainThreadOnly && !CanSubmitRegularWorkUnlocked()) {
            return Result<JobCounter>::Err(
                ErrorCode::JobSubmitFailed,
                "Regular jobs require submission from the owning thread or a worker of this "
                "JobSystem",
                duct::ErrorSubsystem::Jobs);
        }

        slotIndex = AcquireSlotUnlocked();
        auto& slot = slots_[slotIndex];
        slot.inUse = true;
        slot.inlineComplete = false;
        SetSlotFailureUnlocked(slot, nullptr);
        counter = MakeCounter(slotIndex, slot.generation);
        generation = slot.generation;

        runInline = singleThread_;
        if (!runInline) {
            try {
                if (desc.mainThreadOnly || workerOnly) {
                    const auto target =
                        workerOnly ? 1U + static_cast<std::uint32_t>(slotIndex % (workerCount_ - 1))
                                   : kMainThreadIndex;
                    pinnedTask = std::make_shared<PinnedFunctionTask>(*this, std::move(desc.body),
                                                                      desc.debugName, target);
                    task = pinnedTask;
                } else {
                    functionTask =
                        std::make_shared<FunctionTask>(*this, std::move(desc.body), desc.debugName);
                    task = functionTask;
                }
            } catch (...) {
                RecycleSlotUnlocked(slotIndex);
                return Result<JobCounter>::Err(
                    ErrorCode::JobSubmitFailed,
                    MakeJobFailureMessage("Failed to allocate job task", std::current_exception()),
                    duct::ErrorSubsystem::Jobs);
            }
            slot.task = task;
            ++pendingEnqueues_;
        } else {
            ++activeInlineJobs_;
        }
    }

    if (runInline) {
        auto context = MakeContext(kMainThreadIndex);
        std::exception_ptr failure;
        {
            ExecutingScope executing(*this);
            auto* scratch = static_cast<memory::ScratchAllocator*>(context.scratchAllocator);
            memory::ScratchScope scratchScope(*scratch);
            try {
                desc.body(context);
            } catch (...) {
                failure = std::current_exception();
            }
        }

        FinishInlineJob(slotIndex, generation, failure);
        if (failure != nullptr) {
            return Result<JobCounter>::Err(ErrorCode::JobExecutionFailed,
                                           MakeJobFailureMessage("Job body failed", failure),
                                           duct::ErrorSubsystem::Jobs);
        }
        return Result<JobCounter>::Ok(counter);
    }

    try {
        if (pinnedTask) {
            scheduler_.AddPinnedTask(pinnedTask.get());
        } else {
            scheduler_.AddTaskSetToPipe(functionTask.get());
        }
    } catch (...) {
        {
            std::lock_guard lock(mutex_);
            RecycleSlotUnlocked(slotIndex);
            --pendingEnqueues_;
        }
        idleCv_.notify_all();
        return Result<JobCounter>::Err(
            ErrorCode::JobSubmitFailed,
            MakeJobFailureMessage("Failed to enqueue job task", std::current_exception()),
            duct::ErrorSubsystem::Jobs);
    }

    {
        std::lock_guard lock(mutex_);
        --pendingEnqueues_;
    }
    idleCv_.notify_all();

    return Result<JobCounter>::Ok(counter);
}

auto JobSystem::Impl::ParallelFor(ParallelForDesc desc) -> Result<JobCounter> {
    if (!desc.body) {
        return Result<JobCounter>::Err(ErrorCode::JobSubmitFailed, "ParallelFor body must be set",
                                       duct::ErrorSubsystem::Jobs);
    }

    JobCounter counter;
    std::shared_ptr<ParallelForTask> task;
    bool runInline = false;
    std::size_t slotIndex = 0;
    std::uint32_t generation = 0;

    {
        std::lock_guard lock(mutex_);
        if (state_ == LifecycleState::Uninitialized) {
            return Result<JobCounter>::Err(ErrorCode::JobSystemNotInitialized,
                                           "JobSystem must be initialized before ParallelFor",
                                           duct::ErrorSubsystem::Jobs);
        }
        if (state_ != LifecycleState::Running) {
            return Result<JobCounter>::Err(ErrorCode::JobSystemShuttingDown,
                                           "JobSystem is shutting down and rejects new jobs",
                                           duct::ErrorSubsystem::Jobs);
        }
        if (!CanSubmitRegularWorkUnlocked()) {
            return Result<JobCounter>::Err(
                ErrorCode::JobSubmitFailed,
                "ParallelFor requires submission from the owning thread or a worker of this "
                "JobSystem",
                duct::ErrorSubsystem::Jobs);
        }

        slotIndex = AcquireSlotUnlocked();
        auto& slot = slots_[slotIndex];
        slot.inUse = true;
        slot.inlineComplete = false;
        SetSlotFailureUnlocked(slot, nullptr);
        counter = MakeCounter(slotIndex, slot.generation);
        generation = slot.generation;

        runInline = singleThread_ || desc.count == 0;
        if (!runInline) {
            try {
                task = std::make_shared<ParallelForTask>(*this, std::move(desc));
            } catch (...) {
                RecycleSlotUnlocked(slotIndex);
                return Result<JobCounter>::Err(
                    ErrorCode::JobSubmitFailed,
                    MakeJobFailureMessage("Failed to allocate parallel job task",
                                          std::current_exception()),
                    duct::ErrorSubsystem::Jobs);
            }
            slot.task = task;
            ++pendingEnqueues_;
        } else {
            ++activeInlineJobs_;
        }
    }

    if (runInline) {
        std::exception_ptr failure;
        try {
            RunInlineParallelFor(desc);
        } catch (...) {
            failure = std::current_exception();
        }

        FinishInlineJob(slotIndex, generation, failure);
        if (failure != nullptr) {
            return Result<JobCounter>::Err(
                ErrorCode::JobExecutionFailed,
                MakeJobFailureMessage("ParallelFor body failed", failure),
                duct::ErrorSubsystem::Jobs);
        }
        return Result<JobCounter>::Ok(counter);
    }

    try {
        scheduler_.AddTaskSetToPipe(task.get());
    } catch (...) {
        {
            std::lock_guard lock(mutex_);
            RecycleSlotUnlocked(slotIndex);
            --pendingEnqueues_;
        }
        idleCv_.notify_all();
        return Result<JobCounter>::Err(
            ErrorCode::JobSubmitFailed,
            MakeJobFailureMessage("Failed to enqueue parallel job task", std::current_exception()),
            duct::ErrorSubsystem::Jobs);
    }

    {
        std::lock_guard lock(mutex_);
        --pendingEnqueues_;
    }
    idleCv_.notify_all();

    return Result<JobCounter>::Ok(counter);
}

auto JobSystem::Impl::PumpMainThreadJobs() -> Result<void> {
    SchedulerUse schedulerUse;
    {
        std::lock_guard lock(mutex_);
        if (state_ == LifecycleState::Uninitialized) {
            return Result<void>::Err(ErrorCode::JobSystemNotInitialized,
                                     "JobSystem must be initialized before PumpMainThreadJobs",
                                     duct::ErrorSubsystem::Jobs);
        }
        if (state_ != LifecycleState::Running) {
            return Result<void>::Err(ErrorCode::JobSystemShuttingDown,
                                     "JobSystem is shutting down and cannot pump main-thread jobs",
                                     duct::ErrorSubsystem::Jobs);
        }
        if (!IsOwnerThreadUnlocked()) {
            return Result<void>::Err(ErrorCode::JobWaitFailed,
                                     "Only the owning thread may pump main-thread jobs",
                                     duct::ErrorSubsystem::Jobs);
        }

        schedulerUse = BeginSchedulerUseUnlocked();
    }

    if (schedulerUse) {
        scheduler_.RunPinnedTasks();
    }

    std::exception_ptr failure;
    {
        std::lock_guard lock(mutex_);
        failure = FindFailedOwnerThreadJobUnlocked();
    }
    if (failure != nullptr) {
        return Result<void>::Err(ErrorCode::JobExecutionFailed,
                                 MakeJobFailureMessage("Main-thread job failed", failure),
                                 duct::ErrorSubsystem::Jobs);
    }

    return Result<void>::Ok();
}

auto JobSystem::Impl::Wait(const JobCounter& counter) -> Result<void> {
    if (counter.IsNull()) {
        return Result<void>::Ok();
    }

    std::shared_ptr<TaskRecord> task;
    bool waitOnOwnerThread = false;
    bool shouldPumpPinned = false;
    ActiveWait activeWait;
    std::exception_ptr consumedFailure;
    bool consumeNow = false;
    {
        std::lock_guard lock(mutex_);
        if (state_ == LifecycleState::Uninitialized) {
            return Result<void>::Err(ErrorCode::JobSystemNotInitialized,
                                     "JobSystem must be initialized before Wait",
                                     duct::ErrorSubsystem::Jobs);
        }

        auto* slot = ResolveSlotUnlocked(counter);
        if (slot == nullptr) {
            return Result<void>::Ok();
        }
        if (slot->inlineComplete) {
            consumedFailure =
                TakeCompletedSlotUnlocked(detail::JobCounterAccess::SlotIndex(counter));
            consumeNow = true;
        } else if (slot->task == nullptr) {
            return Result<void>::Err(ErrorCode::JobWaitFailed,
                                     "Job counter resolved to a slot without task storage",
                                     duct::ErrorSubsystem::Jobs);
        } else if (slot->task->IsComplete()) {
            consumedFailure =
                TakeCompletedSlotUnlocked(detail::JobCounterAccess::SlotIndex(counter));
            consumeNow = true;
        } else if (state_ == LifecycleState::ShuttingDown) {
            return Result<void>::Err(ErrorCode::JobSystemShuttingDown,
                                     "JobSystem is shutting down and cannot start a new wait",
                                     duct::ErrorSubsystem::Jobs);
        } else {
            task = slot->task;
            waitOnOwnerThread = IsOwnerThreadUnlocked();
            const bool requiresOwnerThreadPump = task->RequiresOwnerThreadPump();
            if (requiresOwnerThreadPump && !waitOnOwnerThread) {
                return Result<void>::Err(
                    ErrorCode::JobWaitFailed,
                    "Main-thread-only job must be waited or pumped from the owning thread",
                    duct::ErrorSubsystem::Jobs);
            }
            shouldPumpPinned = waitOnOwnerThread && requiresOwnerThreadPump;
            activeWait = BeginWaitUnlocked();
        }
    }
    if (consumeNow) {
        return ReportConsumedJobFailure(std::move(consumedFailure));
    }

    while (true) {
        if (shouldPumpPinned) {
            SchedulerUse schedulerUse;
            {
                std::lock_guard lock(mutex_);
                schedulerUse = BeginSchedulerUseUnlocked();
            }
            if (schedulerUse) {
                scheduler_.RunPinnedTasks();
                schedulerUse.Reset();
            }
        }

        std::unique_lock lock(mutex_);
        if (IsResolvedCounterCompleteUnlocked(counter)) {
            break;
        }
        idleCv_.wait_for(lock, std::chrono::milliseconds(1));
    }

    {
        std::lock_guard lock(mutex_);
        auto* slot = ResolveSlotUnlocked(counter);
        if (slot == nullptr) {
            return Result<void>::Ok();
        }
        if (slot->inlineComplete || (slot->task != nullptr && slot->task->IsComplete())) {
            consumedFailure =
                TakeCompletedSlotUnlocked(detail::JobCounterAccess::SlotIndex(counter));
            consumeNow = true;
        }
    }
    if (consumeNow) {
        return ReportConsumedJobFailure(std::move(consumedFailure));
    }

    return Result<void>::Err(ErrorCode::JobWaitFailed, "Wait returned before job completion",
                             duct::ErrorSubsystem::Jobs);
}

bool JobSystem::Impl::IsComplete(const JobCounter& counter) const noexcept {
    if (counter.IsNull()) {
        return true;
    }

    std::lock_guard lock(mutex_);
    if (state_ == LifecycleState::Uninitialized) {
        return false;
    }

    const auto* slot = ResolveSlotUnlocked(counter);
    if (slot == nullptr) {
        return true;
    }
    if (slot->inlineComplete || slot->task == nullptr) {
        return true;
    }
    return slot->task->IsComplete();
}

auto JobSystem::Impl::MakeContext(std::uint32_t workerIndex) const -> JobContext {
    if (workerIndex >= scratchArenas_.size() || scratchArenas_[workerIndex] == nullptr) {
        Fatal("JobSystem", "JobSystem worker scratch arena is missing");
    }

    JobContext context;
    context.workerIndex = workerIndex;
    context.scratchAllocator = scratchArenas_[workerIndex].get();
    return context;
}

auto JobSystem::Impl::CurrentThreadIndex() const noexcept -> std::uint32_t {
    if (!schedulerInitialized_) {
        return kMainThreadIndex;
    }

    const auto threadIndex = scheduler_.GetThreadNum();
    return threadIndex == enki::NO_THREAD_NUM ? kMainThreadIndex : threadIndex;
}

bool JobSystem::Impl::IsOwnerThreadUnlocked() const noexcept {
    return std::this_thread::get_id() == ownerThreadId_;
}

bool JobSystem::Impl::CanSubmitRegularWorkUnlocked() const noexcept {
    return IsOwnerThreadUnlocked() || executingJobSystem_ == this;
}

auto JobSystem::Impl::MakeCounter(std::size_t slotIndex, std::uint32_t generation) const
    -> JobCounter {
    return detail::JobCounterAccess::Make(slotIndex, generation);
}

auto JobSystem::Impl::ResolveSlotUnlocked(const JobCounter& counter) -> Slot* {
    if (counter.IsNull()) {
        return nullptr;
    }

    const auto slotIndex = detail::JobCounterAccess::SlotIndex(counter);
    if (slotIndex >= slots_.size()) {
        return nullptr;
    }

    auto& slot = slots_[slotIndex];
    if (!slot.inUse || slot.generation != detail::JobCounterAccess::Generation(counter)) {
        return nullptr;
    }
    return &slot;
}

auto JobSystem::Impl::ResolveSlotUnlocked(const JobCounter& counter) const -> const Slot* {
    if (counter.IsNull()) {
        return nullptr;
    }

    const auto slotIndex = detail::JobCounterAccess::SlotIndex(counter);
    if (slotIndex >= slots_.size()) {
        return nullptr;
    }

    const auto& slot = slots_[slotIndex];
    if (!slot.inUse || slot.generation != detail::JobCounterAccess::Generation(counter)) {
        return nullptr;
    }
    return &slot;
}

auto JobSystem::Impl::AcquireSlotUnlocked() -> std::size_t {
    RecycleCompletedSlotsUnlocked();
    if (!freeSlots_.empty()) {
        const auto slotIndex = freeSlots_.back();
        freeSlots_.pop_back();
        return slotIndex;
    }

    slots_.emplace_back();
    return slots_.size() - 1;
}

void JobSystem::Impl::RecycleCompletedSlotsUnlocked() {
    for (std::size_t slotIndex = 0; slotIndex < slots_.size(); ++slotIndex) {
        auto& slot = slots_[slotIndex];
        if (!slot.inUse) {
            continue;
        }

        if (slot.failure != nullptr) {
            continue;
        }

        const bool completed =
            slot.inlineComplete || (slot.task != nullptr && slot.task->IsComplete());
        if (completed) {
            RecycleSlotUnlocked(slotIndex);
        }
    }
}

void JobSystem::Impl::RecycleSlotUnlocked(std::size_t slotIndex) {
    auto& slot = slots_[slotIndex];
    slot.inUse = false;
    slot.inlineComplete = false;
    SetSlotFailureUnlocked(slot, nullptr);
    slot.task.reset();
    slot.generation = NextGeneration(slot.generation);
    freeSlots_.push_back(slotIndex);
}

void JobSystem::Impl::SetSlotFailureUnlocked(Slot& slot, std::exception_ptr failure) noexcept {
    if (slot.failure == nullptr && failure != nullptr) {
        ++failedSlotCount_;
    } else if (slot.failure != nullptr && failure == nullptr) {
        --failedSlotCount_;
    }
    slot.failure = std::move(failure);
}

void JobSystem::Impl::MarkInlineCompletedUnlocked(std::size_t slotIndex, std::uint32_t generation,
                                                  std::exception_ptr failure) {
    if (slotIndex >= slots_.size()) {
        return;
    }

    auto& slot = slots_[slotIndex];
    if (!slot.inUse || slot.generation != generation) {
        return;
    }

    slot.inlineComplete = true;
    SetSlotFailureUnlocked(slot, std::move(failure));
    slot.task.reset();
}

auto JobSystem::Impl::TakeCompletedSlotUnlocked(std::size_t slotIndex) -> std::exception_ptr {
    // Keep the failure alive, recycle the slot while mutex_ is held (its clear path decrements the
    // failed-slot counter), and return after unlock: the returned exception_ptr's destructor may
    // re-enter JobSystem.
    auto failure = slots_[slotIndex].failure;
    RecycleSlotUnlocked(slotIndex);
    return failure;
}

auto JobSystem::Impl::ReportConsumedJobFailure(std::exception_ptr failure) -> Result<void> {
    if (failure != nullptr) {
        return Result<void>::Err(ErrorCode::JobExecutionFailed,
                                 MakeJobFailureMessage("Job body failed", failure),
                                 duct::ErrorSubsystem::Jobs);
    }
    return Result<void>::Ok();
}

void JobSystem::Impl::MarkTaskFailed(TaskRecord* task, std::exception_ptr failure) {
    if (task == nullptr || failure == nullptr) {
        return;
    }

    std::lock_guard lock(mutex_);
    for (auto& slot : slots_) {
        if (!slot.inUse || slot.task.get() != task) {
            continue;
        }
        if (slot.failure == nullptr) {
            SetSlotFailureUnlocked(slot, std::move(failure));
        }
        return;
    }
}

auto JobSystem::Impl::CountIncompleteSlotsUnlocked() const -> std::size_t {
    std::size_t count = 0;
    for (const auto& slot : slots_) {
        if (!slot.inUse) {
            continue;
        }
        if (slot.inlineComplete || slot.failure != nullptr) {
            continue;
        }
        if (slot.task == nullptr || !slot.task->IsComplete()) {
            ++count;
        }
    }
    return count;
}

auto JobSystem::Impl::FindFailedOwnerThreadJobUnlocked() const -> std::exception_ptr {
    for (const auto& slot : slots_) {
        if (!slot.inUse || slot.failure == nullptr || slot.task == nullptr) {
            continue;
        }
        if (slot.task->RequiresOwnerThreadPump() && slot.task->IsComplete()) {
            return slot.failure;
        }
    }

    return nullptr;
}

auto JobSystem::Impl::BeginSchedulerUseUnlocked() -> SchedulerUse {
    if (!schedulerInitialized_) {
        return SchedulerUse{};
    }

    ++activeSchedulerUsers_;
    return SchedulerUse(*this);
}

void JobSystem::Impl::FinishSchedulerUse() noexcept {
    {
        std::lock_guard lock(mutex_);
        if (activeSchedulerUsers_ != 0) {
            --activeSchedulerUsers_;
        }
    }
    idleCv_.notify_all();
}

auto JobSystem::Impl::BeginWaitUnlocked() -> ActiveWait {
    ++activeWaits_;
    return ActiveWait(*this);
}

bool JobSystem::Impl::IsResolvedCounterCompleteUnlocked(const JobCounter& counter) const {
    const auto* slot = ResolveSlotUnlocked(counter);
    if (slot == nullptr) {
        return true;
    }
    if (slot->inlineComplete || slot->task == nullptr) {
        return true;
    }
    return slot->task->IsComplete();
}

void JobSystem::Impl::FinishWait() noexcept {
    {
        std::lock_guard lock(mutex_);
        if (activeWaits_ != 0) {
            --activeWaits_;
        }
    }
    idleCv_.notify_all();
}

void JobSystem::Impl::NotifyTaskProgress() noexcept {
    idleCv_.notify_all();
}

void JobSystem::Impl::RunInlineParallelFor(const ParallelForDesc& desc) {
    if (desc.count == 0) {
        return;
    }

    ExecutingScope executing(*this);
    auto context = MakeContext(kMainThreadIndex);
    if (desc.grainSize == 0 || desc.grainSize >= desc.count) {
        auto* scratch = static_cast<memory::ScratchAllocator*>(context.scratchAllocator);
        memory::ScratchScope scratchScope(*scratch);
        desc.body(context, 0, desc.count);
        return;
    }

    for (std::uint32_t begin = 0; begin < desc.count; begin += desc.grainSize) {
        const auto end = std::min(desc.count, begin + desc.grainSize);
        auto* scratch = static_cast<memory::ScratchAllocator*>(context.scratchAllocator);
        memory::ScratchScope scratchScope(*scratch);
        desc.body(context, begin, end);
    }
}

void JobSystem::Impl::FinishInlineJob(std::size_t slotIndex, std::uint32_t generation,
                                      std::exception_ptr failure) {
    {
        std::lock_guard lock(mutex_);
        MarkInlineCompletedUnlocked(slotIndex, generation, failure);
        if (failure != nullptr) {
            RecycleSlotUnlocked(slotIndex);
        }
        --activeInlineJobs_;
    }
    idleCv_.notify_all();
}

JobSystem::JobSystem() : impl_(std::make_unique<Impl>()) {}

JobSystem::~JobSystem() {
    if (impl_ == nullptr) {
        return;
    }

    if (impl_->RequiresOwnerThreadShutdown()) {
        Fatal("JobSystem",
              "JobSystem destructor requires explicit Shutdown() on the owning thread");
    }

    auto shutdownResult = impl_->Shutdown();
    if (shutdownResult.IsErr()) {
        std::string message = "JobSystem destructor implicit Shutdown() failed: ";
        message += shutdownResult.GetError().Message();
        Fatal("JobSystem", message);
    }
}

auto JobSystem::Initialize(const JobSystemDesc& desc) -> Result<void> {
    return impl_->Initialize(desc);
}

auto JobSystem::Shutdown() -> Result<void> {
    return impl_->Shutdown();
}

bool JobSystem::IsInitialized() const noexcept {
    return impl_->IsInitialized();
}

std::uint32_t JobSystem::WorkerCount() const noexcept {
    return impl_->WorkerCount();
}

std::size_t JobSystem::SlotCount() const noexcept {
    return impl_->SlotCount();
}

std::size_t JobSystem::FreeSlotCount() const noexcept {
    return impl_->FreeSlotCount();
}

std::size_t JobSystem::FailedSlotCount() const noexcept {
    return impl_->FailedSlotCount();
}

auto JobSystem::Submit(JobDesc desc) -> Result<JobCounter> {
    return impl_->Submit(std::move(desc));
}

auto JobSystem::SubmitWorker(JobDesc desc) -> Result<JobCounter> {
    return impl_->Submit(std::move(desc), true);
}

auto JobSystem::ParallelFor(ParallelForDesc desc) -> Result<JobCounter> {
    return impl_->ParallelFor(std::move(desc));
}

auto JobSystem::PumpMainThreadJobs() -> Result<void> {
    return impl_->PumpMainThreadJobs();
}

auto JobSystem::Wait(const JobCounter& counter) -> Result<void> {
    return impl_->Wait(counter);
}

bool JobSystem::IsComplete(const JobCounter& counter) const noexcept {
    return impl_->IsComplete(counter);
}

} // namespace duct::jobs
