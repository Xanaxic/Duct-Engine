#pragma once

#include "engine/core/identity/asset_id.h"
#include "engine/resource/resource_handle.h"

#include <cstddef>
#include <type_traits>

namespace duct::resource {

template <typename T> struct ResourceRef {
    duct::core::AssetId assetId{};
    mutable ResourceHandle<T> cachedHandle{};

    static constexpr auto Null() noexcept -> ResourceRef { return {}; }

    [[nodiscard]] constexpr bool IsNull() const noexcept { return assetId.IsNull(); }

    [[nodiscard]] constexpr bool operator==(const ResourceRef& rhs) const noexcept {
        return assetId == rhs.assetId;
    }

    [[nodiscard]] auto GetCachedHandle() const noexcept -> ResourceHandle<T> {
        return cachedHandle;
    }
    void CacheHandle(ResourceHandle<T> h) const noexcept { cachedHandle = h; }
    void InvalidateCache() const noexcept { cachedHandle = ResourceHandle<T>::Null(); }
};

// Layout guard: AssetId must be first member for serialization compatibility.
template <typename T>
inline constexpr bool kResourceRefSerializableLayout =
    std::is_standard_layout_v<ResourceRef<T>> && std::is_trivially_copyable_v<ResourceRef<T>> &&
    offsetof(ResourceRef<T>, assetId) == 0;

} // namespace duct::resource
