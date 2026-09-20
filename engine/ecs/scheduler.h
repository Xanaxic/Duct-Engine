#pragma once

#include "ecb.h"
#include "scheduler_type_id.h"
#include "system.h"

#include "engine/core/error/result.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace duct::ecs {

class World;

/// Fixed, ordered frame stages. Systems are registered into exactly one stage;
/// stages always execute in this order.
enum class Stage : std::uint8_t {
    PreUpdate = 0, ///< Input snapshots, time, transient cleanup, event ingress.
    Update,        ///< Gameplay, AI, animation inputs, state machines.
    PostUpdate,    ///< Transform propagation, physics writeback, spatial updates.
    PreRender,     ///< Visibility, LOD, render-data extraction inputs.
    EndFrame,      ///< Deferred cleanup, callbacks, diagnostics, retirement.
};

inline constexpr std::size_t kStageCount = 5;

/// Sequential ECS scheduler.
///
/// Turns registered systems + their declared access into a deterministic stage
/// DAG, detects read/write conflicts and cycles, and executes systems bucket by
/// bucket. Execution is strictly sequential: no JobSystem, no parallelism. The
/// bucket structure is built so a future parallel scheduler can parallelize
/// conflict-free buckets without changing the access contract.
///
/// The scheduler owns an ECB exposed via GetECB(); systems that defer structural
/// mutation enqueue into it, and the scheduler plays it back at sync points
/// (after any bucket containing a system that declared requiresSyncPoint, and at
/// the end of execution). Systems that mutate World directly simply leave the
/// ECB empty.
class Scheduler {
  public:
    explicit Scheduler(World& world);
    ~Scheduler();

    Scheduler(const Scheduler&) = delete;
    Scheduler& operator=(const Scheduler&) = delete;

    /// Register a system into a stage. Returns the assigned SystemId (stable for
    /// this scheduler instance, usable in another system's before/after). The
    /// scheduler does not take ownership; the System must outlive the scheduler.
    /// Registering invalidates a prior Build(); call Build() again before Execute().
    auto RegisterSystem(Stage stage, System& system) -> SystemId;

    /// Add an explicit orchestration edge: `before` must run before `after`.
    /// Both systems must already be registered in the same stage.
    auto AddDependency(SystemId before, SystemId after) -> Result<void>;

    /// Build the per-stage DAGs: validate ids, add explicit and conflict edges,
    /// detect cycles, and compute deterministic execution buckets. Returns Err
    /// (InvalidData) with a descriptive message — including the cycle path — on
    /// failure.
    auto Build() -> Result<void>;

    /// Execute all stages in order, each as its sequence of buckets. Plays back
    /// the ECB at sync points. Returns Err if Build() has not succeeded since the
    /// last registration, or if an ECB sync-point playback fails (subsequent
    /// systems in the run are not executed). After successful execution and ECB
    /// playback, returns the first System::LastError() in registration order.
    auto Execute() -> Result<void>;

    /// The scheduler-owned command buffer for deferred structural mutation.
    [[nodiscard]] auto GetECB() noexcept -> ECB&;

    /// Number of buckets computed for a stage (diagnostics/tests). Zero before a
    /// successful Build().
    [[nodiscard]] auto BucketCount(Stage stage) const -> std::size_t;

    /// Ordered SystemIds in a given bucket of a stage (diagnostics/tests).
    [[nodiscard]] auto BucketSystems(Stage stage, std::size_t bucketIndex) const
        -> std::vector<SystemId>;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace duct::ecs
