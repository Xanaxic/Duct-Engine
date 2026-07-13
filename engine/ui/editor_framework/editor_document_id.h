#pragma once

#include "engine/core/error/error_code.h"
#include "engine/core/error/result.h"
#include "engine/core/identity/asset_id.h"
#include "engine/ui/editor_framework/editor_document_types.h"

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>

namespace duct::editor_framework {

/// Persistent document identity derived from a stable source (AssetId or
/// project-relative source path), NOT from a randomly-generated GUID.
///
/// Identity invariant (exactly-one-persistent, §3.0 spec):
///
///   (A) Persistent, asset-tracked:
///       asset non-null, projectRelativeSourcePath empty.
///       Used once the document is in the asset database.
///
///   (B) Persistent, path-only:
///       asset null, projectRelativeSourcePath non-empty.
///       Used when the file is on disk but not yet in the asset database.
///
///   (C) Persistent, external path:
///       asset null, projectRelativeSourcePath empty, externalSourcePath absolute.
///       Used for disk-backed scene files outside the active project content root.
///
///   (D) Transient:
///       asset null, projectRelativeSourcePath empty, transientHandle != 0.
///       Used for an unsaved new document.
///
///   Forbidden: zero populated identity fields, or more than one populated
///   identity field. Validate() returns Err in those cases.
///
/// Equality rules (canonical restore key):
///   - Persistent (A): key = (type, asset)
///   - Persistent (B): key = (type, projectRelativeSourcePath)
///   - Persistent (C): key = (type, externalSourcePath)
///   - Transient  (D): key = (type, transientHandle)
///   operator== compares all four identity fields, which is valid because the
///   invariant guarantees at most one field is populated.
struct EditorDocumentId {
    EditorDocumentType type = EditorDocumentType::Scene;

    core::AssetId asset = core::AssetId::Null();
    std::string projectRelativeSourcePath; // "Scenes/Main.ductscene" — no absolute, no ".."
    std::string externalSourcePath;        // absolute canonical path outside the active project
    std::uint64_t transientHandle = 0;     // Non-zero only for transient documents

    // -------------------------------------------------------------------------
    // State queries
    // -------------------------------------------------------------------------

    [[nodiscard]] auto IsPersistent() const noexcept -> bool {
        return !asset.IsNull() || !projectRelativeSourcePath.empty() || !externalSourcePath.empty();
    }

    [[nodiscard]] auto IsTransient() const noexcept -> bool {
        return !IsPersistent() && transientHandle != 0;
    }

    [[nodiscard]] auto IsValid() const noexcept -> bool { return IsPersistent() || IsTransient(); }

    // -------------------------------------------------------------------------
    // Factory helpers
    // -------------------------------------------------------------------------

    /// Create a persistent document identity from an AssetId (form A).
    [[nodiscard]] static auto FromAsset(EditorDocumentType docType, core::AssetId assetId)
        -> EditorDocumentId {
        return EditorDocumentId{
            .type = docType,
            .asset = assetId,
            .projectRelativeSourcePath = {},
            .externalSourcePath = {},
            .transientHandle = 0,
        };
    }

    /// Create a persistent document identity from a project-relative path (form B).
    /// The caller must ensure the path is already normalized (no absolute prefix,
    /// no ".." segments). Use ValidateRelativePath() to check before calling.
    [[nodiscard]] static auto FromRelativePath(EditorDocumentType docType, std::string path)
        -> EditorDocumentId {
        return EditorDocumentId{
            .type = docType,
            .asset = core::AssetId::Null(),
            .projectRelativeSourcePath = std::move(path),
            .externalSourcePath = {},
            .transientHandle = 0,
        };
    }

    /// Create a persistent document identity from an absolute external source path
    /// (form C). The caller should pass a canonical absolute path string.
    [[nodiscard]] static auto FromExternalPath(EditorDocumentType docType, std::string path)
        -> EditorDocumentId {
        return EditorDocumentId{
            .type = docType,
            .asset = core::AssetId::Null(),
            .projectRelativeSourcePath = {},
            .externalSourcePath = std::move(path),
            .transientHandle = 0,
        };
    }

    /// Create a transient document identity (form D).
    [[nodiscard]] static auto FromTransient(EditorDocumentType docType, std::uint64_t handle)
        -> EditorDocumentId {
        return EditorDocumentId{
            .type = docType,
            .asset = core::AssetId::Null(),
            .projectRelativeSourcePath = {},
            .externalSourcePath = {},
            .transientHandle = handle,
        };
    }

    // -------------------------------------------------------------------------
    // Validation
    // -------------------------------------------------------------------------

    /// Validate the exactly-one identity invariant.
    /// Returns Err if:
    ///   - none of asset/projectRelativeSourcePath/transientHandle is populated
    ///   - more than one identity field is populated
    ///   - projectRelativeSourcePath contains ".." segments
    ///   - projectRelativeSourcePath is an absolute or root-relative path
    ///   - externalSourcePath is not absolute or contains ".." segments
    [[nodiscard]] auto Validate() const -> Result<void> {
        const bool hasAsset = !asset.IsNull();
        const bool hasPath = !projectRelativeSourcePath.empty();
        const bool hasExternal = !externalSourcePath.empty();
        const bool hasTransient = transientHandle != 0;
        const int populatedCount = static_cast<int>(hasAsset) + static_cast<int>(hasPath) +
                                   static_cast<int>(hasExternal) + static_cast<int>(hasTransient);

        if (populatedCount == 0) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "EditorDocumentId: identity must not be empty",
                                     duct::ErrorSubsystem::Editor);
        }
        if (populatedCount > 1) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "EditorDocumentId: exactly one identity field must be set",
                                     duct::ErrorSubsystem::Editor);
        }
        if (hasPath) {
            if (auto err = ValidateRelativePath(projectRelativeSourcePath); err.IsErr()) {
                return err;
            }
        }
        if (hasExternal) {
            if (auto err = ValidateExternalPath(externalSourcePath); err.IsErr()) {
                return err;
            }
        }
        return Result<void>::Ok();
    }

    /// Check that a candidate path is safe to use as projectRelativeSourcePath:
    /// no absolute prefix, no root-relative prefix, no ".." segments.
    [[nodiscard]] static auto ValidateRelativePath(const std::string& path) -> Result<void> {
        if (path.empty()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "EditorDocumentId: projectRelativeSourcePath is empty",
                                     duct::ErrorSubsystem::Editor);
        }
        // Reject absolute paths (starts with '/' or '\' on Windows with drive letter)
        if (path.front() == '/' || path.front() == '\\') {
            return Result<void>::Err(
                ErrorCode::InvalidPath,
                "EditorDocumentId: projectRelativeSourcePath must not be absolute: " + path,
                duct::ErrorSubsystem::Editor);
        }
        // Reject Windows drive-letter absolute paths (e.g. "C:")
        if (path.size() >= 2 && path[1] == ':') {
            return Result<void>::Err(
                ErrorCode::InvalidPath,
                "EditorDocumentId: projectRelativeSourcePath must not be absolute: " + path,
                duct::ErrorSubsystem::Editor);
        }
        // Reject ".." segments anywhere in the path
        // Check for ".." as a component: preceded/followed by separator or at start/end
        // Simple scan: look for /..\ or /../ or ^../  or  /..$ or ^..$ patterns
        static constexpr std::string_view kDotDot = "..";
        std::size_t pos = 0;
        while ((pos = path.find(kDotDot, pos)) != std::string::npos) {
            const bool atStart = (pos == 0);
            const bool atEnd = (pos + 2 == path.size());
            const bool prevSep = (pos > 0 && (path[pos - 1] == '/' || path[pos - 1] == '\\'));
            const bool nextSep =
                (pos + 2 < path.size() && (path[pos + 2] == '/' || path[pos + 2] == '\\'));
            if ((atStart || prevSep) && (atEnd || nextSep)) {
                return Result<void>::Err(
                    ErrorCode::InvalidPath,
                    "EditorDocumentId: projectRelativeSourcePath contains '..': " + path,
                    duct::ErrorSubsystem::Editor);
            }
            ++pos;
        }
        return Result<void>::Ok();
    }

    /// Check that a candidate external source path is absolute and canonical
    /// enough for document identity: no empty string and no ".." path segments.
    [[nodiscard]] static auto ValidateExternalPath(const std::string& path) -> Result<void> {
        if (path.empty()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "EditorDocumentId: externalSourcePath is empty",
                                     duct::ErrorSubsystem::Editor);
        }
        const std::filesystem::path fsPath{path};
        if (!fsPath.is_absolute()) {
            return Result<void>::Err(ErrorCode::InvalidPath,
                                     "EditorDocumentId: externalSourcePath must be absolute: " +
                                         path,
                                     duct::ErrorSubsystem::Editor);
        }
        for (const auto& part : fsPath) {
            if (part == "..") {
                return Result<void>::Err(ErrorCode::InvalidPath,
                                         "EditorDocumentId: externalSourcePath contains '..': " +
                                             path,
                                         duct::ErrorSubsystem::Editor);
            }
        }
        return Result<void>::Ok();
    }

    bool operator==(const EditorDocumentId&) const = default;
};

} // namespace duct::editor_framework
