#pragma once

#include "engine/core/error/result.h"

#include "scheduler_type_id.h"

#include <vector>

namespace duct::ecs {

class World;

/// Declarative description of what a system reads and writes, plus explicit
/// ordering constraints. The scheduler uses this to build a deterministic DAG
/// and detect read/write conflicts. Access must be declared explicitly (not
/// inferred from queries) so it is auditable and tooling-visible.
struct SystemAccess {
    std::vector<ComponentTypeId> reads;
    std::vector<ComponentTypeId> writes;
    std::vector<ResourceTypeId> readsResource;
    std::vector<ResourceTypeId> writesResource;
    std::vector<SystemId> before;   // this system runs before these
    std::vector<SystemId> after;    // this system runs after these
    bool requiresSyncPoint = false; // force ECB playback / barrier after this system
    // Constraint for future parallel scheduling; Execute currently runs every system
    // sequentially on its calling thread.
    bool mainThreadOnly = false;

    // ── Fluent builders (optional sugar over the vectors above) ──

    template <typename T> auto Reads() -> SystemAccess& {
        reads.push_back(ComponentTypeIdOf<T>());
        return *this;
    }

    template <typename T> auto Writes() -> SystemAccess& {
        writes.push_back(ComponentTypeIdOf<T>());
        return *this;
    }

    template <typename R> auto ReadsResource() -> SystemAccess& {
        readsResource.push_back(ResourceTypeIdOf<R>());
        return *this;
    }

    template <typename R> auto WritesResource() -> SystemAccess& {
        writesResource.push_back(ResourceTypeIdOf<R>());
        return *this;
    }
};

class System {
  public:
    explicit System(World& world);
    virtual ~System() = default;

    System(const System&) = delete;
    System& operator=(const System&) = delete;

    virtual void OnUpdate() = 0;

    /// Declare the component/resource access and ordering constraints for this
    /// system. Required for any system registered with the scheduler — there is
    /// no implicit/inferred access. Pure virtual so existing and new systems
    /// must state their access explicitly (compile-time enforced).
    [[nodiscard]] virtual auto DeclareAccess() const -> SystemAccess = 0;

    /// Optional recoverable error reported by the most recent OnUpdate().
    /// Systems that cannot fail use the default Ok result.
    [[nodiscard]] virtual auto LastError() const -> Result<void>;

  protected:
    World& world_;
};

} // namespace duct::ecs
