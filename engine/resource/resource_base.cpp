#include "engine/resource/resource_base.h"

#include "engine/core/error/assert.h"

namespace duct::resource {

ResourceBase::ResourceBase(std::uint64_t typeHash) : typeHash_(typeHash) {}

ResourceBase::ResourceBase(ResourceBase&& other) noexcept
    : typeHash_(other.typeHash_)
    , state_(ResourceState::NotLoaded)
    , refCount_(0) {
    // Preserve type identity; reset lifecycle metadata.
    // The moved-from object keeps its current typeHash_ (immaterial after move).
}

auto ResourceBase::GetTypeHash() const noexcept -> std::uint64_t { return typeHash_; }

auto ResourceBase::GetState() const noexcept -> ResourceState { return state_; }

auto ResourceBase::GetRefCount() const noexcept -> std::uint32_t { return refCount_; }

auto ResourceBase::IsReady() const noexcept -> bool { return state_ == ResourceState::Ready; }

void ResourceBase::SetState(ResourceState state) { state_ = state; }

void ResourceBase::AddRef() { ++refCount_; }

void ResourceBase::Release() {
    DUCT_ASSERT(refCount_ > 0, "ResourceBase::Release() called at zero refcount");
    --refCount_;
}

} // namespace duct::resource
