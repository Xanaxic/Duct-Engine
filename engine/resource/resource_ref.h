#pragma once

#include "engine/core/identity/asset_id.h"
#include "engine/resource/resource_handle.h"

#include <cstddef>
#include <type_traits>

namespace duct::resource {

// ResourceRef<T> — a serializable reference to a resource asset.
//
// Layout contract (enforced by kResourceRefSerializableLayout below):
//   - assetId is at offset 0 and is the ONLY field persisted to disk.
//   - cachedHandle is a transient runtime cache populated by ResolveRef().
//     It is NOT serialized: the binary reader zeroes the entire ResourceRef
//     buffer (memset) before writing back the AssetId, so cachedHandle is
//     always null after deserialization.
//
// Thread-safety contract:
//   - cachedHandle is mutable and is written by CacheHandle() / InvalidateCache()
//     which are called from ResolveRef().  These operations are NOT thread-safe.
//   - Concurrent calls to ResolveRef() on the same ResourceRef instance require
//     external synchronisation (e.g. a mutex or single-threaded access guarantee).
//   - assetId is plain data; read-only access after publication is safe, but concurrent
//     mutation of the same ResourceRef instance also requires external synchronisation.
//
// Future work: splitting ResourceRef into a pure-data AssetRef (assetId only,
// serializable) and a resolved handle type would separate the identity from the
// runtime cache, but is deferred until a serialization migration path is
// defined.

template <typename T> struct Ref {
    duct::core::AssetId assetId{};
    mutable Handle<T> cachedHandle{};

    static constexpr auto Null() noexcept -> Ref { return {}; }

    [[nodiscard]] constexpr bool IsNull() const noexcept { return assetId.IsNull(); }

    [[nodiscard]] constexpr bool operator==(const Ref& rhs) const noexcept {
        return assetId == rhs.assetId;
    }

    [[nodiscard]] auto GetCachedHandle() const noexcept -> Handle<T> { return cachedHandle; }
    void CacheHandle(Handle<T> h) const noexcept { cachedHandle = h; }
    void InvalidateCache() const noexcept { cachedHandle = Handle<T>::Null(); }
};

// Layout guard: AssetId must be first member for serialization compatibility.
template <typename T>
inline constexpr bool kResourceRefSerializableLayout =
    std::is_standard_layout_v<Ref<T>> && std::is_trivially_copyable_v<Ref<T>> &&
    offsetof(Ref<T>, assetId) == 0;

} // namespace duct::resource
