#include "engine/ui/editor_framework/editor_menu_registry.h"

#include "engine/core/error/error_code.h"
#include "engine/ui/editor_framework/editor_services.h"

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

struct ParsedMenuPath {
    std::string_view top;
    std::string_view leaf;
};

[[nodiscard]] auto ParseMenuPath(std::string_view path) -> ParsedMenuPath {
    const auto slash = path.find('/');
    if (slash == std::string_view::npos) {
        return ParsedMenuPath{.top = path, .leaf = {}};
    }
    return ParsedMenuPath{.top = path.substr(0, slash), .leaf = path.substr(slash + 1)};
}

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
        return Result<void>::Err(ErrorCode::AlreadyExists,
                                 "EditorMenuRegistry::RegisterMenuItem: duplicate path+command '" +
                                     key + "'");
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

auto EditorMenuRegistry::DrawMainMenu(EditorMenuContext& ctx) -> Result<void> {
    if (!impl_ || impl_->records.empty()) {
        return Result<void>::Ok();
    }

    auto records = impl_->records;
    std::sort(records.begin(), records.end(), [](const MenuRecord& a, const MenuRecord& b) {
        const auto aPath = ParseMenuPath(a.path);
        const auto bPath = ParseMenuPath(b.path);
        if (aPath.top != bPath.top) {
            return aPath.top < bPath.top;
        }
        if (a.order != b.order) {
            return a.order < b.order;
        }
        if (aPath.leaf != bPath.leaf) {
            return aPath.leaf < bPath.leaf;
        }
        return a.path < b.path;
    });

    if (!ImGui::BeginMainMenuBar()) {
        return Result<void>::Ok();
    }

    std::string currentTop;
    bool inMenu = false;
    Result<void> activationResult = Result<void>::Ok();

    for (const auto& record : records) {
        const auto parsed = ParseMenuPath(record.path);
        const std::string top(parsed.top);
        const std::string leaf(parsed.leaf);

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

        const auto& itemLabel = leaf.empty() ? record.label : leaf;
        if (ImGui::MenuItem(itemLabel.c_str(),
                            record.shortcut.empty() ? nullptr : record.shortcut.c_str())) {
            if (ctx.services == nullptr || ctx.services->commands == nullptr) {
                activationResult =
                    Result<void>::Err(ErrorCode::InvalidData,
                                      "EditorMenuRegistry::DrawMainMenu: commands service missing");
            } else {
                EditorCommandInvokeContext invokeCtx{.services = ctx.services};
                activationResult = ctx.services->commands->Execute(record.command, invokeCtx);
            }
        }
    }

    if (inMenu) {
        ImGui::EndMenu();
    }

    ImGui::EndMainMenuBar();
    return activationResult;
}

} // namespace duct::editor_framework
