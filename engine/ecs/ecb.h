#pragma once

#include "engine/core/identity/entity_handle.h"
#include "scheduler_type_id.h"
#include "world.h"

#include "engine/core/error/result.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <new>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

namespace duct::ecs {

/// Entity Command Buffer.
///
/// Records deferred structural mutations (create/destroy entity, add/remove
/// component) and replays them at a sync point. Recording is cheap and does not
/// touch `World`; `Playback()` applies the commands in a deterministic order.
///
/// Internally commands are POD-ish records carrying raw function pointers plus a
/// type-erased payload blob — no `std::function`, so there is no hidden callable
/// state and replay order is fully determined by (stream index, in-stream
/// submission order).
///
/// Multi-stream: the buffer owns N logical streams. Batch 4 sequential execution
/// only records into the owner stream (index 0); the merge/replay logic already
/// handles N streams so a later parallel batch can map worker index → stream
/// without changing replay determinism. Merge order is: all of stream 0 in
/// submission order, then all of stream 1, and so on.
///
/// Error policy: `Playback()` attempts every command, collects failures in
/// deterministic order, and returns `Result<void>::Err` aggregating them. It
/// never silently swallows a failed `World` operation.
class ECB {
public:
    explicit ECB(World& world, std::size_t streamCount = 1);
    ~ECB();

    ECB(const ECB&) = delete;
    ECB& operator=(const ECB&) = delete;

    // ── Recording API (records into `streamIndex`, default owner stream 0) ──
    // Returns Err when `streamIndex` is outside the buffer's configured streams.

    auto CreateEntity(std::size_t streamIndex = 0) -> Result<void>;
    auto DestroyEntity(EntityHandle entity, std::size_t streamIndex = 0) -> Result<void>;

    template <typename T>
    auto AddComponent(EntityHandle entity, T&& component, std::size_t streamIndex = 0)
        -> Result<void>;

    template <typename T>
    auto RemoveComponent(EntityHandle entity, std::size_t streamIndex = 0) -> Result<void>;

    /// Apply all recorded commands (deterministic merge order) and clear the
    /// buffer. Returns Err aggregating any per-command failures; the buffer is
    /// cleared regardless so it is reusable next frame.
    auto Playback() -> Result<void>;

    /// Discard all recorded commands without applying them.
    void Clear();

    [[nodiscard]] auto IsEmpty() const noexcept -> bool;

    [[nodiscard]] auto StreamCount() const noexcept -> std::size_t;

private:
    enum class Op : std::uint8_t { CreateEntity, DestroyEntity, AddComponent, RemoveComponent };

    // Owning, correctly-typed deleter for the payload blob (calls ~T then frees
    // with matching alignment). Commands without a payload use a no-op deleter.
    using BlobPtr = std::unique_ptr<void, void (*)(void*) noexcept>;
    using ApplyAddFn = Result<void> (*)(World&, EntityHandle, void* data);
    using RemoveFn = Result<void> (*)(World&, EntityHandle);

    static void NoopFree(void* /*p*/) noexcept {}

    template <typename T>
    static void FreeBlob(void* p) noexcept {
        auto* typed = static_cast<T*>(p);
        typed->~T();
        ::operator delete(static_cast<void*>(typed), std::align_val_t{alignof(T)});
    }

    template <typename T>
    static auto ApplyAdd(World& world, EntityHandle entity, void* data) -> Result<void> {
        auto& value = *static_cast<T*>(data);
        auto result = world.AddComponent<T>(entity, std::move(value));
        if (result.IsErr()) {
            return Result<void>::Err(result.GetError(), std::string(result.GetMessage()));
        }
        return Result<void>::Ok();
    }

    template <typename T>
    static auto ApplyRemove(World& world, EntityHandle entity) -> Result<void> {
        return world.RemoveComponent<T>(entity);
    }

    struct Command {
        Op op;
        EntityHandle entity;
        ComponentTypeId componentType = 0; // diagnostics; 0 for create/destroy
        BlobPtr data{nullptr, &NoopFree};
        ApplyAddFn applyAdd = nullptr;
        RemoveFn remove = nullptr;
    };

    [[nodiscard]] auto ValidateStreamIndex(std::size_t streamIndex) const -> Result<void>;
    auto Enqueue(std::size_t streamIndex, Command&& command) -> Result<void>;

    class Impl;
    std::unique_ptr<Impl> impl_;
};

// ── Template implementation ──

template <typename T>
auto ECB::AddComponent(EntityHandle entity, T&& component, std::size_t streamIndex)
    -> Result<void> {
    using DecayedT = std::decay_t<T>;

    auto streamResult = ValidateStreamIndex(streamIndex);
    if (streamResult.IsErr()) {
        return streamResult;
    }

    // Allocate a correctly-aligned blob and move-construct the component into it.
    void* raw = ::operator new(sizeof(DecayedT), std::align_val_t{alignof(DecayedT)});
    new (raw) DecayedT(std::forward<T>(component));

    Command command;
    command.op = Op::AddComponent;
    command.entity = entity;
    command.componentType = ComponentTypeIdOf<DecayedT>();
    command.data = BlobPtr(raw, &FreeBlob<DecayedT>);
    command.applyAdd = &ApplyAdd<DecayedT>;
    return Enqueue(streamIndex, std::move(command));
}

template <typename T>
auto ECB::RemoveComponent(EntityHandle entity, std::size_t streamIndex) -> Result<void> {
    Command command;
    command.op = Op::RemoveComponent;
    command.entity = entity;
    command.componentType = ComponentTypeIdOf<T>();
    command.remove = &ApplyRemove<T>;
    return Enqueue(streamIndex, std::move(command));
}

} // namespace duct::ecs
