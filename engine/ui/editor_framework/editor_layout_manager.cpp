#include "engine/ui/editor_framework/editor_layout_manager.h"

#include "engine/ui/editor_framework/editor_panel_registry.h"

#include "engine/core/error/error_code.h"
#include "engine/core/log/log.h"

#include <imgui.h>
#include <imgui_internal.h>

#include <cstdio>
#include <fstream>
#include <filesystem>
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

/// Atomically write a text blob to `path`: write to a temp file then rename.
/// Creates parent directories. Not a crash-durability contract (no fsync).
[[nodiscard]] auto WriteTextFileAtomic(const std::filesystem::path& path,
                                       std::string_view content) -> Result<void> {
    std::error_code ec;
    if (auto parent = path.parent_path(); !parent.empty()) {
        std::filesystem::create_directories(parent, ec);
        if (ec) {
            return Result<void>::Err(ErrorCode::InvalidPath,
                                     "WriteTextFileAtomic: cannot create parent dir " +
                                         parent.string() + ": " + ec.message());
        }
    }

    const auto tmp = path;
    const auto tmpStr = tmp.string() + ".tmp";
    std::ofstream f(tmpStr, std::ios::binary | std::ios::trunc);
    if (!f.is_open()) {
        return Result<void>::Err(ErrorCode::InvalidPath,
                                 "WriteTextFileAtomic: cannot open temp " + tmpStr);
    }
    f.write(content.data(), static_cast<std::streamsize>(content.size()));
    f.flush();
    f.close();
    if (!f) {
        return Result<void>::Err(ErrorCode::Unknown,
                                 "WriteTextFileAtomic: write failed for " + tmpStr);
    }

    std::filesystem::rename(tmpStr, path, ec);
    if (ec) {
        // rename may fail across volumes; fall back to remove + copy.
        std::filesystem::remove(path, ec);
        std::filesystem::copy_file(tmpStr, path, std::filesystem::copy_options::overwrite_existing, ec);
        std::filesystem::remove(tmpStr, ec);
        if (ec) {
            return Result<void>::Err(ErrorCode::Unknown,
                                     "WriteTextFileAtomic: rename/copy failed for " + path.string() +
                                         ": " + ec.message());
        }
    }
    return Result<void>::Ok();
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
        diagnostic = "layout load failed for " + path.string() + ": " +
                     std::string(content.GetMessage());
        return false;
    }
    ImGui::LoadIniSettingsFromMemory(content.Unwrap().c_str(),
                                     static_cast<size_t>(content.Unwrap().size()));
    return true;
}

} // namespace

struct EditorLayoutManager::Impl {
    bool iniDisabled = false;
    bool hasAppliedLayout = false;
};

EditorLayoutManager::EditorLayoutManager() = default;
EditorLayoutManager::~EditorLayoutManager() = default;
EditorLayoutManager::EditorLayoutManager(EditorLayoutManager&&) noexcept = default;
auto EditorLayoutManager::operator=(EditorLayoutManager&&) noexcept -> EditorLayoutManager& = default;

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
                impl_->hasAppliedLayout = true;
                DUCT_LOG_INFO(kLogCategory, "Loaded user project layout from %s",
                              desc.projectScope->userProjectLayoutPath.string().c_str());
                return Result<EditorLayoutLoadReport>::Ok(std::move(report));
            }
            report.message = diagnostic;
            report.recovered = true;
            DUCT_LOG_WARN(kLogCategory, "%s — falling through to lower priority", diagnostic.c_str());
        }

        // Priority 2: project-recommended layout.
        if (desc.projectScope.has_value() &&
            FileExistsAndNonEmpty(desc.projectScope->projectRecommendedLayoutPath)) {
            std::string diagnostic;
            if (TryLoadIniBlob(desc.projectScope->projectRecommendedLayoutPath, diagnostic)) {
                report.loaded = true;
                report.source = EditorLayoutLoadReport::Source::ProjectRecommended;
                impl_->hasAppliedLayout = true;
                DUCT_LOG_INFO(kLogCategory, "Loaded project-recommended layout from %s",
                              desc.projectScope->projectRecommendedLayoutPath.string().c_str());
                return Result<EditorLayoutLoadReport>::Ok(std::move(report));
            }
            if (!report.message.empty()) {
                report.message += "; ";
            }
            report.message += diagnostic;
            report.recovered = true;
            DUCT_LOG_WARN(kLogCategory, "%s — falling through to lower priority", diagnostic.c_str());
        }

        // Priority 3: global user layout.
        if (!desc.globalUserLayoutPath.empty() &&
            FileExistsAndNonEmpty(desc.globalUserLayoutPath)) {
            std::string diagnostic;
            if (TryLoadIniBlob(desc.globalUserLayoutPath, diagnostic)) {
                report.loaded = true;
                report.source = EditorLayoutLoadReport::Source::GlobalUser;
                impl_->hasAppliedLayout = true;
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
    // caller (EditorHost) calls ApplyDockBuilderLayout after Load returns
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
        return Result<void>::Err(ErrorCode::Unknown,
                                 "EditorLayoutManager::Save: SaveIniSettingsToMemory returned null");
    }
    const std::string content(iniData);

    std::filesystem::path targetPath;
    if (desc.target == EditorLayoutSaveDesc::Target::UserProject) {
        if (!desc.projectScope.has_value()) {
            return Result<void>::Err(ErrorCode::InvalidData,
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

    auto writeResult = WriteTextFileAtomic(targetPath, content);
    if (writeResult.IsErr()) {
        return Result<void>::Err(writeResult.GetError(),
                                 "EditorLayoutManager::Save: " + std::string(writeResult.GetMessage()));
    }

    DUCT_LOG_INFO(kLogCategory, "Saved layout to %s (%zu bytes)", targetPath.string().c_str(),
                  content.size());
    return Result<void>::Ok();
}

auto EditorLayoutManager::ResetToBuiltInDefault() -> Result<void> {
    ImGuiContext* ctx = ImGui::GetCurrentContext();
    if (ctx == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorLayoutManager::ResetToBuiltInDefault: no current ImGui context");
    }

    // Clear ImGui's ini settings so DockBuilder starts fresh.
    ImGui::ClearIniSettings();
    DUCT_LOG_INFO(kLogCategory, "Reset layout to built-in default (DockBuilder will run next)");
    return Result<void>::Ok();
}

auto EditorLayoutManager::ApplyDockBuilderLayout(const EditorPanelRegistry& panels) -> Result<void> {
    ImGuiContext* ctx = ImGui::GetCurrentContext();
    if (ctx == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorLayoutManager::ApplyDockBuilderLayout: no current ImGui context");
    }

    // The DockSpace is created by EditorHost::Draw via DockSpaceOverViewport.
    // DockBuilder operates on the main dockspace node. We use the main viewport's
    // dockspace ID (created by DockSpaceOverViewport).
    ImGuiID dockspaceId = ImGui::GetID("MainDockSpace");
    if (dockspaceId == 0) {
        // DockSpaceOverViewport hasn't been called yet this frame. We need a
        // valid dockspace node. Use the main viewport's host window dockspace.
        // In practice, ApplyDockBuilderLayout is called after DockSpaceOverViewport
        // in the same frame.
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorLayoutManager::ApplyDockBuilderLayout: no MainDockSpace node");
    }

    ImGui::DockBuilderRemoveNode(dockspaceId);
    ImGui::DockBuilderAddNode(dockspaceId, ImGuiDockNodeFlags_DockSpace);

    // Split: left (Hierarchy/Project) | center (Viewport) | right (Inspector)
    ImGuiID dockLeft = ImGui::DockBuilderSplitNode(dockspaceId, ImGuiDir_Left, 0.18f, nullptr, &dockspaceId);
    ImGuiID dockRight = ImGui::DockBuilderSplitNode(dockspaceId, ImGuiDir_Right, 0.22f, nullptr, &dockspaceId);
    ImGuiID dockBottom = ImGui::DockBuilderSplitNode(dockspaceId, ImGuiDir_Down, 0.25f, nullptr, &dockspaceId);

    // Dock panels by stable label. DockBuilderDockWindow uses the window's
    // label string (which includes the ###stableId suffix). We query the
    // registry for each panel's stable label.
    //
    // We iterate registered panels and dock them by their default dock slot.
    // Panels not found in the registry are skipped (they may not be registered
    // yet in this PR).
    const auto dockPanel = [&](std::string_view stableName, std::string_view displayTitle,
                               ImGuiID nodeId) {
        const std::string label = std::string(displayTitle) + "###" + std::string(stableName);
        ImGui::DockBuilderDockWindow(label.c_str(), nodeId);
    };

    // Dock known panels. We use Find to check if a panel is registered, then
    // dock it. The display titles here must match what the panels use in
    // ImGui::Begin.
    // Viewport -> center
    if (auto id = panels.Find("duct.viewport"); id.IsOk()) {
        dockPanel("duct.viewport", "Viewport", dockspaceId);
    }
    // Hierarchy -> left
    if (auto id = panels.Find("duct.hierarchy"); id.IsOk()) {
        dockPanel("duct.hierarchy", "Hierarchy", dockLeft);
    }
    // Inspector -> right
    if (auto id = panels.Find("duct.inspector"); id.IsOk()) {
        dockPanel("duct.inspector", "Inspector", dockRight);
    }
    // Bottom: stubs (Console, Content Browser, Profiler, Graph, Sequencer)
    if (auto id = panels.Find("duct.console"); id.IsOk()) {
        dockPanel("duct.console", "Console", dockBottom);
    }
    if (auto id = panels.Find("duct.content_browser_stub"); id.IsOk()) {
        dockPanel("duct.content_browser_stub", "Content Browser", dockBottom);
    }
    if (auto id = panels.Find("duct.profiler_stub"); id.IsOk()) {
        dockPanel("duct.profiler_stub", "Profiler", dockBottom);
    }
    if (auto id = panels.Find("duct.graph_stub"); id.IsOk()) {
        dockPanel("duct.graph_stub", "Graph", dockBottom);
    }
    if (auto id = panels.Find("duct.sequencer_stub"); id.IsOk()) {
        dockPanel("duct.sequencer_stub", "Sequencer", dockBottom);
    }

    ImGui::DockBuilderFinish(dockspaceId);

    if (impl_) {
        impl_->hasAppliedLayout = true;
    }
    DUCT_LOG_INFO(kLogCategory, "Applied DockBuilder default layout");
    return Result<void>::Ok();
}

auto EditorLayoutManager::BuildDefaultLayoutIni() const -> Result<std::string> {
    ImGuiContext* ctx = ImGui::GetCurrentContext();
    if (ctx == nullptr) {
        return Result<std::string>::Err(ErrorCode::InvalidData,
                                        "EditorLayoutManager::BuildDefaultLayoutIni: no current ImGui context");
    }

    // The default layout .ini is the serialized form of the DockBuilder default.
    // After ApplyDockBuilderLayout has run, SaveIniSettingsToMemory captures it.
    // If no layout has been applied yet, this returns ImGui's empty/default ini.
    const char* iniData = ImGui::SaveIniSettingsToMemory(nullptr);
    if (iniData == nullptr) {
        return Result<std::string>::Err(ErrorCode::Unknown,
                                        "BuildDefaultLayoutIni: SaveIniSettingsToMemory returned null");
    }
    return Result<std::string>::Ok(std::string(iniData));
}

auto EditorLayoutManager::WriteProjectRecommendedDefaultLayout(
    const std::filesystem::path& projectRoot) -> Result<void> {
    const auto path = projectRoot / ".duct" / "editor" / "default_layout.ini";

    auto iniResult = BuildDefaultLayoutIni();
    if (iniResult.IsErr()) {
        return Result<void>::Err(iniResult.GetError(),
                                 "WriteProjectRecommendedDefaultLayout: " +
                                     std::string(iniResult.GetMessage()));
    }

    auto writeResult = WriteTextFileAtomic(path, iniResult.Unwrap());
    if (writeResult.IsErr()) {
        return Result<void>::Err(writeResult.GetError(),
                                 "WriteProjectRecommendedDefaultLayout: " +
                                     std::string(writeResult.GetMessage()));
    }

    DUCT_LOG_INFO(kLogCategory, "Wrote project-recommended default layout to %s",
                  path.string().c_str());
    return Result<void>::Ok();
}

} // namespace duct::editor_framework
