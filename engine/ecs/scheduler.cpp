#include "scheduler.h"
#include "world.h"

#include "engine/core/log/log.h"

#include <algorithm>
#include <array>
#include <queue>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace duct::ecs {

namespace {
[[maybe_unused]] constexpr log::Category kLogCategory{"Scheduler"};
} // namespace

struct Scheduler::Impl {
    World& world;
    ECB ecb;

    struct Registered {
        SystemId id;
        System* system;
        Stage stage;
        SystemAccess access;
    };

    // All registered systems, indexed by SystemId (id == index in this vector).
    std::vector<Registered> systems;
    std::vector<std::pair<SystemId, SystemId>> dependencies;

    // Per-stage execution buckets, filled by Build(). Each bucket is an ordered
    // list of SystemIds; buckets within a stage run in order.
    std::array<std::vector<std::vector<SystemId>>, kStageCount> stageBuckets;

    bool built = false;

    explicit Impl(World& w) : world(w), ecb(w) {}

    [[nodiscard]] auto StageIndex(Stage stage) const -> std::size_t {
        return static_cast<std::size_t>(stage);
    }
};

Scheduler::Scheduler(World& world) : impl_(std::make_unique<Impl>(world)) {}
Scheduler::~Scheduler() = default;

auto Scheduler::RegisterSystem(Stage stage, System& system) -> SystemId {
    const auto id = static_cast<SystemId>(impl_->systems.size());
    impl_->systems.push_back(Impl::Registered{id, &system, stage, system.DeclareAccess()});
    impl_->built = false;
    return id;
}

auto Scheduler::AddDependency(SystemId before, SystemId after) -> Result<void> {
    if (before == after) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Scheduler dependency cannot target the same system",
                                 duct::ErrorSubsystem::ECS);
    }
    if (before >= impl_->systems.size() || after >= impl_->systems.size()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Scheduler dependency references an unknown system id",
                                 duct::ErrorSubsystem::ECS);
    }
    if (impl_->systems[before].stage != impl_->systems[after].stage) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Scheduler dependency crosses stage boundaries",
                                 duct::ErrorSubsystem::ECS);
    }

    impl_->dependencies.emplace_back(before, after);
    impl_->built = false;
    return Result<void>::Ok();
}

auto Scheduler::GetECB() noexcept -> ECB& {
    return impl_->ecb;
}

namespace {

// Returns true if two access sets conflict: any write that overlaps another
// system's read or write of the same component, or the same for resources.
auto AccessConflicts(const SystemAccess& a, const SystemAccess& b) -> bool {
    const auto overlaps = [](const std::vector<std::uint32_t>& lhs,
                             const std::vector<std::uint32_t>& rhs) -> bool {
        for (auto x : lhs) {
            if (std::find(rhs.begin(), rhs.end(), x) != rhs.end()) {
                return true;
            }
        }
        return false;
    };

    // write/write or read/write on components.
    if (overlaps(a.writes, b.writes))
        return true;
    if (overlaps(a.writes, b.reads))
        return true;
    if (overlaps(a.reads, b.writes))
        return true;

    // write/write or read/write on resources.
    if (overlaps(a.writesResource, b.writesResource))
        return true;
    if (overlaps(a.writesResource, b.readsResource))
        return true;
    if (overlaps(a.readsResource, b.writesResource))
        return true;

    return false;
}

} // namespace

auto Scheduler::Build() -> Result<void> {
    for (auto& buckets : impl_->stageBuckets) {
        buckets.clear();
    }

    // Build and bucket each stage independently.
    for (std::size_t stageIdx = 0; stageIdx < kStageCount; ++stageIdx) {
        // Collect the systems registered into this stage, in registration order.
        std::vector<SystemId> stageSystems;
        for (const auto& reg : impl_->systems) {
            if (impl_->StageIndex(reg.stage) == stageIdx) {
                stageSystems.push_back(reg.id);
            }
        }
        if (stageSystems.empty()) {
            continue;
        }

        // Adjacency: edge u -> v means u must run before v. Conflict edges use
        // registration order only when explicit or earlier transitive edges have
        // not already established an order for the pair.
        std::unordered_map<SystemId, std::vector<SystemId>> adjacency;
        std::unordered_map<SystemId, int> indegree;
        for (auto id : stageSystems) {
            adjacency[id] = {};
            indegree[id] = 0;
        }

        const auto inThisStage = [&](SystemId id) -> bool {
            return std::find(stageSystems.begin(), stageSystems.end(), id) != stageSystems.end();
        };

        // Deduplicating edge insert.
        const auto addEdge = [&](SystemId from, SystemId to) {
            if (from == to)
                return;
            auto& outs = adjacency[from];
            if (std::find(outs.begin(), outs.end(), to) == outs.end()) {
                outs.push_back(to);
                indegree[to] += 1;
            }
        };

        const auto hasPath = [&](SystemId from, SystemId to) -> bool {
            if (from == to) {
                return true;
            }

            std::queue<SystemId> pending;
            std::unordered_set<SystemId> visited;
            pending.push(from);
            visited.insert(from);

            while (!pending.empty()) {
                const SystemId current = pending.front();
                pending.pop();

                const auto adjacencyIt = adjacency.find(current);
                if (adjacencyIt == adjacency.end()) {
                    continue;
                }
                for (auto successor : adjacencyIt->second) {
                    if (successor == to) {
                        return true;
                    }
                    if (visited.insert(successor).second) {
                        pending.push(successor);
                    }
                }
            }

            return false;
        };

        // 1. Explicit before/after edges (these may introduce cycles).
        for (auto id : stageSystems) {
            const auto& access = impl_->systems[id].access;
            for (auto other : access.before) {
                if (!inThisStage(other)) {
                    return Result<void>::Err(ErrorCode::InvalidData,
                                             "System " + std::to_string(id) +
                                                 " declares before=" + std::to_string(other) +
                                                 " which is not in the same stage",
                                             duct::ErrorSubsystem::ECS);
                }
                addEdge(id, other);
            }
            for (auto other : access.after) {
                if (!inThisStage(other)) {
                    return Result<void>::Err(ErrorCode::InvalidData,
                                             "System " + std::to_string(id) +
                                                 " declares after=" + std::to_string(other) +
                                                 " which is not in the same stage",
                                             duct::ErrorSubsystem::ECS);
                }
                addEdge(other, id);
            }
        }
        for (const auto& [before, after] : impl_->dependencies) {
            if (inThisStage(before)) {
                addEdge(before, after);
            }
        }

        // 2. Conflict edges between every ordered pair. If explicit constraints
        // already order the pair, keep that order; otherwise fall back to
        // registration order (low id -> high id) for deterministic serialization.
        for (std::size_t i = 0; i < stageSystems.size(); ++i) {
            for (std::size_t j = i + 1; j < stageSystems.size(); ++j) {
                const SystemId lo = stageSystems[i];
                const SystemId hi = stageSystems[j];
                if (AccessConflicts(impl_->systems[lo].access, impl_->systems[hi].access)) {
                    if (hasPath(lo, hi) || hasPath(hi, lo)) {
                        continue;
                    }
                    addEdge(lo, hi);
                }
            }
        }

        // 3. Deterministic Kahn topological sort into buckets. Each bucket is the
        //    set of currently-indegree-0 nodes, sorted by SystemId for stability.
        std::vector<std::vector<SystemId>> buckets;
        std::size_t processed = 0;
        std::unordered_map<SystemId, int> remaining = indegree;

        std::vector<SystemId> ready;
        for (auto id : stageSystems) {
            if (remaining[id] == 0)
                ready.push_back(id);
        }
        std::sort(ready.begin(), ready.end());

        while (!ready.empty()) {
            buckets.push_back(ready);
            processed += ready.size();

            std::vector<SystemId> next;
            for (auto id : ready) {
                for (auto succ : adjacency[id]) {
                    if (--remaining[succ] == 0) {
                        next.push_back(succ);
                    }
                }
            }
            std::sort(next.begin(), next.end());
            ready = std::move(next);
        }

        if (processed != stageSystems.size()) {
            // Remaining nodes with indegree > 0 form one or more cycles. Recover a
            // representative cycle path for the error message.
            std::string cyclePath;
            std::unordered_set<SystemId> inCycle;
            for (auto id : stageSystems) {
                if (remaining[id] > 0)
                    inCycle.insert(id);
            }
            // Walk edges among cycle nodes to produce a readable path.
            if (!inCycle.empty()) {
                SystemId start = *std::min_element(inCycle.begin(), inCycle.end());
                SystemId cur = start;
                std::unordered_set<SystemId> visited;
                while (visited.insert(cur).second) {
                    cyclePath += std::to_string(cur) + " -> ";
                    SystemId nextNode = cur;
                    for (auto succ : adjacency[cur]) {
                        if (inCycle.count(succ) != 0) {
                            nextNode = succ;
                            break;
                        }
                    }
                    if (nextNode == cur)
                        break;
                    cur = nextNode;
                    if (cur == start) {
                        cyclePath += std::to_string(start);
                        break;
                    }
                }
            }
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Cycle detected in stage " + std::to_string(stageIdx) +
                                         " among before/after constraints: " + cyclePath,
                                     duct::ErrorSubsystem::ECS);
        }

        impl_->stageBuckets[stageIdx] = std::move(buckets);
    }

    impl_->built = true;
    return Result<void>::Ok();
}

auto Scheduler::Execute() -> Result<void> {
    if (!impl_->built) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Scheduler::Execute called before a successful Build",
                                 duct::ErrorSubsystem::ECS);
    }

    for (std::size_t stageIdx = 0; stageIdx < kStageCount; ++stageIdx) {
        const auto& buckets = impl_->stageBuckets[stageIdx];
        for (const auto& bucket : buckets) {
            bool bucketNeedsSync = false;
            // Sequential execution: run each system in id order within the bucket.
            for (auto id : bucket) {
                impl_->systems[id].system->OnUpdate();
                if (impl_->systems[id].access.requiresSyncPoint) {
                    bucketNeedsSync = true;
                }
            }

            // Sync point: play back any deferred structural mutations before the
            // next bucket observes World.
            if (bucketNeedsSync && !impl_->ecb.IsEmpty()) {
                auto playback = impl_->ecb.Playback();
                if (playback.IsErr()) {
                    return duct::PropagateError(std::move(playback).TakeError(),
                                                "ECB sync-point playback failed in stage " +
                                                    std::to_string(stageIdx));
                }
            }
        }
    }

    // End-of-frame sync: flush anything left in the ECB.
    if (!impl_->ecb.IsEmpty()) {
        auto playback = impl_->ecb.Playback();
        if (playback.IsErr()) {
            return duct::PropagateError(std::move(playback).TakeError(),
                                        "ECB end-of-frame playback failed");
        }
    }

    // Preserve registration-order error priority after all execution and ECB cleanup.
    for (const auto& entry : impl_->systems) {
        auto error = entry.system->LastError();
        if (error.IsErr()) {
            return error;
        }
    }
    return Result<void>::Ok();
}

auto Scheduler::BucketCount(Stage stage) const -> std::size_t {
    return impl_->stageBuckets[impl_->StageIndex(stage)].size();
}

auto Scheduler::BucketSystems(Stage stage, std::size_t bucketIndex) const -> std::vector<SystemId> {
    const auto& buckets = impl_->stageBuckets[impl_->StageIndex(stage)];
    if (bucketIndex >= buckets.size()) {
        return {};
    }
    return buckets[bucketIndex];
}

} // namespace duct::ecs
