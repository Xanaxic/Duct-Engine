#pragma once

#include "engine/core/error/result.h"

#include <filesystem>
#include <string>
#include <string_view>

namespace duct::io {

/// Convert validated UTF-8 path text into the platform-native filesystem path representation.
[[nodiscard]] auto PathFromUtf8(std::string_view utf8Path) -> Result<std::filesystem::path>;

/// Lexical containment: `path` is `root` itself or lies below it. Components are compared
/// literally, so the relative remainder from `root` must be non-empty and must contain no "..".
/// Neither path is normalized and the filesystem is not consulted; callers that accept "." or
/// symlinked inputs must canonicalize before asking.
[[nodiscard]] auto IsPathContained(const std::filesystem::path& root,
                                   const std::filesystem::path& path) -> bool;

/// Strict lexical containment: like IsPathContained, but `path == root` and any "." component are
/// rejected, so `path` must name an entry properly below `root`.
[[nodiscard]] auto IsPathStrictlyContained(const std::filesystem::path& root,
                                           const std::filesystem::path& path) -> bool;

/// True when any component of `path` is "..". Components are compared literally, so "..foo" is an
/// ordinary name, not traversal.
[[nodiscard]] auto ContainsParentTraversal(const std::filesystem::path& path) -> bool;

/// Convert a native filesystem path to validated UTF-8 using native separators.
[[nodiscard]] auto PathToUtf8(const std::filesystem::path& path) -> Result<std::string>;

/// Convert a native filesystem path to validated UTF-8 using forward separators for persistence.
[[nodiscard]] auto PathToGenericUtf8(const std::filesystem::path& path) -> Result<std::string>;

} // namespace duct::io
