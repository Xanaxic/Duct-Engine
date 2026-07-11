#include "engine/ui/editor_framework/editor_layout_manager.h"

#include "engine/core/error/error_code.h"
#include "engine/core/io/atomic_file.h"
#include "engine/core/log/log.h"
#include "engine/ui/editor_framework/editor_panel_registry.h"

#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <limits>
#include <sstream>
#include <string>
#include <system_error>
#include <vector>

namespace duct::editor_framework {

namespace {

constexpr log::Category kLogCategory{"EditorLayoutManager"};
constexpr std::string_view kLayoutMagic = "duct.editor.layout";
constexpr std::uint32_t kLayoutVersion = 1;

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

[[nodiscard]] auto DockSlotName(EditorDockSlot slot) noexcept -> std::string_view {
    switch (slot) {
    case EditorDockSlot::Center:
        return "center";
    case EditorDockSlot::Left:
        return "left";
    case EditorDockSlot::Right:
        return "right";
    case EditorDockSlot::Bottom:
        return "bottom";
    case EditorDockSlot::Floating:
        return "floating";
    }
    return "center";
}

[[nodiscard]] auto ParseDockSlot(std::string_view value) -> Result<EditorDockSlot> {
    if (value == "center")
        return Result<EditorDockSlot>::Ok(EditorDockSlot::Center);
    if (value == "left")
        return Result<EditorDockSlot>::Ok(EditorDockSlot::Left);
    if (value == "right")
        return Result<EditorDockSlot>::Ok(EditorDockSlot::Right);
    if (value == "bottom")
        return Result<EditorDockSlot>::Ok(EditorDockSlot::Bottom);
    if (value == "floating")
        return Result<EditorDockSlot>::Ok(EditorDockSlot::Floating);
    return Result<EditorDockSlot>::Err(ErrorCode::InvalidData,
                                       "Editor layout blob has an unknown panel slot");
}

[[nodiscard]] auto TrimCarriageReturn(std::string line) -> std::string {
    if (!line.empty() && line.back() == '\r') {
        line.pop_back();
    }
    return line;
}

[[nodiscard]] auto StartsWith(std::string_view value, std::string_view prefix) noexcept -> bool {
    return value.size() >= prefix.size() && value.substr(0, prefix.size()) == prefix;
}

[[nodiscard]] auto ParseUint32(std::string_view text, std::string_view field)
    -> Result<std::uint32_t> {
    if (text.empty()) {
        return Result<std::uint32_t>::Err(ErrorCode::InvalidData,
                                          "Editor layout blob has empty " + std::string(field));
    }
    std::uint64_t value = 0;
    for (const char ch : text) {
        if (ch < '0' || ch > '9') {
            return Result<std::uint32_t>::Err(
                ErrorCode::InvalidData, "Editor layout blob has non-numeric " + std::string(field));
        }
        value = value * 10ULL + static_cast<std::uint64_t>(ch - '0');
        if (value > std::numeric_limits<std::uint32_t>::max()) {
            return Result<std::uint32_t>::Err(ErrorCode::InvalidData, "Editor layout blob " +
                                                                          std::string(field) +
                                                                          " exceeds uint32");
        }
    }
    return Result<std::uint32_t>::Ok(static_cast<std::uint32_t>(value));
}

[[nodiscard]] auto ParseFloat(std::string_view text, std::string_view field) -> Result<float> {
    std::string owned{text};
    char* end = nullptr;
    const float value = std::strtof(owned.c_str(), &end);
    if (end == owned.c_str() || end == nullptr || *end != '\0' || !std::isfinite(value) ||
        value <= 0.0F) {
        return Result<float>::Err(ErrorCode::InvalidData,
                                  "Editor layout blob has invalid " + std::string(field));
    }
    return Result<float>::Ok(value);
}

[[nodiscard]] auto BuildLayoutBlob(std::uint32_t dockspaceId, float width, float height,
                                   const std::vector<EditorPanelDesc>& panels)
    -> Result<std::string> {
    if (dockspaceId == 0 || !std::isfinite(width) || !std::isfinite(height) || width <= 0.0F ||
        height <= 0.0F) {
        return Result<std::string>::Err(ErrorCode::InvalidData,
                                        "Editor layout blob requires a valid dockspace");
    }

    std::ostringstream blob;
    blob << kLayoutMagic << "\n";
    blob << "version=" << kLayoutVersion << "\n";
    blob << "dockspace=" << dockspaceId << "\n";
    blob << "dockspace_width=" << width << "\n";
    blob << "dockspace_height=" << height << "\n";
    for (const auto& panel : panels) {
        if (panel.stableName.empty()) {
            return Result<std::string>::Err(ErrorCode::InvalidData,
                                            "Editor layout blob panel requires a stable name");
        }
        blob << "panel=" << panel.stableName << "|slot=" << DockSlotName(panel.defaultDockSlot)
             << "|open=" << (panel.openByDefault ? "1" : "0") << "\n";
    }
    return Result<std::string>::Ok(blob.str());
}

[[nodiscard]] auto ValidateLayoutBlob(std::string_view content) -> Result<void> {
    std::istringstream stream{std::string(content)};
    std::string line;
    if (!std::getline(stream, line)) {
        return Result<void>::Err(ErrorCode::InvalidData, "Editor layout blob is empty");
    }
    line = TrimCarriageReturn(std::move(line));
    if (line != kLayoutMagic) {
        return Result<void>::Err(ErrorCode::SchemaVersionMismatch,
                                 "Editor layout blob is not a versioned Duct layout; legacy/native "
                                 "layout requires recovery");
    }

    bool sawVersion = false;
    bool sawDockspace = false;
    bool sawWidth = false;
    bool sawHeight = false;
    while (std::getline(stream, line)) {
        line = TrimCarriageReturn(std::move(line));
        if (line.empty())
            continue;
        if (StartsWith(line, "version=")) {
            auto version = ParseUint32(std::string_view(line).substr(8), "version");
            if (version.IsErr())
                return Result<void>::Err(version.GetError(), std::string(version.GetMessage()));
            if (version.Unwrap() != kLayoutVersion) {
                return Result<void>::Err(ErrorCode::SchemaVersionMismatch,
                                         "Editor layout blob version is unsupported");
            }
            sawVersion = true;
            continue;
        }
        if (StartsWith(line, "dockspace=")) {
            auto dockspace = ParseUint32(std::string_view(line).substr(10), "dockspace");
            if (dockspace.IsErr())
                return Result<void>::Err(dockspace.GetError(), std::string(dockspace.GetMessage()));
            if (dockspace.Unwrap() == 0) {
                return Result<void>::Err(ErrorCode::InvalidData,
                                         "Editor layout blob dockspace must be non-zero");
            }
            sawDockspace = true;
            continue;
        }
        if (StartsWith(line, "dockspace_width=")) {
            auto width = ParseFloat(std::string_view(line).substr(16), "dockspace_width");
            if (width.IsErr())
                return Result<void>::Err(width.GetError(), std::string(width.GetMessage()));
            sawWidth = true;
            continue;
        }
        if (StartsWith(line, "dockspace_height=")) {
            auto height = ParseFloat(std::string_view(line).substr(17), "dockspace_height");
            if (height.IsErr())
                return Result<void>::Err(height.GetError(), std::string(height.GetMessage()));
            sawHeight = true;
            continue;
        }
        if (StartsWith(line, "panel=")) {
            const std::string_view panelLine{line};
            const auto slotPos = panelLine.find("|slot=");
            const auto openPos = panelLine.find("|open=");
            if (slotPos == std::string_view::npos || openPos == std::string_view::npos ||
                slotPos <= 6 || openPos <= slotPos + 6) {
                return Result<void>::Err(ErrorCode::InvalidData,
                                         "Editor layout blob has malformed panel entry");
            }
            auto slot = ParseDockSlot(panelLine.substr(slotPos + 6, openPos - (slotPos + 6)));
            if (slot.IsErr())
                return Result<void>::Err(slot.GetError(), std::string(slot.GetMessage()));
            const auto openValue = panelLine.substr(openPos + 6);
            if (openValue != "0" && openValue != "1") {
                return Result<void>::Err(ErrorCode::InvalidData,
                                         "Editor layout blob panel open flag must be 0 or 1");
            }
            continue;
        }
        return Result<void>::Err(ErrorCode::InvalidData, "Editor layout blob has an unknown field");
    }

    if (!sawVersion || !sawDockspace || !sawWidth || !sawHeight) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Editor layout blob is missing required header fields");
    }
    return Result<void>::Ok();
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
auto EditorLayoutManager::operator=(EditorLayoutManager&&) noexcept
    -> EditorLayoutManager& = default;

auto EditorLayoutManager::Load(EditorLayoutLoadDesc desc) -> Result<EditorLayoutLoadReport> {
    if (!impl_)
        impl_ = std::make_unique<Impl>();
    EditorLayoutLoadReport report{};

    const auto tryPath = [&](const std::filesystem::path& path,
                             EditorLayoutLoadReport::Source source) -> bool {
        if (path.empty() || !FileExistsAndNonEmpty(path))
            return false;
        auto content = ReadTextFile(path);
        if (content.IsErr()) {
            report.message = std::string(content.GetMessage());
            report.recovered = true;
            report.recoveryReason = EditorLayoutLoadReport::RecoveryReason::IoError;
            return false;
        }
        auto blob = content.Unwrap();
        auto validated = ValidateLayoutBlob(blob);
        if (validated.IsErr()) {
            report.message = path.string() + ": " + std::string(validated.GetMessage());
            report.recovered = true;
            report.recoveryReason =
                validated.GetError() == ErrorCode::SchemaVersionMismatch
                    ? EditorLayoutLoadReport::RecoveryReason::UnsupportedOrNativeLayout
                    : EditorLayoutLoadReport::RecoveryReason::InvalidDuctLayout;
            return false;
        }
        impl_->layoutBlob = std::move(blob);
        impl_->hasLayoutState = true;
        impl_->hasBuiltInDefaultLayout = false;
        report.loaded = true;
        report.source = source;
        return true;
    };

    if (!desc.forceBuiltInDefault) {
        if (desc.projectScope.has_value() && tryPath(desc.projectScope->userProjectLayoutPath,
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
    report.message =
        report.message.empty() ? "No saved layout found — using DGUI default" : report.message;
    report.recovered = !report.message.empty() && !desc.forceBuiltInDefault;
    if (report.recoveryReason == EditorLayoutLoadReport::RecoveryReason::None &&
        !desc.forceBuiltInDefault) {
        report.recoveryReason = EditorLayoutLoadReport::RecoveryReason::Missing;
    }
    impl_->hasLayoutState = false;
    impl_->hasBuiltInDefaultLayout = false;
    DUCT_LOG_INFO(kLogCategory, "%s", report.message.c_str());
    return Result<EditorLayoutLoadReport>::Ok(std::move(report));
}

auto EditorLayoutManager::Save(EditorLayoutSaveDesc desc) -> Result<void> {
    if (!impl_)
        impl_ = std::make_unique<Impl>();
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
    if (impl_->layoutBlob.empty()) {
        auto defaults = BuildDefaultLayoutIni();
        if (defaults.IsErr())
            return Result<void>::Err(defaults.GetError(), std::string(defaults.GetMessage()));
        impl_->layoutBlob = defaults.Unwrap();
    }
    auto written =
        io::WriteTextFileAtomic(targetPath, impl_->layoutBlob, "EditorLayoutManager::Save");
    if (written.IsErr()) {
        return Result<void>::Err(written.GetError(), std::string(written.GetMessage()));
    }
    return Result<void>::Ok();
}

auto EditorLayoutManager::ResetToBuiltInDefault() -> Result<void> {
    if (!impl_)
        impl_ = std::make_unique<Impl>();
    impl_->hasLayoutState = false;
    impl_->hasBuiltInDefaultLayout = false;
    impl_->layoutBlob.clear();
    return Result<void>::Ok();
}

auto EditorLayoutManager::ApplyBuiltInDefaultLayout(const EditorBuiltInDefaultLayoutDesc& desc)
    -> Result<void> {
    if (desc.dockspaceId == 0 || desc.dockspaceWidth <= 0.0F || desc.dockspaceHeight <= 0.0F ||
        desc.panels == nullptr) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "EditorLayoutManager::ApplyBuiltInDefaultLayout: invalid DGUI layout descriptor");
    }
    if (!impl_)
        impl_ = std::make_unique<Impl>();
    auto blob = BuildLayoutBlob(desc.dockspaceId, desc.dockspaceWidth, desc.dockspaceHeight,
                                desc.panels->Descriptors());
    if (blob.IsErr()) {
        return Result<void>::Err(blob.GetError(), std::string(blob.GetMessage()));
    }
    impl_->layoutBlob = blob.Unwrap();
    impl_->hasLayoutState = true;
    impl_->hasBuiltInDefaultLayout = true;
    return Result<void>::Ok();
}

auto EditorLayoutManager::NeedsBuiltInDefaultLayout() const noexcept -> bool {
    return !impl_ || !impl_->hasLayoutState;
}

auto EditorLayoutManager::BuildDefaultLayoutIni() const -> Result<std::string> {
    if (!impl_ || !impl_->hasBuiltInDefaultLayout || impl_->layoutBlob.empty()) {
        return Result<std::string>::Err(ErrorCode::InvalidData,
                                        "EditorLayoutManager::BuildDefaultLayoutIni: built-in DGUI "
                                        "layout has not been applied");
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
    auto written =
        io::WriteTextFileAtomic(path, ini.Unwrap(), "WriteProjectRecommendedDefaultLayout");
    if (written.IsErr())
        return written;
    return Result<void>::Ok();
}

} // namespace duct::editor_framework
