#include "engine/core/hash/string_interner.h"

#include "engine/core/error/assert.h"

#include <limits>
#include <utility>

namespace duct::core {

namespace {

[[nodiscard]] constexpr auto MixStringIdValue(std::uint64_t textHash,
                                              std::uint64_t generation) noexcept -> std::uint64_t {
    std::uint64_t value = textHash ^ (generation * 0x9E3779B97F4A7C15ULL);
    value ^= value >> 33U;
    value *= 0xFF51AFD7ED558CCDULL;
    value ^= value >> 33U;
    value *= 0xC4CEB9FE1A85EC53ULL;
    value ^= value >> 33U;
    return value;
}

} // namespace

StringInterner::StringInterner(HashFunction hashFunction) noexcept : hashFunction_(hashFunction) {}

StringInterner::StringInterner(StringInterner&& other) noexcept
    : entries_(std::move(other.entries_)), hashFunction_(other.hashFunction_),
      generation_(other.generation_) {
    other.generation_ = 1;
#if defined(DUCT_DEBUG) || defined(DUCT_DEVELOPMENT)
    ownerThread_ = std::this_thread::get_id();
    other.ownerThread_ = std::this_thread::get_id();
#endif
}

StringInterner& StringInterner::operator=(StringInterner&& other) noexcept {
    if (this != &other) {
        entries_ = std::move(other.entries_);
        hashFunction_ = other.hashFunction_;
        generation_ = other.generation_;
        other.generation_ = 1;
#if defined(DUCT_DEBUG) || defined(DUCT_DEVELOPMENT)
        ownerThread_ = std::this_thread::get_id();
        other.ownerThread_ = std::this_thread::get_id();
#endif
    }
    return *this;
}

auto StringInterner::Intern(std::string_view text) -> Result<StringId> {
    CheckOwnerThread();

    if (hashFunction_ == nullptr) {
        return Result<StringId>::Err(ErrorCode::InvalidData,
                                     "StringInterner requires a hash function",
                                     duct::ErrorSubsystem::Core);
    }

    const std::uint64_t textHash = hashFunction_(text);
    if (textHash == 0) {
        return Result<StringId>::Err(ErrorCode::InvalidData,
                                     "StringId hash produced reserved null value",
                                     duct::ErrorSubsystem::Core);
    }

    const StringId id{.value = MixStringIdValue(textHash, generation_)};
    if (id.IsNull()) {
        return Result<StringId>::Err(ErrorCode::InvalidData,
                                     "StringId epoch mix produced reserved null value",
                                     duct::ErrorSubsystem::Core);
    }

    auto existing = entries_.find(id);
    if (existing == entries_.end()) {
        entries_.emplace(id, std::string(text));
        return Result<StringId>::Ok(id);
    }

    if (existing->second == text) {
        return Result<StringId>::Ok(id);
    }

    return Result<StringId>::Err(ErrorCode::AlreadyExists,
                                 "StringId collision: hash already belongs to different text",
                                 duct::ErrorSubsystem::Core);
}

auto StringInterner::Find(StringId id) const -> Result<std::string_view> {
    CheckOwnerThread();

    if (id.IsNull()) {
        return Result<std::string_view>::Err(ErrorCode::InvalidData, "StringId is null",
                                             duct::ErrorSubsystem::Core);
    }

    auto existing = entries_.find(id);
    if (existing == entries_.end()) {
        return Result<std::string_view>::Err(ErrorCode::InvalidData, "StringId is not interned",
                                             duct::ErrorSubsystem::Core);
    }

    return Result<std::string_view>::Ok(std::string_view(existing->second));
}

void StringInterner::Clear() {
    CheckOwnerThread();
    entries_.clear();
    if (generation_ == std::numeric_limits<std::uint64_t>::max()) {
        Fatal("StringInterner", "StringId generation exhausted");
    }
    ++generation_;
}

void StringInterner::CheckOwnerThread() const noexcept {
#if defined(DUCT_DEBUG) || defined(DUCT_DEVELOPMENT)
    DUCT_ASSERT(std::this_thread::get_id() == ownerThread_,
                "StringInterner: cross-thread access detected");
#else
    (void)this;
#endif
}

} // namespace duct::core
