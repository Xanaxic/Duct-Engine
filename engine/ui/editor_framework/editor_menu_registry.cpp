#include "engine/ui/editor_framework/editor_menu_registry.h"

#include "engine/core/error/error_code.h"

#include <imgui.h>

#include <algorithm>
#include <string>
#include <unordered_map>
#include <vector>

namespace duct::editor_framework {

namespace {

struct MenuRecord {
    EditorCommandId command{};
    std::string path;
    std::string label;
    std::string shortcut;
    std::uint32_t order = 0;
};

} // namespace

struct EditorMenuRegistry::Impl {
    std::vector<MenuRecord> records;
    // Key: "path|commandValue" — duplicate path+command returns Err.
    std::unordered_map<std::string, std::size_t> keyToIndex;
};

EditorMenuRegistry::EditorMenuRegistry() = default;
EditorMenuRegistry::~EditorMenuRegistry() = default;
EditorMenuRegistry::EditorMenuRegistry(EditorMenuRegistry&&) noexcept = default;
auto EditorMenuRegistry::operator=(EditorMenuRegistry&&) noexcept -> EditorMenuRegistry& = default;

auto EditorMenuRegistry::RegisterMenuItem(EditorMenuItemDesc desc) -> Result<void> {
    if (desc.path.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                  "EditorMenuRegistry::RegisterMenuItem: empty path");
    }
    if (desc.label.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                  "EditorMenuRegistry::RegisterMenuItem: empty label");
    }

    if (!impl_) {
        impl_ = std::make_unique<Impl>();
    }

    const auto key = std::string(desc.path) + "|" + std::to_string(desc.command.value);
    if (impl_->keyToIndex.find(key) != impl_->keyToIndex.end()) {
        return Result<void>::Err(
            ErrorCode::AlreadyExists,
            "EditorMenuRegistry::RegisterMenuItem: duplicate path+command '" + key + "'");
    }

    MenuRecord record;
    record.command = desc.command;
    record.path = std::string(desc.path);
    record.label = std::string(desc.label);
    record.shortcut = std::string(desc.shortcut);
    record.order = desc.order;

    const auto index = impl_->records.size();
    impl_->records.push_back(std::move(record));
    impl_->keyToIndex[key] = index;

    return Result<void>::Ok();
}

auto EditorMenuRegistry::DrawMainMenu(EditorMenuContext& /*ctx*/) -> Result<void> {
    if (!impl_ || impl_->records.empty()) {
        return Result<void>::Ok();
    }

    // Group items by top-level menu (first segment of path). Within a group,
    // sort by order, then by path for stable rendering.
    auto records = impl_->records;
    std::sort(records.begin(), records.end(),
              [](const MenuRecord& a, const MenuRecord& b) {
                  if (a.path != b.path) {
                      return a.path < b.path;
                  }
                  return a.order < b.order;
              });

    if (!ImGui::BeginMainMenuBar()) {
        return Result<void>::Ok();
    }

    std::string currentTop;
    bool inMenu = false;

    for (const auto& record : records) {
        // Split path into top-level menu and remainder. "File/Save" -> "File", "Save".
        const auto slash = record.path.find('/');
        const auto top = slash == std::string::npos ? record.path : record.path.substr(0, slash);
        const auto remainder =
            slash == std::string::npos ? std::string{} : record.path.substr(slash + 1);

        if (top != currentTop) {
            if (inMenu) {
                ImGui::EndMenu();
                inMenu = false;
            }
            currentTop = top;
            inMenu = ImGui::BeginMenu(top.c_str());
        }

        if (!inMenu) {
            continue;
        }

        // Use remainder as the label if present, otherwise the record label.
        const auto& itemLabel = remainder.empty() ? record.label : remainder;
        if (ImGui::MenuItem(itemLabel.c_str(),
                            record.shortcut.empty() ? nullptr : record.shortcut.c_str())) {
            // Menu item activation is handled by the command registry via the
            // bound command id. The actual Execute is the caller's
            // responsibility (DrawMainMenu only renders; it does not invoke
            // commands — that keeps rendering side-effect-free and testable).
            // PR 5b/7b wires command invocation at the EditorHost level.
        }
    }

    if (inMenu) {
        ImGui::EndMenu();
    }

    ImGui::EndMainMenuBar();
    return Result<void>::Ok();
}

} // namespace duct::editor_framework
