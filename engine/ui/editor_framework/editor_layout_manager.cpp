#include "engine/ui/editor_framework/editor_layout_manager.h"

#include "engine/core/error/error_code.h"
#include "engine/core/io/atomic_file.h"
#include "engine/core/log/log.h"

#include <filesystem>
#include <fstream>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <system_error>
#include <unordered_set>
#include <utility>
#include <vector>

namespace duct::editor_framework {

namespace {

constexpr log::Category kLogCategory{"EditorLayoutManager"};
constexpr std::string_view kLayoutMagic = "duct.editor.layout";
constexpr std::string_view kLayoutVersion = "version=2";
constexpr std::string_view kLayoutBackend = "backend=dear-imgui-docking";
constexpr std::string_view kPayloadBegin = "payload_begin";
constexpr std::string_view kPayloadEnd = "payload_end";
constexpr std::string_view kPanelPrefix = "panel=";

[[nodiscard]] auto ReadTextFile(const std::filesystem::path& path) -> Result<std::string> {
    std::ifstream file(path, std::ios::binary);
    if (!file.is_open()) {
        return Result<std::string>::Err(ErrorCode::FileNotFound,
                                        "Editor layout: cannot open " + path.string(),
                                        duct::ErrorSubsystem::Editor);
    }
    std::ostringstream content;
    content << file.rdbuf();
    return Result<std::string>::Ok(content.str());
}

[[nodiscard]] auto FileExistsAndNonEmpty(const std::filesystem::path& path) -> bool {
    std::error_code error;
    if (path.empty() || !std::filesystem::exists(path, error) || error) {
        return false;
    }
    const auto size = std::filesystem::file_size(path, error);
    return !error && size > 0;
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

[[nodiscard]] auto ValidateSnapshotForEnvelope(const EditorLayoutSnapshot& snapshot)
    -> Result<void> {
    if (snapshot.dockLayout.nativePayload.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Editor layout envelope has an empty DGUI payload",
                                 duct::ErrorSubsystem::Editor);
    }
    if (snapshot.dockLayout.nativePayload.find('\0') != std::string::npos) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Editor layout envelope has an embedded NUL byte",
                                 duct::ErrorSubsystem::Editor);
    }
    if (snapshot.dockLayout.nativePayload.find("[Docking][Data]") == std::string::npos) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Editor layout envelope is missing DGUI docking data",
                                 duct::ErrorSubsystem::Editor);
    }

    std::unordered_set<std::string_view> panelIds;
    panelIds.reserve(snapshot.panelStates.size());
    for (auto& panel : snapshot.panelStates) {
        if (panel.stablePanelId.empty()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Editor layout envelope has a panel with no stable ID",
                                     duct::ErrorSubsystem::Editor);
        }
        if (panel.stablePanelId.find('|') != std::string::npos ||
            panel.stablePanelId.find('\n') != std::string::npos ||
            panel.stablePanelId.find('\r') != std::string::npos) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Editor layout envelope panel ID has reserved characters",
                                     duct::ErrorSubsystem::Editor);
        }
        if (!panelIds.insert(panel.stablePanelId).second) {
            return Result<void>::Err(ErrorCode::AlreadyExists,
                                     "Editor layout envelope has duplicate panel state",
                                     duct::ErrorSubsystem::Editor);
        }
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto SerializeLayoutEnvelope(const EditorLayoutSnapshot& snapshot)
    -> Result<std::string> {
    auto valid = ValidateSnapshotForEnvelope(snapshot);
    if (valid.IsErr()) {
        return Result<std::string>::Err(std::move(valid).TakeError());
    }

    std::ostringstream envelope;
    envelope << kLayoutMagic << '\n';
    envelope << kLayoutVersion << '\n';
    envelope << kLayoutBackend << '\n';
    for (auto& panel : snapshot.panelStates) {
        envelope << kPanelPrefix << panel.stablePanelId << "|open=" << (panel.open ? "1" : "0")
                 << '\n';
    }
    envelope << kPayloadBegin << '\n';
    envelope << snapshot.dockLayout.nativePayload;
    if (!snapshot.dockLayout.nativePayload.empty() &&
        snapshot.dockLayout.nativePayload.back() != '\n') {
        envelope << '\n';
    }
    envelope << kPayloadEnd << '\n';
    return Result<std::string>::Ok(envelope.str());
}

[[nodiscard]] auto ParseLayoutEnvelope(std::string_view content) -> Result<EditorLayoutSnapshot> {
    std::istringstream input{std::string(content)};
    std::string line;
    const auto nextLine = [&input, &line]() -> bool {
        if (!std::getline(input, line)) {
            return false;
        }
        line = TrimCarriageReturn(std::move(line));
        return true;
    };

    if (!nextLine() || line != kLayoutMagic) {
        return Result<EditorLayoutSnapshot>::Err(
            ErrorCode::SchemaVersionMismatch,
            "Editor layout is not a versioned Duct layout; native layout requires recovery",
            duct::ErrorSubsystem::Editor);
    }
    if (!nextLine() || line != kLayoutVersion) {
        return Result<EditorLayoutSnapshot>::Err(ErrorCode::SchemaVersionMismatch,
                                                 "Editor layout version is unsupported",
                                                 duct::ErrorSubsystem::Editor);
    }
    if (!nextLine() || line != kLayoutBackend) {
        return Result<EditorLayoutSnapshot>::Err(ErrorCode::SchemaVersionMismatch,
                                                 "Editor layout backend is unsupported",
                                                 duct::ErrorSubsystem::Editor);
    }

    EditorLayoutSnapshot snapshot;
    std::unordered_set<std::string> panelIds;
    bool sawPayloadBegin = false;
    while (nextLine()) {
        if (line == kPayloadBegin) {
            sawPayloadBegin = true;
            break;
        }
        if (!StartsWith(line, kPanelPrefix)) {
            return Result<EditorLayoutSnapshot>::Err(ErrorCode::InvalidData,
                                                     "Editor layout envelope has an unknown header",
                                                     duct::ErrorSubsystem::Editor);
        }
        const std::string_view panelLine{line};
        const auto openSeparator = panelLine.find("|open=");
        if (openSeparator == std::string_view::npos || openSeparator == kPanelPrefix.size()) {
            return Result<EditorLayoutSnapshot>::Err(
                ErrorCode::InvalidData, "Editor layout envelope has a malformed panel state",
                duct::ErrorSubsystem::Editor);
        }
        const auto stablePanelId =
            panelLine.substr(kPanelPrefix.size(), openSeparator - kPanelPrefix.size());
        const auto openValue = panelLine.substr(openSeparator + 6);
        if (stablePanelId.find('|') != std::string_view::npos ||
            (openValue != "0" && openValue != "1")) {
            return Result<EditorLayoutSnapshot>::Err(
                ErrorCode::InvalidData, "Editor layout envelope has an invalid panel state",
                duct::ErrorSubsystem::Editor);
        }
        std::string ownedId{stablePanelId};
        if (!panelIds.insert(ownedId).second) {
            return Result<EditorLayoutSnapshot>::Err(
                ErrorCode::AlreadyExists, "Editor layout envelope has duplicate panel state",
                duct::ErrorSubsystem::Editor);
        }
        snapshot.panelStates.push_back(EditorPanelOpenStateSnapshot{
            .stablePanelId = std::move(ownedId), .open = openValue == "1"});
    }
    if (!sawPayloadBegin) {
        return Result<EditorLayoutSnapshot>::Err(ErrorCode::InvalidData,
                                                 "Editor layout envelope is missing payload_begin",
                                                 duct::ErrorSubsystem::Editor);
    }

    std::ostringstream payload;
    bool sawPayloadEnd = false;
    while (nextLine()) {
        if (line == kPayloadEnd) {
            sawPayloadEnd = true;
            break;
        }
        payload << line << '\n';
    }
    if (!sawPayloadEnd) {
        return Result<EditorLayoutSnapshot>::Err(ErrorCode::InvalidData,
                                                 "Editor layout envelope is missing payload_end",
                                                 duct::ErrorSubsystem::Editor);
    }
    while (nextLine()) {
        if (!line.empty()) {
            return Result<EditorLayoutSnapshot>::Err(
                ErrorCode::InvalidData, "Editor layout envelope has content after payload_end",
                duct::ErrorSubsystem::Editor);
        }
    }
    snapshot.dockLayout.nativePayload = payload.str();
    auto valid = ValidateSnapshotForEnvelope(snapshot);
    if (valid.IsErr()) {
        return Result<EditorLayoutSnapshot>::Err(std::move(valid).TakeError());
    }
    return Result<EditorLayoutSnapshot>::Ok(std::move(snapshot));
}

[[nodiscard]] auto ResolveSavePath(const EditorLayoutSaveDesc& desc)
    -> Result<std::filesystem::path> {
    if (desc.target == EditorLayoutSaveDesc::Target::UserProject) {
        if (!desc.projectScope.has_value()) {
            return Result<std::filesystem::path>::Err(
                ErrorCode::InvalidData,
                "EditorLayoutManager::Save: UserProject target requires projectScope",
                duct::ErrorSubsystem::Editor);
        }
        if (desc.projectScope->userProjectLayoutPath.empty()) {
            return Result<std::filesystem::path>::Err(
                ErrorCode::InvalidPath,
                "EditorLayoutManager::Save: UserProject target has an empty layout path",
                duct::ErrorSubsystem::Editor);
        }
        return Result<std::filesystem::path>::Ok(desc.projectScope->userProjectLayoutPath);
    }
    if (desc.globalUserLayoutPath.empty()) {
        return Result<std::filesystem::path>::Err(
            ErrorCode::InvalidPath, "EditorLayoutManager::Save: empty global layout path",
            duct::ErrorSubsystem::Editor);
    }
    return Result<std::filesystem::path>::Ok(desc.globalUserLayoutPath);
}

} // namespace

struct EditorLayoutManager::Impl {
    bool needsBuiltInDefaultLayout = true;
    bool hasBuiltInDefaultLayout = false;
    std::optional<EditorLayoutSnapshot> loadedSnapshot;
    std::optional<EditorLayoutSnapshot> lastSnapshot;
};

auto ToDguiDockPlacement(EditorDockSlot slot) -> dgui::DguiDockPlacement {
    switch (slot) {
    case EditorDockSlot::Center:
        return dgui::DguiDockPlacement::Center;
    case EditorDockSlot::Left:
        return dgui::DguiDockPlacement::Left;
    case EditorDockSlot::Right:
        return dgui::DguiDockPlacement::Right;
    case EditorDockSlot::Bottom:
        return dgui::DguiDockPlacement::Bottom;
    case EditorDockSlot::Floating:
        return dgui::DguiDockPlacement::Floating;
    }
    return dgui::DguiDockPlacement::Center;
}

EditorLayoutManager::EditorLayoutManager() = default;
EditorLayoutManager::~EditorLayoutManager() = default;
EditorLayoutManager::EditorLayoutManager(EditorLayoutManager&&) noexcept = default;
auto EditorLayoutManager::operator=(EditorLayoutManager&&) noexcept
    -> EditorLayoutManager& = default;

auto EditorLayoutManager::Load(EditorLayoutLoadDesc desc) -> Result<EditorLayoutLoadReport> {
    if (!impl_) {
        impl_ = std::make_unique<Impl>();
    }
    impl_->loadedSnapshot.reset();
    impl_->lastSnapshot.reset();
    impl_->needsBuiltInDefaultLayout = true;
    impl_->hasBuiltInDefaultLayout = false;

    EditorLayoutLoadReport report{};
    const auto tryPath = [&](const std::filesystem::path& path,
                             EditorLayoutLoadReport::Source source) -> bool {
        if (!FileExistsAndNonEmpty(path)) {
            return false;
        }
        auto content = ReadTextFile(path);
        if (content.IsErr()) {
            report.message = std::string(content.GetError().Message());
            report.recovered = true;
            report.recoveryReason = EditorLayoutLoadReport::RecoveryReason::IoError;
            return false;
        }
        auto snapshot = ParseLayoutEnvelope(content.Unwrap());
        if (snapshot.IsErr()) {
            report.message = path.string() + ": " + std::string(snapshot.GetError().Message());
            report.recovered = true;
            report.recoveryReason =
                snapshot.GetError().Code() == ErrorCode::SchemaVersionMismatch
                    ? EditorLayoutLoadReport::RecoveryReason::UnsupportedOrNativeLayout
                    : EditorLayoutLoadReport::RecoveryReason::InvalidDuctLayout;
            return false;
        }
        impl_->loadedSnapshot = std::move(snapshot).Unwrap();
        impl_->needsBuiltInDefaultLayout = false;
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
    if (desc.forceBuiltInDefault) {
        report.message = "Built-in layout reset requested";
    } else if (report.message.empty()) {
        report.message = "No saved layout found — using DGUI default";
        report.recoveryReason = EditorLayoutLoadReport::RecoveryReason::Missing;
    }
    DUCT_LOG_INFO(kLogCategory, "%s", report.message.c_str());
    return Result<EditorLayoutLoadReport>::Ok(std::move(report));
}

auto EditorLayoutManager::RestoreLoadedLayout(dgui::DguiDockLayoutService& dockService,
                                              EditorPanelRegistry& panels) -> Result<void> {
    if (!impl_ || !impl_->loadedSnapshot.has_value()) {
        return Result<void>::Ok();
    }
    auto restored = RestoreSnapshot(*impl_->loadedSnapshot, dockService, panels);
    if (restored.IsErr()) {
        return restored;
    }
    impl_->loadedSnapshot.reset();
    return Result<void>::Ok();
}

auto EditorLayoutManager::CaptureSnapshot(dgui::DguiDockLayoutService& dockService,
                                          const EditorPanelRegistry& panels) const
    -> Result<EditorLayoutSnapshot> {
    auto dockLayout = dockService.SaveLayout();
    if (dockLayout.IsErr()) {
        return Result<EditorLayoutSnapshot>::Err(std::move(dockLayout).TakeError());
    }

    EditorLayoutSnapshot snapshot{
        .dockLayout = std::move(dockLayout).Unwrap(),
        .panelStates = {},
    };
    for (const auto& desc : panels.Descriptors()) {
        auto panel = panels.Find(desc.stableName);
        if (panel.IsErr()) {
            return Result<EditorLayoutSnapshot>::Err(std::move(panel).TakeError());
        }
        auto open = panels.IsOpen(panel.Unwrap());
        if (open.IsErr()) {
            return Result<EditorLayoutSnapshot>::Err(std::move(open).TakeError());
        }
        snapshot.panelStates.push_back(EditorPanelOpenStateSnapshot{
            .stablePanelId = std::string(desc.stableName),
            .open = open.Unwrap(),
        });
    }
    auto valid = ValidateSnapshotForEnvelope(snapshot);
    if (valid.IsErr()) {
        return Result<EditorLayoutSnapshot>::Err(std::move(valid).TakeError());
    }
    return Result<EditorLayoutSnapshot>::Ok(std::move(snapshot));
}

auto EditorLayoutManager::RestoreSnapshot(const EditorLayoutSnapshot& snapshot,
                                          dgui::DguiDockLayoutService& dockService,
                                          EditorPanelRegistry& panels) -> Result<void> {
    auto valid = ValidateSnapshotForEnvelope(snapshot);
    if (valid.IsErr()) {
        return valid;
    }
    auto restoredDockLayout = dockService.LoadLayout(snapshot.dockLayout);
    if (restoredDockLayout.IsErr()) {
        return Result<void>::Err(std::move(restoredDockLayout).TakeError());
    }
    auto resetOpenStates = panels.ResetOpenStates();
    if (resetOpenStates.IsErr()) {
        return resetOpenStates;
    }
    for (const auto& panelState : snapshot.panelStates) {
        auto panel = panels.Find(panelState.stablePanelId);
        if (panel.IsErr()) {
            DUCT_LOG_WARN(
                kLogCategory,
                "Skipping persisted state for unknown editor panel '%s' during layout restore",
                panelState.stablePanelId.c_str());
            continue;
        }
        auto setOpen = panels.SetOpen(panel.Unwrap(), panelState.open);
        if (setOpen.IsErr()) {
            return setOpen;
        }
    }
    if (!impl_) {
        impl_ = std::make_unique<Impl>();
    }
    impl_->lastSnapshot = snapshot;
    impl_->needsBuiltInDefaultLayout = false;
    impl_->hasBuiltInDefaultLayout = false;
    return Result<void>::Ok();
}

auto EditorLayoutManager::Save(EditorLayoutSaveDesc desc, const EditorLayoutSnapshot& snapshot)
    -> Result<void> {
    auto targetPath = ResolveSavePath(desc);
    if (targetPath.IsErr()) {
        return Result<void>::Err(std::move(targetPath).TakeError());
    }
    auto envelope = SerializeLayoutEnvelope(snapshot);
    if (envelope.IsErr()) {
        return Result<void>::Err(std::move(envelope).TakeError());
    }
    auto written = io::WriteTextFileAtomic(targetPath.Unwrap(), envelope.Unwrap(),
                                           "EditorLayoutManager::Save");
    if (written.IsErr()) {
        return Result<void>::Err(std::move(written).TakeError());
    }
    if (!impl_) {
        impl_ = std::make_unique<Impl>();
    }
    impl_->lastSnapshot = snapshot;
    return Result<void>::Ok();
}

auto EditorLayoutManager::ResetToBuiltInDefault() -> Result<void> {
    if (!impl_) {
        impl_ = std::make_unique<Impl>();
    }
    impl_->loadedSnapshot.reset();
    impl_->lastSnapshot.reset();
    impl_->needsBuiltInDefaultLayout = true;
    impl_->hasBuiltInDefaultLayout = false;
    return Result<void>::Ok();
}

auto EditorLayoutManager::ApplyBuiltInDefaultLayout(const EditorBuiltInDefaultLayoutDesc& desc)
    -> Result<void> {
    if (desc.context == nullptr || !desc.dockspace.IsValid() || desc.dockService == nullptr ||
        desc.panels == nullptr) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "EditorLayoutManager::ApplyBuiltInDefaultLayout: invalid DGUI layout descriptor",
            duct::ErrorSubsystem::Editor);
    }
    auto resetOpenStates = desc.panels->ResetOpenStates();
    if (resetOpenStates.IsErr()) {
        return resetOpenStates;
    }

    std::vector<dgui::DguiDockPanelPlacement> placements;
    for (const auto& panel : desc.panels->Descriptors()) {
        auto panelId = desc.panels->Find(panel.stableName);
        if (panelId.IsErr()) {
            return Result<void>::Err(std::move(panelId).TakeError());
        }
        auto open = desc.panels->IsOpen(panelId.Unwrap());
        if (open.IsErr()) {
            return Result<void>::Err(std::move(open).TakeError());
        }
        auto nativeWindowName = desc.panels->StableLabel(panel.stableName);
        if (nativeWindowName.IsErr()) {
            return Result<void>::Err(std::move(nativeWindowName).TakeError());
        }
        placements.push_back(dgui::DguiDockPanelPlacement{
            .stablePanelId = std::move(nativeWindowName).Unwrap(),
            .placement = ToDguiDockPlacement(panel.defaultDockSlot),
            .open = open.Unwrap(),
        });
    }

    auto applied = desc.dockService->ApplyBuiltInLayout(*desc.context, desc.dockspace, placements);
    if (applied.IsErr()) {
        return Result<void>::Err(std::move(applied).TakeError());
    }
    auto snapshot = CaptureSnapshot(*desc.dockService, *desc.panels);
    if (snapshot.IsErr()) {
        return Result<void>::Err(std::move(snapshot).TakeError());
    }
    if (!impl_) {
        impl_ = std::make_unique<Impl>();
    }
    impl_->lastSnapshot = std::move(snapshot).Unwrap();
    impl_->loadedSnapshot.reset();
    impl_->needsBuiltInDefaultLayout = false;
    impl_->hasBuiltInDefaultLayout = true;
    return Result<void>::Ok();
}

auto EditorLayoutManager::NeedsBuiltInDefaultLayout() const noexcept -> bool {
    return !impl_ || impl_->needsBuiltInDefaultLayout;
}

auto EditorLayoutManager::BuildDefaultLayoutIni() const -> Result<std::string> {
    if (!impl_ || !impl_->hasBuiltInDefaultLayout || !impl_->lastSnapshot.has_value()) {
        return Result<std::string>::Err(ErrorCode::InvalidData,
                                        "EditorLayoutManager::BuildDefaultLayoutIni: built-in DGUI "
                                        "layout has not been applied",
                                        duct::ErrorSubsystem::Editor);
    }
    return SerializeLayoutEnvelope(*impl_->lastSnapshot);
}

auto EditorLayoutManager::WriteProjectRecommendedDefaultLayout(
    const std::filesystem::path& projectRoot) -> Result<void> {
    if (projectRoot.empty()) {
        return Result<void>::Err(ErrorCode::InvalidPath,
                                 "WriteProjectRecommendedDefaultLayout: empty project root",
                                 duct::ErrorSubsystem::Editor);
    }
    auto envelope = BuildDefaultLayoutIni();
    if (envelope.IsErr()) {
        return Result<void>::Err(std::move(envelope).TakeError());
    }
    const auto path = projectRoot / ".duct" / "editor" / "default_layout.ini";
    auto written =
        io::WriteTextFileAtomic(path, envelope.Unwrap(), "WriteProjectRecommendedDefaultLayout");
    if (written.IsErr()) {
        return written;
    }
    return Result<void>::Ok();
}

} // namespace duct::editor_framework
