#pragma once

#include "engine/ui/ui_runtime/ui_user_scale.h"

#include <cstdint>
#include <string>
#include <variant>
#include <vector>

namespace duct::editor::project_manager {

struct RequestImportProject {
    constexpr auto operator==(const RequestImportProject&) const noexcept -> bool = default;
};

struct RequestScanFolder {
    constexpr auto operator==(const RequestScanFolder&) const noexcept -> bool = default;
};

struct RequestCancelScan {
    constexpr auto operator==(const RequestCancelScan&) const noexcept -> bool = default;
};

struct RequestResetRecentIndex {
    constexpr auto operator==(const RequestResetRecentIndex&) const noexcept -> bool = default;
};

struct DismissOperationFeedback {
    constexpr auto operator==(const DismissOperationFeedback&) const noexcept -> bool = default;
};

struct OpenProject {
    std::string projectId;

    auto operator==(const OpenProject&) const -> bool = default;
};

struct OpenProjectFolder {
    std::string projectId;

    auto operator==(const OpenProjectFolder&) const -> bool = default;
};

struct RequestDuplicateProject {
    std::string projectId;

    auto operator==(const RequestDuplicateProject&) const -> bool = default;
};

struct RequestRenameProject {
    std::string projectId;

    auto operator==(const RequestRenameProject&) const -> bool = default;
};

struct OpenTemplateFolder {
    std::string templateId;

    auto operator==(const OpenTemplateFolder&) const -> bool = default;
};

struct CheckForUpdates {
    constexpr auto operator==(const CheckForUpdates&) const noexcept -> bool = default;
};

struct SelectUiScale {
    ui_runtime::UserScale scale = ui_runtime::UserScale::Percent100;

    constexpr auto operator==(const SelectUiScale&) const noexcept -> bool = default;
};

enum class BrowseTarget : std::uint8_t {
    DefaultLocation,
    NewProjectLocation,
};

struct BrowseProjectLocation {
    BrowseTarget target = BrowseTarget::DefaultLocation;

    constexpr auto operator==(const BrowseProjectLocation&) const noexcept -> bool = default;
};

struct CreateProject {
    std::string templateId;
    std::string projectName;
    // Owned UTF-8 edit text; the app-private product session decodes it to a native path.
    std::string parentLocation;

    auto operator==(const CreateProject&) const -> bool = default;
};

struct SaveProjectAsTemplate {
    std::string sourceProjectId;
    std::string name;
    std::string description;
    bool includeContent = false;
    bool includeConfig = false;
    bool includeDefaultScene = false;

    auto operator==(const SaveProjectAsTemplate&) const -> bool = default;
};

struct RemoveProject {
    std::string projectId;

    auto operator==(const RemoveProject&) const -> bool = default;
};

struct DeleteTemplate {
    std::string templateId;

    auto operator==(const DeleteTemplate&) const -> bool = default;
};

using ExternalIntent =
    std::variant<RequestImportProject, RequestScanFolder, RequestCancelScan,
                 RequestResetRecentIndex, DismissOperationFeedback, OpenProject, OpenProjectFolder,
                 RequestDuplicateProject, RequestRenameProject, OpenTemplateFolder, CheckForUpdates,
                 BrowseProjectLocation, CreateProject, SaveProjectAsTemplate, RemoveProject,
                 DeleteTemplate, SelectUiScale>;

struct SurfaceResult {
    std::vector<ExternalIntent> intents;
};

} // namespace duct::editor::project_manager
