#pragma once

#include "engine/core/identity/asset_id.h"
#include "engine/resource/resource_handle.h"

namespace duct::resource {

// ResourceRef<T> — a serializable reference to a resource asset.
//
// cachedHandle is not persisted. The reflection bridge reads and writes assetId
// only, and InvalidateCache() runs on every write.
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

} // namespace duct::resource
