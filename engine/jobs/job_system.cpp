#include "engine/jobs/job_system.h"

#include "engine/core/memory/memory.h"

#include <TaskScheduler.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <sstream>
#include <thread>
#include <utility>
#include <vector>

namespace duct::jobs {

namespace {

constexpr std::uint32_t kMainThreadIndex = 0;

auto MakeLifecycleError(ErrorCode code, const char* message) -> Result<void> {
    return Result<void>::Err(code, message);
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
    [[nodiscard]] std::uint32_t WorkerCount() const noexcept;

    auto Submit(JobDesc desc) -> Result<JobCounter>;
    auto ParallelFor(ParallelForDesc desc) -> Result<JobCounter>;
    auto Wait(const JobCounter& counter) -> Result<void>;
    [[nodiscard]] bool IsComplete(const JobCounter& counter) const noexcept;

  private:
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
        [[nodiscard]] virtual auto GetCompletable() const noexcept
            -> const enki::ICompletable* = 0;

        [[nodiscard]] bool IsComplete() const noexcept { return GetCompletable()->GetIsComplete(); }
    };

    class FunctionTask final : public TaskRecord,
                               public enki::ITaskSet,
                               public std::enable_shared_from_this<FunctionTask> {
      public:
        FunctionTask(Impl& owner, std::function<void(JobContext&)> body, const char* debugName)
            : enki::ITaskSet(1)
            , owner_(owner)
            , body_(std::move(body))
            , debugName_(debugName) {}

        [[nodiscard]] auto GetCompletable() noexcept -> enki::ICompletable* override {
            return this;
        }

        [[nodiscard]] auto GetCompletable() const noexcept -> const enki::ICompletable* override {
            return this;
        }

        void ExecuteRange(enki::TaskSetPartition /*range*/, std::uint32_t threadnum) override {
            auto keepAlive = shared_from_this();
            auto context = owner_.MakeContext(threadnum);
            body_(context);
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
            : enki::ITaskSet(desc.count, desc.grainSize == 0 ? 1U : desc.grainSize)
            , owner_(owner)
            , body_(std::move(desc.body))
            , debugName_(desc.debugName) {}

        [[nodiscard]] auto GetCompletable() noexcept -> enki::ICompletable* override {
            return this;
        }

        [[nodiscard]] auto GetCompletable() const noexcept -> const enki::ICompletable* override {
            return this;
        }

        void ExecuteRange(enki::TaskSetPartition range, std::uint32_t threadnum) override {
            auto keepAlive = shared_from_this();
            auto context = owner_.MakeContext(threadnum);
            body_(context, range.start, range.end);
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
                           const char* debugName)
            : enki::IPinnedTask(kMainThreadIndex)
            , owner_(owner)
            , body_(std::move(body))
            , debugName_(debugName) {}

        [[nodiscard]] auto GetCompletable() noexcept -> enki::ICompletable* override {
            return this;
        }

        [[nodiscard]] auto GetCompletable() const noexcept -> const enki::ICompletable* override {
            return this;
        }

        void Execute() override {
            auto keepAlive = shared_from_this();
            auto context = owner_.MakeContext(owner_.CurrentThreadIndex());
            body_(context);
        }

      private:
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
        std::shared_ptr<TaskRecord> task;
    };
#ifdef _MSC_VER
#pragma warning(pop)
#endif

    static_assert(alignof(Slot) == 64, "Slot must stay cache-line aligned");

    [[nodiscard]] auto MakeContext(std::uint32_t workerIndex) const -> JobContext;
    [[nodiscard]] auto CurrentThreadIndex() const noexcept -> std::uint32_t;

    [[nodiscard]] auto MakeCounter(std::size_t slotIndex, std::uint32_t generation) const
        -> JobCounter;
    [[nodiscard]] auto ResolveSlotUnlocked(const JobCounter& counter) -> Slot*;
    [[nodiscard]] auto ResolveSlotUnlocked(const JobCounter& counter) const -> const Slot*;

    auto AcquireSlotUnlocked() -> std::size_t;
    void RecycleCompletedSlotsUnlocked();
    void RecycleSlotUnlocked(std::size_t slotIndex);
    void MarkInlineCompletedUnlocked(std::size_t slotIndex, std::uint32_t generation);
    [[nodiscard]] auto CountIncompleteSlotsUnlocked() const -> std::size_t;
    void RunInlineParallelFor(const ParallelForDesc& desc);

    mutable std::mutex mutex_;
    std::condition_variable submitCv_;
    enki::TaskScheduler scheduler_;
    LifecycleState state_ = LifecycleState::Uninitialized;
    bool singleThread_ = false;
    bool schedulerInitialized_ = false;
    std::uint32_t workerCount_ = 0;
    memory::Allocator* scratchAllocator_ = &memory::GetDefaultAllocator();
    std::size_t pendingEnqueues_ = 0;
    std::vector<Slot> slots_;
    std::vector<std::size_t> freeSlots_;
};

auto JobSystem::Impl::Initialize(const JobSystemDesc& desc) -> Result<void> {
    std::lock_guard lock(mutex_);
    if (state_ == LifecycleState::Running || state_ == LifecycleState::ShuttingDown) {
        return MakeLifecycleError(ErrorCode::JobSystemAlreadyInitialized,
            "JobSystem is already initialized");
    }

    slots_.clear();
    freeSlots_.clear();
    pendingEnqueues_ = 0;
    singleThread_ = desc.singleThread;

    if (singleThread_) {
        schedulerInitialized_ = false;
        workerCount_ = 1;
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
    scheduler_.Initialize(config);

    schedulerInitialized_ = true;
    workerCount_ = taskThreadsToCreate + 1;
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
            slots_.clear();
            freeSlots_.clear();
            return Result<void>::Ok();
        }

        state_ = LifecycleState::ShuttingDown;
        schedulerWasInitialized = schedulerInitialized_;
        submitCv_.wait(lock, [&] { return pendingEnqueues_ == 0; });
    }

    if (schedulerWasInitialized) {
        scheduler_.RunPinnedTasks();
        scheduler_.WaitforAll();
        scheduler_.RunPinnedTasks();
    }

    std::size_t incompleteJobs = 0;
    {
        std::lock_guard lock(mutex_);
        RecycleCompletedSlotsUnlocked();
        incompleteJobs = CountIncompleteSlotsUnlocked();
    }

    if (schedulerWasInitialized) {
        scheduler_.WaitforAllAndShutdown();
    }

    {
        std::lock_guard lock(mutex_);
        slots_.clear();
        freeSlots_.clear();
        schedulerInitialized_ = false;
        singleThread_ = false;
        workerCount_ = 0;
        pendingEnqueues_ = 0;
        state_ = LifecycleState::ShutdownComplete;
    }

    if (incompleteJobs != 0) {
        std::ostringstream stream;
        stream << "Shutdown finished with " << incompleteJobs << " unfinished job(s)";
        return Result<void>::Err(ErrorCode::JobWaitFailed, stream.str());
    }

    return Result<void>::Ok();
}

bool JobSystem::Impl::IsInitialized() const noexcept {
    std::lock_guard lock(mutex_);
    return state_ == LifecycleState::Running;
}

std::uint32_t JobSystem::Impl::WorkerCount() const noexcept {
    std::lock_guard lock(mutex_);
    if (state_ != LifecycleState::Running) {
        return 0;
    }
    return workerCount_;
}

auto JobSystem::Impl::Submit(JobDesc desc) -> Result<JobCounter> {
    if (!desc.body) {
        return Result<JobCounter>::Err(ErrorCode::JobSubmitFailed, "Job body must be set");
    }

    JobCounter counter;
    std::shared_ptr<TaskRecord> task;
    std::shared_ptr<FunctionTask> functionTask;
    std::shared_ptr<PinnedFunctionTask> pinnedTask;
    bool runInline = false;

    {
        std::lock_guard lock(mutex_);
        if (state_ == LifecycleState::Uninitialized) {
            return Result<JobCounter>::Err(ErrorCode::JobSystemNotInitialized,
                "JobSystem must be initialized before Submit");
        }
        if (state_ != LifecycleState::Running) {
            return Result<JobCounter>::Err(ErrorCode::JobSystemShuttingDown,
                "JobSystem is shutting down and rejects new jobs");
        }

        const auto slotIndex = AcquireSlotUnlocked();
        auto& slot = slots_[slotIndex];
        slot.inUse = true;
        slot.inlineComplete = false;
        counter = MakeCounter(slotIndex, slot.generation);

        runInline = singleThread_;
        if (!runInline) {
            if (desc.mainThreadOnly) {
                pinnedTask = std::make_shared<PinnedFunctionTask>(
                    *this, std::move(desc.body), desc.debugName);
                task = pinnedTask;
            } else {
                functionTask =
                    std::make_shared<FunctionTask>(*this, std::move(desc.body), desc.debugName);
                task = functionTask;
            }
            slot.task = task;
            ++pendingEnqueues_;
        }
    }

    if (runInline) {
        auto context = MakeContext(kMainThreadIndex);
        desc.body(context);

        std::lock_guard lock(mutex_);
        MarkInlineCompletedUnlocked(detail::JobCounterAccess::SlotIndex(counter),
            detail::JobCounterAccess::Generation(counter));
        return Result<JobCounter>::Ok(counter);
    }

    if (pinnedTask) {
        scheduler_.AddPinnedTask(pinnedTask.get());
    } else {
        scheduler_.AddTaskSetToPipe(functionTask.get());
    }

    {
        std::lock_guard lock(mutex_);
        --pendingEnqueues_;
    }
    submitCv_.notify_all();

    return Result<JobCounter>::Ok(counter);
}

auto JobSystem::Impl::ParallelFor(ParallelForDesc desc) -> Result<JobCounter> {
    if (!desc.body) {
        return Result<JobCounter>::Err(ErrorCode::JobSubmitFailed, "ParallelFor body must be set");
    }

    JobCounter counter;
    std::shared_ptr<ParallelForTask> task;
    bool runInline = false;

    {
        std::lock_guard lock(mutex_);
        if (state_ == LifecycleState::Uninitialized) {
            return Result<JobCounter>::Err(ErrorCode::JobSystemNotInitialized,
                "JobSystem must be initialized before ParallelFor");
        }
        if (state_ != LifecycleState::Running) {
            return Result<JobCounter>::Err(ErrorCode::JobSystemShuttingDown,
                "JobSystem is shutting down and rejects new jobs");
        }

        const auto slotIndex = AcquireSlotUnlocked();
        auto& slot = slots_[slotIndex];
        slot.inUse = true;
        slot.inlineComplete = false;
        counter = MakeCounter(slotIndex, slot.generation);

        runInline = singleThread_ || desc.count == 0;
        if (!runInline) {
            task = std::make_shared<ParallelForTask>(*this, std::move(desc));
            slot.task = task;
            ++pendingEnqueues_;
        }
    }

    if (runInline) {
        RunInlineParallelFor(desc);

        std::lock_guard lock(mutex_);
        MarkInlineCompletedUnlocked(detail::JobCounterAccess::SlotIndex(counter),
            detail::JobCounterAccess::Generation(counter));
        return Result<JobCounter>::Ok(counter);
    }

    scheduler_.AddTaskSetToPipe(task.get());

    {
        std::lock_guard lock(mutex_);
        --pendingEnqueues_;
    }
    submitCv_.notify_all();

    return Result<JobCounter>::Ok(counter);
}

auto JobSystem::Impl::Wait(const JobCounter& counter) -> Result<void> {
    if (counter.IsNull()) {
        return Result<void>::Ok();
    }

    std::shared_ptr<TaskRecord> task;
    {
        std::lock_guard lock(mutex_);
        if (state_ == LifecycleState::Uninitialized) {
            return Result<void>::Err(ErrorCode::JobSystemNotInitialized,
                "JobSystem must be initialized before Wait");
        }

        auto* slot = ResolveSlotUnlocked(counter);
        if (slot == nullptr) {
            return Result<void>::Ok();
        }
        if (slot->inlineComplete) {
            RecycleSlotUnlocked(detail::JobCounterAccess::SlotIndex(counter));
            return Result<void>::Ok();
        }
        if (slot->task == nullptr) {
            return Result<void>::Err(ErrorCode::JobWaitFailed,
                "Job counter resolved to a slot without task storage");
        }
        if (slot->task->IsComplete()) {
            RecycleSlotUnlocked(detail::JobCounterAccess::SlotIndex(counter));
            return Result<void>::Ok();
        }

        task = slot->task;
    }

    if (schedulerInitialized_) {
        scheduler_.RunPinnedTasks();
        scheduler_.WaitforTask(task->GetCompletable());
        scheduler_.RunPinnedTasks();
    }

    {
        std::lock_guard lock(mutex_);
        auto* slot = ResolveSlotUnlocked(counter);
        if (slot == nullptr) {
            return Result<void>::Ok();
        }
        if (slot->inlineComplete || (slot->task != nullptr && slot->task->IsComplete())) {
            RecycleSlotUnlocked(detail::JobCounterAccess::SlotIndex(counter));
            return Result<void>::Ok();
        }
    }

    return Result<void>::Err(ErrorCode::JobWaitFailed, "Wait returned before job completion");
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
    JobContext context;
    context.workerIndex = workerIndex;
    context.scratchAllocator = scratchAllocator_;
    return context;
}

auto JobSystem::Impl::CurrentThreadIndex() const noexcept -> std::uint32_t {
    if (!schedulerInitialized_) {
        return kMainThreadIndex;
    }

    const auto threadIndex = scheduler_.GetThreadNum();
    return threadIndex == enki::NO_THREAD_NUM ? kMainThreadIndex : threadIndex;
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

        const bool completed = slot.inlineComplete || (slot.task != nullptr && slot.task->IsComplete());
        if (completed) {
            RecycleSlotUnlocked(slotIndex);
        }
    }
}

void JobSystem::Impl::RecycleSlotUnlocked(std::size_t slotIndex) {
    auto& slot = slots_[slotIndex];
    slot.inUse = false;
    slot.inlineComplete = false;
    slot.task.reset();
    slot.generation = NextGeneration(slot.generation);
    freeSlots_.push_back(slotIndex);
}

void JobSystem::Impl::MarkInlineCompletedUnlocked(std::size_t slotIndex, std::uint32_t generation) {
    if (slotIndex >= slots_.size()) {
        return;
    }

    auto& slot = slots_[slotIndex];
    if (!slot.inUse || slot.generation != generation) {
        return;
    }

    slot.inlineComplete = true;
    slot.task.reset();
}

auto JobSystem::Impl::CountIncompleteSlotsUnlocked() const -> std::size_t {
    std::size_t count = 0;
    for (const auto& slot : slots_) {
        if (!slot.inUse) {
            continue;
        }
        if (slot.inlineComplete) {
            continue;
        }
        if (slot.task == nullptr || !slot.task->IsComplete()) {
            ++count;
        }
    }
    return count;
}

void JobSystem::Impl::RunInlineParallelFor(const ParallelForDesc& desc) {
    if (desc.count == 0) {
        return;
    }

    auto context = MakeContext(kMainThreadIndex);
    if (desc.grainSize == 0 || desc.grainSize >= desc.count) {
        desc.body(context, 0, desc.count);
        return;
    }

    for (std::uint32_t begin = 0; begin < desc.count; begin += desc.grainSize) {
        const auto end = std::min(desc.count, begin + desc.grainSize);
        desc.body(context, begin, end);
    }
}

JobSystem::JobSystem() : impl_(std::make_unique<Impl>()) {}

JobSystem::~JobSystem() {
    if (impl_ != nullptr) {
        (void)impl_->Shutdown();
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

auto JobSystem::Submit(JobDesc desc) -> Result<JobCounter> {
    return impl_->Submit(std::move(desc));
}

auto JobSystem::ParallelFor(ParallelForDesc desc) -> Result<JobCounter> {
    return impl_->ParallelFor(std::move(desc));
}

auto JobSystem::Wait(const JobCounter& counter) -> Result<void> {
    return impl_->Wait(counter);
}

bool JobSystem::IsComplete(const JobCounter& counter) const noexcept {
    return impl_->IsComplete(counter);
}

} // namespace duct::jobs
