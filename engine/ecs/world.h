#pragma once

#include "engine/core/error/result.h"
#include "engine/core/identity/entity_handle.h"
#include "engine/ecs/scheduler_type_id.h"

#include <entt/entt.hpp>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>

namespace duct::ecs {

struct ComponentPresence {
    ComponentTypeId type{};
    std::string_view diagnosticName{};
    const void* instance = nullptr;
};

namespace detail {

template <typename T> auto ComponentDiagnosticName() noexcept -> std::string_view {
#if defined(_MSC_VER)
    constexpr std::string_view signature = __FUNCSIG__;
    constexpr std::string_view prefix = "ComponentDiagnosticName<";
#else
    constexpr std::string_view signature = __PRETTY_FUNCTION__;
    constexpr std::string_view prefix = "ComponentDiagnosticName() [with T = ";
#endif
    constexpr auto begin = signature.find(prefix);
    if constexpr (begin == std::string_view::npos) {
        return "<component>";
    }
    constexpr auto valueBegin = begin + prefix.size();
#if defined(_MSC_VER)
    constexpr auto valueEnd = signature.find('>', valueBegin);
#else
    constexpr auto valueEnd = signature.find(';', valueBegin);
#endif
    if constexpr (valueEnd == std::string_view::npos || valueEnd <= valueBegin) {
        return "<component>";
    }
    return signature.substr(valueBegin, valueEnd - valueBegin);
}

inline auto IsHandleInEnttRange(EntityHandle h) noexcept -> bool {
    if (h.index == 0) {
        return false;
    }
    using Traits = entt::entt_traits<entt::entity>;
    return static_cast<std::uint64_t>(h.index - 1) <=
               static_cast<std::uint64_t>(Traits::entity_mask) &&
           static_cast<std::uint64_t>(h.generation) <=
               static_cast<std::uint64_t>(Traits::version_mask);
}

inline auto ToEnttEntity(EntityHandle h) -> entt::entity {
    if (!IsHandleInEnttRange(h)) {
        return entt::null;
    }
    using Traits = entt::entt_traits<entt::entity>;
    return Traits::construct(static_cast<Traits::entity_type>(h.index - 1),
                             static_cast<Traits::version_type>(h.generation));
}

inline auto FromEnttEntity(entt::entity e) -> EntityHandle {
    if (e == entt::null) {
        return EntityHandle::Null();
    }
    return EntityHandle{
        .index = static_cast<std::uint32_t>(entt::to_entity(e)) + 1,
        .generation = static_cast<std::uint32_t>(entt::to_version(e)),
    };
}

} // namespace detail

class World {
  public:
    World();
    ~World();

    World(const World&) = delete;
    World& operator=(const World&) = delete;
    World(World&&) noexcept;
    World& operator=(World&&) noexcept;

    // ── Entity operations ──
    [[nodiscard]] auto CreateEntity() -> EntityHandle;
    auto DestroyEntity(EntityHandle entity) -> Result<void>;
    [[nodiscard]] auto DestroyEntities(std::span<const EntityHandle> entities) -> Result<void>;

    [[nodiscard]] auto IsEntityValid(EntityHandle entity) const noexcept -> bool;

    // ── Component operations ──
    template <typename T, typename... Args>
    auto AddComponent(EntityHandle entity, Args&&... args) -> Result<std::reference_wrapper<T>>;

    template <typename T> auto RemoveComponent(EntityHandle entity) -> Result<void>;

    template <typename T>
    [[nodiscard]] auto GetComponent(EntityHandle entity) -> Result<std::reference_wrapper<T>>;

    template <typename T>
    [[nodiscard]] auto GetComponent(EntityHandle entity) const
        -> Result<std::reference_wrapper<const T>>;

    template <typename T>
    [[nodiscard]] auto HasComponent(EntityHandle entity) const noexcept -> bool;

    // ── Singleton components ──
    template <typename T, typename... Args> auto SetSingleton(Args&&... args) -> T&;

    template <typename T, typename... Args> auto GetOrCreateSingleton(Args&&... args) -> T&;

    template <typename T> [[nodiscard]] auto GetSingleton() -> Result<std::reference_wrapper<T>>;

    template <typename T>
    [[nodiscard]] auto GetSingleton() const -> Result<std::reference_wrapper<const T>>;

    // ── Query ──
    template <typename T> [[nodiscard]] auto TryGetComponent(EntityHandle entity) noexcept -> T*;

    template <typename T>
    [[nodiscard]] auto TryGetComponent(EntityHandle entity) const noexcept -> const T*;

    template <typename... T>
    [[nodiscard]] auto HasAllComponents(EntityHandle entity) const noexcept -> bool;

    /// Whether the component query used by ForEachEntityWith contains any entity.
    template <typename... Component> [[nodiscard]] auto HasEntitiesWith() const -> bool;

    template <typename... Component, typename Fn> void ForEachEntityWith(Fn&& func);

    template <typename... Component, typename Fn> void ForEachEntityWith(Fn&& func) const;

    [[nodiscard]] auto ForEachComponentOnEntity(
        EntityHandle entity,
        const std::function<Result<void>(const ComponentPresence&)>& visit) const -> Result<void>;

    // ── Bulk operations ──
    void Clear();

    // ── Capacity ──
    [[nodiscard]] auto GetEntityCount() const noexcept -> std::size_t;

  private:
    using ComponentInstanceAccessor = const void* (*)(const entt::registry::common_type&,
                                                      entt::entity) noexcept;

    struct ComponentStorageMetadata {
        ComponentTypeId type{};
        std::string diagnosticName{};
        ComponentInstanceAccessor instanceAccessor = nullptr;
    };

    [[nodiscard]] auto RegisterComponentStorage(entt::id_type storageId, ComponentTypeId type,
                                                std::string_view diagnosticName,
                                                ComponentInstanceAccessor instanceAccessor)
        -> Result<void>;

    template <typename T>
    static auto GetComponentInstance(const entt::registry::common_type& storage,
                                     entt::entity entity) noexcept -> const void* {
        return storage.value(entity);
    }

    template <typename T> auto RegisterComponentStorageFor() -> Result<void>;

    entt::registry registry_;
    std::size_t entityCount_ = 0;
    std::unordered_map<entt::id_type, ComponentStorageMetadata> componentStorageMetadata_;
    std::unordered_map<ComponentTypeId, entt::id_type> componentTypeToStorage_;
};

// ── Template implementation ──

template <typename T, typename... Args>
auto World::AddComponent(EntityHandle entity, Args&&... args) -> Result<std::reference_wrapper<T>> {
    if (entity.index == 0) {
        return Result<std::reference_wrapper<T>>::Err(ErrorCode::EntityNotFound, "Entity is null",
                                                      duct::ErrorSubsystem::ECS);
    }
    auto e = detail::ToEnttEntity(entity);
    if (!registry_.valid(e)) {
        return Result<std::reference_wrapper<T>>::Err(ErrorCode::EntityNotFound, "Entity not found",
                                                      duct::ErrorSubsystem::ECS);
    }
    auto metadataResult = RegisterComponentStorageFor<T>();
    if (metadataResult.IsErr()) {
        return Result<std::reference_wrapper<T>>::Err(std::move(metadataResult).TakeError());
    }
    if (registry_.all_of<T>(e)) {
        return Result<std::reference_wrapper<T>>::Err(ErrorCode::AlreadyExists,
                                                      "Component already exists on entity",
                                                      duct::ErrorSubsystem::ECS);
    }
    return Result<std::reference_wrapper<T>>::Ok(
        std::ref(registry_.emplace<T>(e, std::forward<Args>(args)...)));
}

template <typename T> auto World::RegisterComponentStorageFor() -> Result<void> {
    auto& storage = registry_.storage<T>();
    return RegisterComponentStorage(storage.info().hash(), ComponentTypeIdOf<T>(),
                                    detail::ComponentDiagnosticName<T>(), &GetComponentInstance<T>);
}

template <typename T> auto World::RemoveComponent(EntityHandle entity) -> Result<void> {
    if (entity.index == 0) {
        return Result<void>::Err(ErrorCode::EntityNotFound, "Entity is null",
                                 duct::ErrorSubsystem::ECS);
    }
    auto e = detail::ToEnttEntity(entity);
    if (!registry_.valid(e)) {
        return Result<void>::Err(ErrorCode::EntityNotFound, "Entity not found",
                                 duct::ErrorSubsystem::ECS);
    }
    if (!registry_.all_of<T>(e)) {
        return Result<void>::Err(ErrorCode::ComponentRequired, "Component not present on entity",
                                 duct::ErrorSubsystem::ECS);
    }
    registry_.remove<T>(e);
    return Result<void>::Ok();
}

template <typename T>
auto World::GetComponent(EntityHandle entity) -> Result<std::reference_wrapper<T>> {
    if (entity.index == 0) {
        return Result<std::reference_wrapper<T>>::Err(ErrorCode::EntityNotFound, "Entity is null",
                                                      duct::ErrorSubsystem::ECS);
    }
    auto e = detail::ToEnttEntity(entity);
    if (!registry_.valid(e)) {
        return Result<std::reference_wrapper<T>>::Err(ErrorCode::EntityNotFound, "Entity not found",
                                                      duct::ErrorSubsystem::ECS);
    }
    if (!registry_.all_of<T>(e)) {
        return Result<std::reference_wrapper<T>>::Err(ErrorCode::ComponentRequired,
                                                      "Component not present on entity",
                                                      duct::ErrorSubsystem::ECS);
    }
    return Result<std::reference_wrapper<T>>::Ok(std::ref(registry_.get<T>(e)));
}

template <typename T>
auto World::GetComponent(EntityHandle entity) const -> Result<std::reference_wrapper<const T>> {
    if (entity.index == 0) {
        return Result<std::reference_wrapper<const T>>::Err(
            ErrorCode::EntityNotFound, "Entity is null", duct::ErrorSubsystem::ECS);
    }
    auto e = detail::ToEnttEntity(entity);
    if (!registry_.valid(e)) {
        return Result<std::reference_wrapper<const T>>::Err(
            ErrorCode::EntityNotFound, "Entity not found", duct::ErrorSubsystem::ECS);
    }
    if (!registry_.all_of<T>(e)) {
        return Result<std::reference_wrapper<const T>>::Err(ErrorCode::ComponentRequired,
                                                            "Component not present on entity",
                                                            duct::ErrorSubsystem::ECS);
    }
    return Result<std::reference_wrapper<const T>>::Ok(std::cref(registry_.get<T>(e)));
}

template <typename T> auto World::HasComponent(EntityHandle entity) const noexcept -> bool {
    if (entity.index == 0) {
        return false;
    }
    auto e = detail::ToEnttEntity(entity);
    if (!registry_.valid(e)) {
        return false;
    }
    return registry_.all_of<T>(e);
}

template <typename T, typename... Args> auto World::SetSingleton(Args&&... args) -> T& {
    return registry_.ctx().insert_or_assign<T>(T{std::forward<Args>(args)...});
}

template <typename T, typename... Args> auto World::GetOrCreateSingleton(Args&&... args) -> T& {
    if (auto* existing = registry_.ctx().find<T>(); existing != nullptr) {
        return *existing;
    }
    return registry_.ctx().insert_or_assign<T>(T{std::forward<Args>(args)...});
}

template <typename T> auto World::GetSingleton() -> Result<std::reference_wrapper<T>> {
    auto* ptr = registry_.ctx().find<T>();
    if (ptr == nullptr) {
        return Result<std::reference_wrapper<T>>::Err(
            ErrorCode::ComponentRequired, "Singleton not found", duct::ErrorSubsystem::ECS);
    }
    return Result<std::reference_wrapper<T>>::Ok(std::ref(*ptr));
}

template <typename T> auto World::GetSingleton() const -> Result<std::reference_wrapper<const T>> {
    auto* ptr = registry_.ctx().find<T>();
    if (ptr == nullptr) {
        return Result<std::reference_wrapper<const T>>::Err(
            ErrorCode::ComponentRequired, "Singleton not found", duct::ErrorSubsystem::ECS);
    }
    return Result<std::reference_wrapper<const T>>::Ok(std::cref(*ptr));
}

template <typename T> auto World::TryGetComponent(EntityHandle entity) noexcept -> T* {
    if (entity.index == 0) {
        return nullptr;
    }
    auto e = detail::ToEnttEntity(entity);
    if (!registry_.valid(e)) {
        return nullptr;
    }
    return registry_.try_get<T>(e);
}

template <typename T> auto World::TryGetComponent(EntityHandle entity) const noexcept -> const T* {
    if (entity.index == 0) {
        return nullptr;
    }
    auto e = detail::ToEnttEntity(entity);
    if (!registry_.valid(e)) {
        return nullptr;
    }
    return registry_.try_get<T>(e);
}

template <typename... T> auto World::HasAllComponents(EntityHandle entity) const noexcept -> bool {
    if (entity.index == 0) {
        return false;
    }
    auto e = detail::ToEnttEntity(entity);
    if (!registry_.valid(e)) {
        return false;
    }
    return registry_.all_of<T...>(e);
}

template <typename... Component> auto World::HasEntitiesWith() const -> bool {
    const auto view = registry_.view<Component...>();
    return view.begin() != view.end();
}

template <typename... Component, typename Fn> void World::ForEachEntityWith(Fn&& func) {
    auto view = registry_.view<Component...>();
    view.each([&func](entt::entity e, Component&... comps) {
        func(detail::FromEnttEntity(e), comps...);
    });
}

template <typename... Component, typename Fn> void World::ForEachEntityWith(Fn&& func) const {
    auto view = registry_.view<Component...>();
    view.each([&func](entt::entity e, const Component&... comps) {
        func(detail::FromEnttEntity(e), comps...);
    });
}

} // namespace duct::ecs
