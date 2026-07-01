#pragma once

#include <cstdint>

namespace duct::resource {

enum class ResourceState : std::uint8_t {
    NotLoaded,
    Loading,   // Reserved for async loading; unused in the current synchronous path.
    Ready,
    Failed,
};

class ResourceRegistry;

class ResourceBase {
public:
    explicit ResourceBase(std::uint64_t typeHash);
    virtual ~ResourceBase() = default;

    ResourceBase(const ResourceBase&) = delete;
    ResourceBase& operator=(const ResourceBase&) = delete;

    // Move construction preserves type identity but resets lifecycle metadata.
    // ResourceRegistry is the sole authority on refcount and state.
    ResourceBase(ResourceBase&& other) noexcept;
    ResourceBase& operator=(ResourceBase&&) = delete;

    [[nodiscard]] auto GetTypeHash() const noexcept -> std::uint64_t;
    [[nodiscard]] auto GetState() const noexcept -> ResourceState;
    [[nodiscard]] auto GetRefCount() const noexcept -> std::uint32_t;
    [[nodiscard]] auto IsReady() const noexcept -> bool;

private:
    friend class ResourceRegistry;

    // Registry-owned lifecycle metadata.
    void SetState(ResourceState state);
    void AddRef();
    // Decrement refcount. Must not be called at zero.
    // ResourceRegistry owns destruction and slot recycling.
    void Release();

    std::uint64_t typeHash_;
    ResourceState state_ = ResourceState::NotLoaded;
    std::uint32_t refCount_ = 0;
};

} // namespace duct::resource
