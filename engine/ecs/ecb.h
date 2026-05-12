#pragma once

#include "engine/core/identity/entity_handle.h"
#include "world.h"

#include <functional>
#include <memory>
#include <type_traits>
#include <utility>
#include <vector>

namespace duct::ecs {

class ECB {
public:
    explicit ECB(World& world);
    ~ECB();

    ECB(const ECB&) = delete;
    ECB& operator=(const ECB&) = delete;

    void CreateEntity();
    void DestroyEntity(EntityHandle entity);

    template <typename T>
    void AddComponent(EntityHandle entity, T&& component);

    template <typename T>
    void RemoveComponent(EntityHandle entity);

    void Playback();
    void Clear();

    [[nodiscard]] bool IsEmpty() const noexcept;

private:
    using Command = std::function<void(World&)>;
    void Enqueue(Command command);

    class Impl;
    std::unique_ptr<Impl> impl_;
};

// ── Template implementation ──

template <typename T>
void ECB::AddComponent(EntityHandle entity, T&& component) {
    using DecayedT = std::decay_t<T>;
    Enqueue([entity, data = DecayedT(std::forward<T>(component))](World& world) mutable {
        (void)world.AddComponent<DecayedT>(entity, std::move(data));
    });
}

template <typename T>
void ECB::RemoveComponent(EntityHandle entity) {
    Enqueue([entity](World& world) {
        (void)world.RemoveComponent<T>(entity);
    });
}

} // namespace duct::ecs
