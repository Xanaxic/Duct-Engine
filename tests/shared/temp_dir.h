#pragma once

#include "engine/core/error/error_code.h"
#include "engine/core/error/result.h"

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <iostream>
#include <string>
#include <string_view>

#ifdef _WIN32
#include <process.h>
#else
#include <unistd.h>
#endif

namespace duct::tests {

class TempDir {
  public:
    [[nodiscard]] static auto Create(std::string_view label) -> Result<TempDir> {
        static std::atomic_uint32_t counter{0};

        if (label.empty()) {
            return Result<TempDir>::Err(ErrorCode::InvalidData, "TempDir label must not be empty",
                                        duct::ErrorSubsystem::Core);
        }

#ifdef _WIN32
        const auto processId = _getpid();
#else
        const auto processId = getpid();
#endif
        auto sanitized = std::string(label);
        for (char& ch : sanitized) {
            const bool valid = (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
                               (ch >= '0' && ch <= '9') || ch == '_' || ch == '-';
            if (!valid) {
                ch = '_';
            }
        }

        auto dir = std::filesystem::temp_directory_path() /
                   ("duct_" + sanitized + "_" + std::to_string(processId) + "_" +
                    std::to_string(counter.fetch_add(1, std::memory_order_relaxed)));

        std::error_code ec;
        std::filesystem::remove_all(dir, ec);
        ec.clear();
        if (!std::filesystem::create_directories(dir, ec)) {
            return Result<TempDir>::Err(ErrorCode::InvalidPath,
                                        "Failed to create temp directory: " + dir.string(),
                                        duct::ErrorSubsystem::Core);
        }
        // temp_directory_path() can be an 8.3 short name; product code canonicalizes paths, so
        // tests must hand over the canonical spelling or containment checks see a spelling
        // mismatch. Best effort: keep the created path when canonicalization fails.
        ec.clear();
        if (auto canonical = std::filesystem::canonical(dir, ec); !ec) {
            dir = std::move(canonical);
        }
        return Result<TempDir>::Ok(TempDir(std::move(dir)));
    }

    ~TempDir() { Cleanup(); }

    TempDir(const TempDir&) = delete;
    auto operator=(const TempDir&) -> TempDir& = delete;

    TempDir(TempDir&& other) noexcept : path_(std::move(other.path_)) { other.path_.clear(); }

    auto operator=(TempDir&& other) noexcept -> TempDir& {
        if (this == &other) {
            return *this;
        }
        Cleanup();
        path_ = std::move(other.path_);
        other.path_.clear();
        return *this;
    }

    [[nodiscard]] auto Path() const noexcept -> const std::filesystem::path& { return path_; }

    [[nodiscard]] auto Subpath(std::string_view rel) const -> std::filesystem::path {
        return path_ / std::filesystem::path(std::string(rel));
    }

  private:
    explicit TempDir(std::filesystem::path path) noexcept : path_(std::move(path)) {}

    void Cleanup() noexcept {
        if (path_.empty()) {
            return;
        }
        std::error_code ec;
        std::filesystem::remove_all(path_, ec);
        if (ec) {
            std::cerr << "warning: failed to remove temp directory " << path_ << ": "
                      << ec.message() << '\n';
        }
        path_.clear();
    }

    std::filesystem::path path_;
};

} // namespace duct::tests
