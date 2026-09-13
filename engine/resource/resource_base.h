#pragma once

#include <cstdint>

namespace duct::resource {

enum class State : std::uint8_t {
    NotLoaded,
    Loading, // Reserved for async loading; unused in the current synchronous path.
    Ready,
    Failed,
};

class Registry;

class Resource {
  public:
    explicit Resource(std::uint64_t typeHash);
    virtual ~Resource() = default;

    Resource(const Resource&) = delete;
    Resource& operator=(const Resource&) = delete;

    // Move construction preserves type identity but resets lifecycle metadata.
    // ResourceRegistry is the sole authority on refcount and state.
    Resource(Resource&& other) noexcept;
    Resource& operator=(Resource&&) = delete;

    [[nodiscard]] auto GetTypeHash() const noexcept -> std::uint64_t;
    [[nodiscard]] auto GetState() const noexcept -> State;
    [[nodiscard]] auto GetRefCount() const noexcept -> std::uint32_t;
    [[nodiscard]] auto IsReady() const noexcept -> bool;

  private:
    friend class Registry;

    // Registry-owned lifecycle metadata.
    void SetState(State state);
    void AddRef();
    // Decrement refcount. Must not be called at zero.
    // ResourceRegistry owns destruction and slot recycling.
    void Release();

    std::uint64_t typeHash_;
    State state_ = State::NotLoaded;
    std::uint32_t refCount_ = 0;
};

} // namespace duct::resource
