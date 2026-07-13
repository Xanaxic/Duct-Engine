#pragma once

#include "engine/core/config/cvar_flags.h"
#include "engine/core/error/result.h"
#include "engine/core/math/vec4.h"

#include <atomic>
#include <cstddef>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace duct::config {

class CVarRegistry;

using CVarSnapshotValue = std::variant<int, float, bool, std::string, duct::math::float4>;

struct CVarSnapshotEntry {
    std::string name;
    CVarFlags flags;
    CVarSnapshotValue value;
};

class CVarSnapshot {
  public:
    CVarSnapshot() = default;
    explicit CVarSnapshot(std::vector<CVarSnapshotEntry> entries);

    [[nodiscard]] auto Find(std::string_view name) const -> const CVarSnapshotEntry*;

    template <typename T> [[nodiscard]] auto GetAs(std::string_view name) const -> Result<T> {
        const CVarSnapshotEntry* entry = Find(name);
        if (entry == nullptr) {
            return Result<T>::Err(ErrorCode::InvalidData,
                                  "CVar snapshot entry not found: " + std::string(name),
                                  duct::ErrorSubsystem::Core);
        }

        const auto* typed = std::get_if<T>(&entry->value);
        if (typed == nullptr) {
            return Result<T>::Err(ErrorCode::InvalidData,
                                  "CVar snapshot type mismatch: " + std::string(name),
                                  duct::ErrorSubsystem::Core);
        }
        return Result<T>::Ok(*typed);
    }

    [[nodiscard]] auto Count() const noexcept -> std::size_t;

  private:
    std::vector<CVarSnapshotEntry> entries_;
    std::map<std::string, std::size_t, std::less<>> index_;
};

class CVarSnapshotStore {
  public:
    [[nodiscard]] auto PublishFromRegistry(const CVarRegistry& registry) -> Result<void>;
    [[nodiscard]] auto Acquire() const noexcept -> std::shared_ptr<const CVarSnapshot>;

  private:
    std::atomic<std::shared_ptr<const CVarSnapshot>> current_;
};

} // namespace duct::config
