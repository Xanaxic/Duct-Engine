#pragma once

#include <atomic>
#include <cstdint>

// ECS process-local runtime component identity.
//
// These ids exist ONLY for in-process ECS reasoning (scheduler access
// conflicts, ECB diagnostics, World storage metadata, and session-only
// component snapshots). They are:
//   - runtime-only: assigned lazily on first use, monotonically increasing;
//   - NOT stable across runs, builds, or compilers;
//   - NOT persisted to assets, saves, scenes, or sent over a network.
//
// For persistent / cross-run identity (editor, serialization, networking) use a
// stable string type name hashed via core's stable-hash facility instead — do
// NOT reach for these ids.
//
// Identity is derived from the address of a function-local static, which is
// unique per instantiated type and requires no RTTI. typeid / hash_code /
// entt::type_hash are intentionally NOT used (cross-compiler instability and
// the project's anti-shortcut rule).

namespace duct::ecs {

using ComponentTypeId = std::uint32_t;
using ResourceTypeId = std::uint32_t;
using SystemId = std::uint32_t;

namespace detail {

/// A per-type token: the address is unique for each instantiated type T and is
/// stable for the lifetime of the process. No RTTI involved.
template <typename T> auto RuntimeTypeToken() noexcept -> const void* {
    static const char kToken = 0;
    return &kToken;
}

/// Maps per-type tokens to dense, monotonically increasing ids. Each "domain"
/// (component vs resource) gets its own counter via a distinct Tag type, so a
/// component and a resource can share a numeric value without colliding in
/// their respective id spaces.
template <typename Tag> auto NextRuntimeId() noexcept -> std::uint32_t {
    static std::atomic<std::uint32_t> counter{0};
    return counter.fetch_add(1, std::memory_order_relaxed);
}

template <typename Tag, typename T> auto RuntimeTypeId() noexcept -> std::uint32_t {
    // One id per (Tag, T) pair, assigned on first use and cached thereafter.
    static const std::uint32_t kId = NextRuntimeId<Tag>();
    (void)RuntimeTypeToken<T>(); // keep token instantiated for debuggers
    return kId;
}

struct ComponentDomainTag {};
struct ResourceDomainTag {};

} // namespace detail

/// Runtime id for component type T (process-local; shared by the scheduler,
/// ECB, World storage metadata, and session-only component snapshots).
template <typename T> auto ComponentTypeIdOf() noexcept -> ComponentTypeId {
    return detail::RuntimeTypeId<detail::ComponentDomainTag, T>();
}

/// Runtime id for resource/singleton type T (process-local, scheduler use only).
template <typename T> auto ResourceTypeIdOf() noexcept -> ResourceTypeId {
    return detail::RuntimeTypeId<detail::ResourceDomainTag, T>();
}

} // namespace duct::ecs
