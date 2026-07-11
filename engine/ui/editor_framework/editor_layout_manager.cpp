#include "engine/ui/editor_framework/editor_layout_manager.h"

#include "engine/core/error/error_code.h"
#include "engine/core/io/atomic_file.h"
#include "engine/core/log/log.h"
#include "engine/ui/editor_framework/editor_panel_registry.h"

#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <system_error>

namespace duct::editor_framework {

namespace {

constexpr log::Category kLogCategory{"EditorLayoutManager"};

[[nodiscard]] auto ReadTextFile(const std::filesystem::path& path) -> Result<std::string> {
    std::ifstream file(path, std::ios::binary);
    if (!file.is_open()) {
        return Result<std::string>::Err(ErrorCode::FileNotFound,
                                        "ReadTextFile: cannot open " + path.string());
    }
    std::ostringstream content;
    content << file.rdbuf();
    return Result<std::string>::Ok(content.str());
}

[[nodiscard]] auto FileExistsAndNonEmpty(const std::filesystem::path& path) -> bool {
    std::error_code ec;
    return std::filesystem::exists(path, ec) && std::filesystem::file_size(path, ec) > 0;
}

} // namespace

struct EditorLayoutManager::Impl {
    bool hasLayoutState = false;
    bool hasBuiltInDefaultLayout = false;
    std::string layoutBlob;
};

EditorLayoutManager::EditorLayoutManager() = default;
EditorLayoutManager::~EditorLayoutManager() = default;
EditorLayoutManager::EditorLayoutManager(EditorLayoutManager&&) noexcept = default;
auto EditorLayoutManager::operator=(EditorLayoutManager&&) noexcept -> EditorLayoutManager& = default;

auto EditorLayoutManager::Load(EditorLayoutLoadDesc desc) -> Result<EditorLayoutLoadReport> {
    if (!impl_) impl_ = std::make_unique<Impl>();
    EditorLayoutLoadReport report{};

    const auto tryPath = [&](const std::filesystem::path& path,
                             EditorLayoutLoadReport::Source source) -> bool {
        if (path.empty() || !FileExistsAndNonEmpty(path)) return false;
        auto content = ReadTextFile(path);
        if (content.IsErr()) {
            report.message = std::string(content.GetMessage());
            report.recovered = true;
            return false;
        }
        impl_->layoutBlob = content.Unwrap();
        impl_->hasLayoutState = true;
        impl_->hasBuiltInDefaultLayout = false;
        report.loaded = true;
        report.source = source;
        return true;
    };

    if (!desc.forceBuiltInDefault) {
        if (desc.projectScope.has_value() &&
            tryPath(desc.projectScope->userProjectLayoutPath,
                    EditorLayoutLoadReport::Source::UserProject)) {
            return Result<EditorLayoutLoadReport>::Ok(std::move(report));
        }
        if (desc.projectScope.has_value() &&
            tryPath(desc.projectScope->projectRecommendedLayoutPath,
                    EditorLayoutLoadReport::Source::ProjectRecommended)) {
            return Result<EditorLayoutLoadReport>::Ok(std::move(report));
        }
        if (tryPath(desc.globalUserLayoutPath, EditorLayoutLoadReport::Source::GlobalUser)) {
            return Result<EditorLayoutLoadReport>::Ok(std::move(report));
        }
    }

    report.source = EditorLayoutLoadReport::Source::BuiltInDefault;
    report.message = report.message.empty() ? "No saved layout found — using DGUI default" : report.message;
    report.recovered = !report.message.empty() && !desc.forceBuiltInDefault;
    impl_->hasLayoutState = false;
    impl_->hasBuiltInDefaultLayout = false;
    DUCT_LOG_INFO(kLogCategory, "%s", report.message.c_str());
    return Result<EditorLayoutLoadReport>::Ok(std::move(report));
}

auto EditorLayoutManager::Save(EditorLayoutSaveDesc desc) -> Result<void> {
    if (!impl_) impl_ = std::make_unique<Impl>();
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
    if (impl_->layoutBlob.empty()) {
        auto defaults = BuildDefaultLayoutIni();
        if (defaults.IsErr()) return Result<void>::Err(defaults.GetError(), std::string(defaults.GetMessage()));
        impl_->layoutBlob = defaults.Unwrap();
    }
    auto written = io::WriteTextFileAtomic(targetPath, impl_->layoutBlob, "EditorLayoutManager::Save");
    if (written.IsErr()) {
        return Result<void>::Err(written.GetError(), std::string(written.GetMessage()));
    }
    return Result<void>::Ok();
}

auto EditorLayoutManager::ResetToBuiltInDefault() -> Result<void> {
    if (!impl_) impl_ = std::make_unique<Impl>();
    impl_->hasLayoutState = false;
    impl_->hasBuiltInDefaultLayout = false;
    impl_->layoutBlob.clear();
    return Result<void>::Ok();
}

auto EditorLayoutManager::ApplyDockBuilderLayout(const EditorBuiltInDefaultLayoutDesc& desc)
    -> Result<void> {
    if (desc.dockspaceId == 0 || desc.dockspaceWidth <= 0.0F || desc.dockspaceHeight <= 0.0F ||
        desc.panels == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorLayoutManager::ApplyDockBuilderLayout: invalid DGUI layout descriptor");
    }
    if (!impl_) impl_ = std::make_unique<Impl>();
    std::ostringstream blob;
    blob << "[DuctLayout]\nversion=1\n";
    for (const auto& panel : desc.panels->Descriptors()) {
        if (panel.openByDefault) blob << "panel=" << panel.stableName << "\n";
    }
    impl_->layoutBlob = blob.str();
    impl_->hasLayoutState = true;
    impl_->hasBuiltInDefaultLayout = true;
    return Result<void>::Ok();
}

auto EditorLayoutManager::NeedsBuiltInDefaultLayout() const noexcept -> bool {
    return !impl_ || !impl_->hasLayoutState;
}

auto EditorLayoutManager::BuildDefaultLayoutIni() const -> Result<std::string> {
    if (!impl_ || !impl_->hasBuiltInDefaultLayout || impl_->layoutBlob.empty()) {
        return Result<std::string>::Err(
            ErrorCode::InvalidData,
            "EditorLayoutManager::BuildDefaultLayoutIni: built-in DGUI layout has not been applied");
    }
    return Result<std::string>::Ok(impl_->layoutBlob);
}

auto EditorLayoutManager::WriteProjectRecommendedDefaultLayout(
    const std::filesystem::path& projectRoot) -> Result<void> {
    auto ini = BuildDefaultLayoutIni();
    if (ini.IsErr()) {
        return Result<void>::Err(ini.GetError(), std::string(ini.GetMessage()));
    }
    const auto path = projectRoot / ".duct" / "editor" / "default_layout.ini";
    auto written = io::WriteTextFileAtomic(path, ini.Unwrap(), "WriteProjectRecommendedDefaultLayout");
    if (written.IsErr()) return written;
    return Result<void>::Ok();
}

} // namespace duct::editor_framework
