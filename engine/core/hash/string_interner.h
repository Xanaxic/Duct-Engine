#pragma once

#include "engine/core/error/result.h"
#include "engine/core/hash/string_id.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>

#if defined(DUCT_DEBUG) || defined(DUCT_DEVELOPMENT)
#include <thread>
#endif

namespace duct::core {

/// Owner-thread string interner for runtime-only StringId lookup.
///
/// The interner owns all stored strings. Returned string_views are borrowed from this owner and
/// remain valid until Clear() or destruction. This class is single-thread-owned: debug and
/// development builds assert cross-thread access; release builds remain not thread-safe.
/// Clear() advances the owner epoch, so StringIds produced before Clear() do not resolve after a
/// rebuild, even when the same text is interned again.
class StringInterner {
  public:
    using HashFunction = std::uint64_t (*)(std::string_view);

    StringInterner() = default;
    explicit StringInterner(HashFunction hashFunction) noexcept;
    ~StringInterner() = default;

    StringInterner(const StringInterner&) = delete;
    StringInterner& operator=(const StringInterner&) = delete;

    StringInterner(StringInterner&& other) noexcept;
    StringInterner& operator=(StringInterner&& other) noexcept;

    [[nodiscard]] auto Intern(std::string_view text) -> Result<StringId>;
    [[nodiscard]] auto Find(StringId id) const -> Result<std::string_view>;
    void Clear();

  private:
    using EntryMap = std::unordered_map<StringId, std::string, StringId::Hash>;

    EntryMap entries_;
    HashFunction hashFunction_ = RuntimeStringIdHash;
    std::uint64_t generation_ = 1;
#if defined(DUCT_DEBUG) || defined(DUCT_DEVELOPMENT)
    std::thread::id ownerThread_ = std::this_thread::get_id();
#endif

    void CheckOwnerThread() const noexcept;
};

} // namespace duct::core
