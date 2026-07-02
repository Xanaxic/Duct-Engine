#include "engine/ui/editor_framework/editor_layout_manager.h"

#include "engine/ui/editor_framework/editor_panel_registry.h"

#include "engine/core/error/error_code.h"
#include "engine/core/io/atomic_file.h"
#include "engine/core/log/log.h"

#include <imgui.h>
#include <imgui_internal.h>

#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <system_error>

namespace duct::editor_framework {

namespace {

constexpr log::Category kLogCategory{"EditorLayoutManager"};

/// Read a text file into a string. Returns Err if the file cannot be opened
/// or read. Used for loading layout .ini blobs.
[[nodiscard]] auto ReadTextFile(const std::filesystem::path& path) -> Result<std::string> {
    std::ifstream f(path, std::ios::binary);
    if (!f.is_open()) {
        return Result<std::string>::Err(ErrorCode::FileNotFound,
                                        "ReadTextFile: cannot open " + path.string());
    }
    std::ostringstream ss;
    ss << f.rdbuf();
    return Result<std::string>::Ok(ss.str());
}

/// Check if a file exists and is non-empty.
[[nodiscard]] auto FileExistsAndNonEmpty(const std::filesystem::path& path) -> bool {
    std::error_code ec;
    return std::filesystem::exists(path, ec) && std::filesystem::file_size(path, ec) > 0;
}

/// Disable ImGui's automatic .ini file. Must be called before the first
/// NewFrame so ImGui never reads/writes its own file.
void DisableImGuiAutoIni() {
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
}

/// Try to load a layout .ini blob into ImGui. Returns true on success.
[[nodiscard]] auto TryLoadIniBlob(const std::filesystem::path& path, std::string& diagnostic)
    -> bool {
    auto content = ReadTextFile(path);
    if (content.IsErr()) {
        diagnostic =
            "layout load failed for " + path.string() + ": " + std::string(content.GetMessage());
        return false;
    }
    ImGui::LoadIniSettingsFromMemory(content.Unwrap().c_str(),
                                     static_cast<size_t>(content.Unwrap().size()));
    return true;
}

} // namespace

struct EditorLayoutManager::Impl {
    bool iniDisabled = false;
    bool hasLayoutState = false;
    bool hasBuiltInDefaultLayout = false;
};

EditorLayoutManager::EditorLayoutManager() = default;
EditorLayoutManager::~EditorLayoutManager() = default;
EditorLayoutManager::EditorLayoutManager(EditorLayoutManager&&) noexcept = default;
auto EditorLayoutManager::operator=(EditorLayoutManager&&) noexcept
    -> EditorLayoutManager& = default;

auto EditorLayoutManager::Load(EditorLayoutLoadDesc desc) -> Result<EditorLayoutLoadReport> {
    ImGuiContext* ctx = ImGui::GetCurrentContext();
    if (ctx == nullptr) {
        return Result<EditorLayoutLoadReport>::Err(
            ErrorCode::InvalidData, "EditorLayoutManager::Load: no current ImGui context");
    }

    if (!impl_) {
        impl_ = std::make_unique<Impl>();
    }

    // Disable ImGui auto .ini on first load (spec §9.7).
    if (!impl_->iniDisabled) {
        DisableImGuiAutoIni();
        impl_->iniDisabled = true;
    }

    EditorLayoutLoadReport report{};

    // forceBuiltInDefault (reset) skips all file lookups.
    if (!desc.forceBuiltInDefault) {
        // Priority 1: user project layout.
        if (desc.projectScope.has_value() &&
            FileExistsAndNonEmpty(desc.projectScope->userProjectLayoutPath)) {
            std::string diagnostic;
            if (TryLoadIniBlob(desc.projectScope->userProjectLayoutPath, diagnostic)) {
                report.loaded = true;
                report.source = EditorLayoutLoadReport::Source::UserProject;
                impl_->hasLayoutState = true;
                impl_->hasBuiltInDefaultLayout = false;
                DUCT_LOG_INFO(kLogCategory, "Loaded user project layout from %s",
                              desc.projectScope->userProjectLayoutPath.string().c_str());
                return Result<EditorLayoutLoadReport>::Ok(std::move(report));
            }
            report.message = diagnostic;
            report.recovered = true;
            DUCT_LOG_WARN(kLogCategory, "%s — falling through to lower priority",
                          diagnostic.c_str());
        }

        // Priority 2: project-recommended layout.
        if (desc.projectScope.has_value() &&
            FileExistsAndNonEmpty(desc.projectScope->projectRecommendedLayoutPath)) {
            std::string diagnostic;
            if (TryLoadIniBlob(desc.projectScope->projectRecommendedLayoutPath, diagnostic)) {
                report.loaded = true;
                report.source = EditorLayoutLoadReport::Source::ProjectRecommended;
                impl_->hasLayoutState = true;
                impl_->hasBuiltInDefaultLayout = false;
                DUCT_LOG_INFO(kLogCategory, "Loaded project-recommended layout from %s",
                              desc.projectScope->projectRecommendedLayoutPath.string().c_str());
                return Result<EditorLayoutLoadReport>::Ok(std::move(report));
            }
            if (!report.message.empty()) {
                report.message += "; ";
            }
            report.message += diagnostic;
            report.recovered = true;
            DUCT_LOG_WARN(kLogCategory, "%s — falling through to lower priority",
                          diagnostic.c_str());
        }

        // Priority 3: global user layout.
        if (!desc.globalUserLayoutPath.empty() &&
            FileExistsAndNonEmpty(desc.globalUserLayoutPath)) {
            std::string diagnostic;
            if (TryLoadIniBlob(desc.globalUserLayoutPath, diagnostic)) {
                report.loaded = true;
                report.source = EditorLayoutLoadReport::Source::GlobalUser;
                impl_->hasLayoutState = true;
                impl_->hasBuiltInDefaultLayout = false;
                DUCT_LOG_INFO(kLogCategory, "Loaded global user layout from %s",
                              desc.globalUserLayoutPath.string().c_str());
                return Result<EditorLayoutLoadReport>::Ok(std::move(report));
            }
            if (!report.message.empty()) {
                report.message += "; ";
            }
            report.message += diagnostic;
            report.recovered = true;
            DUCT_LOG_WARN(kLogCategory, "%s — falling through to built-in default",
                          diagnostic.c_str());
        }
    }

    // Priority 4: built-in default (DockBuilder). We cannot run DockBuilder
    // here because it needs the panel registry (ApplyDockBuilderLayout). The
    // caller (EditorWorkbench) calls ApplyDockBuilderLayout after Load returns
    // BuiltInDefault. We just report the source.
    report.loaded = false;
    report.source = EditorLayoutLoadReport::Source::BuiltInDefault;
    if (report.message.empty()) {
        report.message = "No saved layout found — using built-in default";
    }
    DUCT_LOG_INFO(kLogCategory, "%s", report.message.c_str());
    return Result<EditorLayoutLoadReport>::Ok(std::move(report));
}

auto EditorLayoutManager::Save(EditorLayoutSaveDesc desc) -> Result<void> {
    ImGuiContext* ctx = ImGui::GetCurrentContext();
    if (ctx == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorLayoutManager::Save: no current ImGui context");
    }

    // Extract the current dock state as an .ini blob.
    const char* iniData = ImGui::SaveIniSettingsToMemory(nullptr);
    if (iniData == nullptr) {
        return Result<void>::Err(
            ErrorCode::Unknown, "EditorLayoutManager::Save: SaveIniSettingsToMemory returned null");
    }
    const std::string content(iniData);

    std::filesystem::path targetPath;
    if (desc.target == EditorLayoutSaveDesc::Target::UserProject) {
        if (!desc.projectScope.has_value()) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "EditorLayoutManager::Save: UserProject target requires projectScope");
        }
        targetPath = desc.projectScope->userProjectLayoutPath;
    } else {
        targetPath = desc.globalUserLayoutPath;
    }

    if (targetPath.empty()) {
        return Result<void>::Err(ErrorCode::InvalidPath,
                                 "EditorLayoutManager::Save: empty target path");
    }

    auto writeResult = io::WriteTextFileAtomic(targetPath, content, "EditorLayoutManager::Save");
    if (writeResult.IsErr()) {
        return Result<void>::Err(writeResult.GetError(), "EditorLayoutManager::Save: " +
                                                             std::string(writeResult.GetMessage()));
    }

    DUCT_LOG_INFO(kLogCategory, "Saved layout to %s (%zu bytes)", targetPath.string().c_str(),
                  content.size());
    return Result<void>::Ok();
}

auto EditorLayoutManager::ResetToBuiltInDefault() -> Result<void> {
    ImGuiContext* ctx = ImGui::GetCurrentContext();
    if (ctx == nullptr) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "EditorLayoutManager::ResetToBuiltInDefault: no current ImGui context");
    }

    // Clear ImGui's ini settings so DockBuilder starts fresh.
    ImGui::ClearIniSettings();
    if (impl_) {
        impl_->hasLayoutState = false;
        impl_->hasBuiltInDefaultLayout = false;
    }
    DUCT_LOG_INFO(kLogCategory, "Reset layout to built-in default (DockBuilder will run next)");
    return Result<void>::Ok();
}

auto EditorLayoutManager::ApplyDockBuilderLayout(const EditorBuiltInDefaultLayoutDesc& desc)
    -> Result<void> {
    ImGuiContext* ctx = ImGui::GetCurrentContext();
    if (ctx == nullptr) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "EditorLayoutManager::ApplyDockBuilderLayout: no current ImGui context");
    }

    if (desc.dockspaceId == 0) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "EditorLayoutManager::ApplyDockBuilderLayout: dockspace id is zero");
    }
    if (desc.dockspaceWidth <= 0.0F || desc.dockspaceHeight <= 0.0F) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "EditorLayoutManager::ApplyDockBuilderLayout: dockspace size must be positive");
    }
    if (desc.panels == nullptr) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "EditorLayoutManager::ApplyDockBuilderLayout: panels registry is null");
    }
    if (!impl_) {
        impl_ = std::make_unique<Impl>();
    }

    ImGuiID dockspaceId = static_cast<ImGuiID>(desc.dockspaceId);
    if (ImGui::DockBuilderGetNode(dockspaceId) == nullptr) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "EditorLayoutManager::ApplyDockBuilderLayout: dockspace node is missing");
    }

    ImGui::DockBuilderRemoveNode(dockspaceId);
    ImGui::DockBuilderAddNode(dockspaceId, ImGuiDockNodeFlags_DockSpace);
    ImGui::DockBuilderSetNodeSize(dockspaceId, ImVec2{desc.dockspaceWidth, desc.dockspaceHeight});

    // Split: left (Hierarchy/Project) | center (Viewport) | right (Inspector)
    ImGuiID dockLeft =
        ImGui::DockBuilderSplitNode(dockspaceId, ImGuiDir_Left, 0.18f, nullptr, &dockspaceId);
    ImGuiID dockRight =
        ImGui::DockBuilderSplitNode(dockspaceId, ImGuiDir_Right, 0.22f, nullptr, &dockspaceId);
    ImGuiID dockBottom =
        ImGui::DockBuilderSplitNode(dockspaceId, ImGuiDir_Down, 0.25f, nullptr, &dockspaceId);

    const auto dockPanel = [&](std::string_view stableName, ImGuiID nodeId) -> Result<void> {
        auto label = desc.panels->StableLabel(stableName);
        if (label.IsErr()) {
            return Result<void>::Err(label.GetError(), std::string(label.GetMessage()));
        }
        ImGui::DockBuilderDockWindow(label.Unwrap().c_str(), nodeId);
        return Result<void>::Ok();
    };

    for (const auto& panelDesc : desc.panels->Descriptors()) {
        if (!panelDesc.openByDefault) {
            continue;
        }

        ImGuiID targetNode = dockspaceId;
        switch (panelDesc.defaultDockSlot) {
        case EditorDockSlot::Center:
            targetNode = dockspaceId;
            break;
        case EditorDockSlot::Left:
            targetNode = dockLeft;
            break;
        case EditorDockSlot::Right:
            targetNode = dockRight;
            break;
        case EditorDockSlot::Bottom:
            targetNode = dockBottom;
            break;
        case EditorDockSlot::Floating:
            continue;
        }

        if (auto dockResult = dockPanel(panelDesc.stableName, targetNode); dockResult.IsErr()) {
            return dockResult;
        }
    }

    ImGui::DockBuilderFinish(dockspaceId);

    if (impl_) {
        impl_->hasLayoutState = true;
        impl_->hasBuiltInDefaultLayout = true;
    }
    DUCT_LOG_INFO(kLogCategory, "Applied DockBuilder default layout");
    return Result<void>::Ok();
}

auto EditorLayoutManager::NeedsBuiltInDefaultLayout() const noexcept -> bool {
    return !impl_ || !impl_->hasLayoutState;
}

auto EditorLayoutManager::BuildDefaultLayoutIni() const -> Result<std::string> {
    ImGuiContext* ctx = ImGui::GetCurrentContext();
    if (ctx == nullptr) {
        return Result<std::string>::Err(
            ErrorCode::InvalidData,
            "EditorLayoutManager::BuildDefaultLayoutIni: no current ImGui context");
    }
    if (!impl_ || !impl_->hasBuiltInDefaultLayout) {
        return Result<std::string>::Err(
            ErrorCode::InvalidData,
            "EditorLayoutManager::BuildDefaultLayoutIni: built-in default layout has not been "
            "applied in the current ImGui context");
    }

    // The default layout .ini is the serialized form of the DockBuilder default.
    // After ApplyDockBuilderLayout has run in the real dockspace context,
    // SaveIniSettingsToMemory captures the panel docking settings.
    const char* iniData = ImGui::SaveIniSettingsToMemory(nullptr);
    if (iniData == nullptr) {
        return Result<std::string>::Err(
            ErrorCode::Unknown, "BuildDefaultLayoutIni: SaveIniSettingsToMemory returned null");
    }
    return Result<std::string>::Ok(std::string(iniData));
}

auto EditorLayoutManager::WriteProjectRecommendedDefaultLayout(
    const std::filesystem::path& projectRoot) -> Result<void> {
    const auto path = projectRoot / ".duct" / "editor" / "default_layout.ini";

    auto iniResult = BuildDefaultLayoutIni();
    if (iniResult.IsErr()) {
        return Result<void>::Err(iniResult.GetError(), "WriteProjectRecommendedDefaultLayout: " +
                                                           std::string(iniResult.GetMessage()));
    }

    auto writeResult =
        io::WriteTextFileAtomic(path, iniResult.Unwrap(), "WriteProjectRecommendedDefaultLayout");
    if (writeResult.IsErr()) {
        return Result<void>::Err(writeResult.GetError(), "WriteProjectRecommendedDefaultLayout: " +
                                                             std::string(writeResult.GetMessage()));
    }

    DUCT_LOG_INFO(kLogCategory, "Wrote project-recommended default layout to %s",
                  path.string().c_str());
    return Result<void>::Ok();
}

} // namespace duct::editor_framework
