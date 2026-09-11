#include "engine/resource/resource_base.h"

#include "engine/core/error/assert.h"

namespace duct::resource {

Resource::Resource(std::uint64_t typeHash) : typeHash_(typeHash) {}

Resource::Resource(Resource&& other) noexcept
    : typeHash_(other.typeHash_), state_(State::NotLoaded), refCount_(0) {
    // Preserve type identity; reset lifecycle metadata.
    // The moved-from object keeps its current typeHash_ (immaterial after move).
}

auto Resource::GetTypeHash() const noexcept -> std::uint64_t {
    return typeHash_;
}

auto Resource::GetState() const noexcept -> State {
    return state_;
}

auto Resource::GetRefCount() const noexcept -> std::uint32_t {
    return refCount_;
}

auto Resource::IsReady() const noexcept -> bool {
    return state_ == State::Ready;
}

void Resource::SetState(State state) {
    state_ = state;
}

void Resource::AddRef() {
    ++refCount_;
}

void Resource::Release() {
    DUCT_ASSERT(refCount_ > 0, "ResourceBase::Release() called at zero refcount");
    --refCount_;
}

} // namespace duct::resource
