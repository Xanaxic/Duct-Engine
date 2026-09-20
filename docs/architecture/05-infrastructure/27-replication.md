---
id: replication
layer: 12
title: Replication
status: v0
path: engine/replication/
group: infrastructure
cmake_targets: [duct_replication]
depends_on: [core, ecs, scene, networking]
standards:
  layer-discipline: implements
  result-error-handling: implements
  stable-guid-identity: implements
  versioned-persistent-format: n/a
  components-pure-data: n/a
---

# L12: Replication

## 职责

`duct_replication` is the N2 replication pilot. It proves the long-term seam between
reflection metadata, scene identity, ECS simulation systems, and networking wire primitives without
pulling scene/ECS dependencies down into `duct_networking`.

Current v0 scope:

1. Select replicated component properties from reflection metadata.
2. Encode/decode announce packets that reconcile wire identity with scene identity.
3. Encode/decode full snapshot packets through explicit little-endian wire primitives.
4. Capture replicated component state from a host `World`.
5. Apply snapshot state to a client `World` through type-erased component accessors.
6. Expose thin ECS `System` shells that register into `ecs::SimulationDomain`.

This module is not a full multiplayer stack. Delta compression, sessions, sockets, RPC, prediction,
interest management, spawn/despawn policy, ownership/authority, rollback, and security policy remain
future work.

## 依赖

- `duct_core` - `Result<T>`, `TypeRegistry`, reflection metadata, `SceneEntityId`, math values.
- `duct_ecs` - `World`, `System`, `SystemAccess`, `SimulationDomain`, and host-side
  `SimulationStep` resource access for capture.
- `duct_scene` - `SceneWorld` announce lookup, `Transform`, and transform dirty protocol.
- `duct_networking` - session-scoped wire ids, `NetworkTick`, `PacketWriter`/`PacketReader`,
  and `LoopbackTransport`.

`duct_networking` deliberately stays lower-level and does not depend on this module. Replication is a
higher-level L12 sibling that consumes networking primitives plus scene/ECS state.

## 模块划分

| File | Current responsibility |
|---|---|
| `replication_component_set.*` | Explicit registration point for component read/write accessors used by replication. |
| `replication_schema.*` | Builds schema from reflected properties tagged `PropertyHints::Replicated` and computes stable schema hashes. |
| `replication_value_codec.*` | Encodes supported property values as explicit wire fields, not raw memory copies. |
| `replication_wire.*` | Packet header and identity wire helpers shared by announce/snapshot packets. |
| `replication_id_map.*` | Runtime `NetworkEntityId <-> EntityHandle` map. |
| `announce.*` | Control packet that maps `NetworkEntityId` to `SceneEntityId`, then resolves local `EntityHandle`. |
| `snapshot.*` | Full-state snapshot packet envelope and payload codec. |
| `capture.*` | Host-side state capture from `World` + schema + component set + id map. |
| `apply.*` | Client-side snapshot application (staged resolve/decode, then commit) and transform dirty marking. |
| `replication_system.*` | ECS system shells for capture/apply registration in `SimulationDomain`. |

## Public API Shape

```cpp
namespace duct::replication {
class ComponentSet {
public:
    template <typename T>
    auto RegisterComponent() -> Result<void>;
};

auto BuildSchema(const core::TypeRegistry& typeRegistry,
                            const ComponentSet& componentSet)
    -> Result<Schema>;

auto EncodeAnnounce(std::span<const AnnounceEntry> entries) -> Result<std::vector<std::byte>>;
auto ApplyAnnounce(std::span<const std::byte> bytes,
                   scene::World& clientSceneWorld,
                   IdMap& idMap) -> Result<void>;

auto CaptureSnapshot(const ecs::World& world,
                     const Schema& schema,
                     const ComponentSet& componentSet,
                     const IdMap& idMap,
                     networking::NetworkTick tick) -> Result<SnapshotPayload>;

auto EncodeSnapshot(const SnapshotPayload& payload) -> Result<std::vector<std::byte>>;
auto ApplySnapshot(std::span<const std::byte> bytes,
                   ecs::World& world,
                   const Schema& schema,
                   const ComponentSet& componentSet,
                   const IdMap& idMap) -> Result<void>;

class CaptureSystem final : public ecs::System {
public:
    CaptureSystem(ecs::World& world,
                             const Schema& schema,
                             const ComponentSet& componentSet,
                             const IdMap& idMap,
                             networking::LoopbackTransport& transport);
};

class ApplySystem final : public ecs::System {
public:
    ApplySystem(ecs::World& world,
                           const Schema& schema,
                           const ComponentSet& componentSet,
                           const IdMap& idMap,
                           networking::LoopbackTransport& transport);
};
}
```

The exact code API remains authoritative in `engine/replication/*.h`.

## Identity Contract

`NetworkEntityId` is a session-scoped runtime wire id. It is not stable, not persistent, and not a
substitute for scene identity. The durable identity in this pilot is `SceneEntityId`.

The announce flow is:

1. Host sends `(NetworkEntityId, SceneEntityId)`.
2. Client resolves `SceneEntityId` through `SceneWorld`.
3. Client inserts `NetworkEntityId -> EntityHandle` into `IdMap`.
4. Later snapshots carry only `NetworkEntityId`.

If the client cannot resolve the announced scene id, applying the announce returns
`EntityNotFound`. If a snapshot arrives before the mapping exists, applying the snapshot also
returns `EntityNotFound`. Tests keep this negative case explicit so identity is never hand-filled in
the e2e path.

`BuildSchema` rejects replicated properties for which `CanWrite()` is false (including ReadOnly
and hidden properties), as well as properties without offset write access or a registered setter.
Known non-committable schemas fail before any client data is modified.
This does not add rollback for future fallible setters.

Snapshot apply is staged. `ApplySnapshot` first resolves every entity, matches schema hashes,
decodes every component payload, looks up every component instance, and validates the Transform
dirty target for every staged Transform write. That parse/resolve/decode phase is atomic at packet
granularity: a failure there (unknown id or type, hash mismatch, bad payload, missing component,
invalid Transform dirty target) leaves the client `World` unchanged instead of half-applying earlier
entities or components. Only a fully resolved packet reaches the commit phase, which writes all
staged values first and then marks Transform entities dirty; the value writes cannot fail on the
current pilot path, and the dirty precondition was already established during staging, so that
commit boundary is not covered by the packet-level guarantee.
Announce apply keeps the same staging shape before inserting id-map entries.

## Simulation Contract

Capture/apply are available as pure functions for testability, but the production seam is the ECS
system shell:

- `CaptureSystem` reads `SimulationStep` from the host `World` and uses its tick for the
  snapshot.
- `ApplySystem` is registered into the client `SimulationDomain`; it polls transport and
  applies snapshots, but it does not read `SimulationStep` because apply v0 does not consume tick,
  dt, or interpolation state.
- Tests instantiate one `SimulationDomain` per peer and call `Step(fixedDt, tick)` instead of
  passing tick as an external test parameter.

Transport, schema, component set, and id map are constructor-borrowed members of the system shells.
They are not ECS resources. `DeclareAccess()` describes ECS state only, while
`requiresSyncPoint/mainThreadOnly` mark the external transport side effect boundary.

`ApplySystem::OnUpdate()` consumes at most one transport packet per simulation step in
the N2 pilot. This keeps the loopback/full-snapshot contract deterministic while the protocol has no
receiver-side dispatcher. Future announce/spawn/delta work must define an explicit drain policy
(single packet, bounded drain, or channel/packet-kind dispatch) before changing this behavior.

## Wire Contract

All multi-byte fields are serialized through `networking::PacketWriter` /
`networking::PacketReader` little-endian methods. Packets start with:

```text
u8 packetKind
u16 replicationWireVersion
```

Current packet kinds:

| Kind | Value | Purpose |
|---|---:|---|
| Announce | 1 | `NetworkEntityId` plus `SceneEntityId` mapping. |
| Snapshot | 2 | Full replicated component state for mapped entities. |

Snapshot payloads include `schemaHash` per component. The hash is computed from the component type,
property names, property types, enum hashes, versions, and wire sizes. It does not include local
memory offsets or storage sizes.

## Supported Values

Current property value support is deliberately narrow:

| Property type | Wire shape |
|---|---|
| `Float3` | three little-endian `f32` fields |
| `Quat` | four little-endian `f32` fields |

Unsupported reflected property types return explicit `Err`; they are not silently skipped once
marked `Replicated`.

## Current Tests

- `unit/replication` covers schema selection/audit, value codec, wire header, id map, announce,
  snapshot, capture/apply, and ECS system access contracts.
- `integration/replication` covers two peers with two `SceneWorld`s, two `SimulationDomain`s, a
  shared `LoopbackTransport`, announce-driven identity reconciliation, host
  `VelocityIntegrator -> Transform -> snapshot -> client LocalToWorld`, and the negative
  no-announce snapshot path.

## 设计决策

| Decision | Rationale |
|---|---|
| Replication is a separate `duct_replication` target | Keeps `duct_networking` free of scene/ECS dependencies while allowing replication to compose networking, scene, ECS, and reflection. |
| `NetworkEntityId` is runtime-only | Prevents wire ids from becoming persistent identity or path/hash shortcuts. |
| Announce resolves through `SceneEntityId` | Uses the existing stable scene identity contract and proves host/client local handles can differ. |
| Replicated component set is explicit | A component is replicable only when read/write accessors and schema participation are registered at the same point. |
| Wire codec is field-based | Avoids ABI/padding/endian dependence from raw component memory copies. |
| Snapshot is full-state in v0 | Establishes identity/schema/wire/system boundaries before delta compression or interest policy. |
| Apply consumes one packet per step in N2 | Avoids inventing a drain/dispatch policy before announce/spawn/delta channels exist. |
| Snapshot apply stages before it commits | Resolve/decode failures must not leave earlier entities or components half-written; the client world changes only after the whole packet resolves. |
| Transport is not an ECS resource | `SystemAccess` remains a truthful contract for ECS state; external side effects are marked with sync/main-thread flags. |
| Capture tick comes from `SimulationStep` | Prevents tests or callers from hand-feeding replication tick outside the fixed-step domain. |

## 后续扩展

- Delta compression and per-client baselines.
- Spawn/despawn protocol and prefab/materialized entity policy.
- Real transport abstraction beyond single-endpoint loopback.
- Ownership/authority and client command validation.
- Interpolation/prediction/reconciliation.
- Interest management and bandwidth budgets.
- Replication profiler and debug tooling.
