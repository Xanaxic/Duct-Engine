#include "engine/ui/editor_framework/editor_menu_registry.h"

#include "engine/core/error/error_code.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/dgui/dgui_frame.h"
#include "engine/ui/editor_framework/editor_services.h"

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
                                 "EditorMenuRegistry::RegisterMenuItem: empty path",
                                 duct::ErrorSubsystem::Editor);
    }
    if (desc.label.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorMenuRegistry::RegisterMenuItem: empty label",
                                 duct::ErrorSubsystem::Editor);
    }

    if (!impl_) {
        impl_ = std::make_unique<Impl>();
    }

    const auto key = std::string(desc.path) + "|" + std::to_string(desc.command.value);
    if (impl_->keyToIndex.find(key) != impl_->keyToIndex.end()) {
        return Result<void>::Err(ErrorCode::AlreadyExists,
                                 "EditorMenuRegistry::RegisterMenuItem: duplicate path+command '" +
                                     key + "'",
                                 duct::ErrorSubsystem::Editor);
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

auto EditorMenuRegistry::DrawMenuItems(EditorMenuContext& ctx) -> Result<void> {
    if (!impl_ || impl_->records.empty()) {
        return Result<void>::Ok();
    }
    if (ctx.services == nullptr || ctx.services->dguiFrame == nullptr ||
        ctx.services->commands == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorMenuRegistry::DrawMenuItems: editor services are required",
                                 duct::ErrorSubsystem::Editor);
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

    std::string_view currentTop;
    dgui::DguiMenuScope currentMenu;
    const auto closeCurrentMenu = [&]() -> Result<void> {
        if (!currentMenu.IsVisible()) {
            return Result<void>::Ok();
        }
        return currentMenu.End();
    };

    for (const auto& record : records) {
        const auto parsed = ParseMenuPath(record.path);
        if (parsed.top != currentTop) {
            auto closed = closeCurrentMenu();
            if (closed.IsErr())
                return closed;
            currentTop = parsed.top;
            auto menu = dgui::DguiMenuScope::Begin(ctx.services->dguiFrame->Context(), currentTop);
            if (menu.IsErr()) {
                return Result<void>::Err(std::move(menu).TakeError());
            }
            currentMenu = std::move(menu).Unwrap();
        }
        if (!currentMenu.IsVisible()) {
            continue;
        }

        const std::string leaf(parsed.leaf);
        const std::string_view itemLabel =
            leaf.empty() ? std::string_view{record.label} : std::string_view{leaf};
        auto item =
            dgui::MenuItem(ctx.services->dguiFrame->Context(),
                           dgui::DguiMenuItemDesc{.label = itemLabel, .shortcut = record.shortcut});
        if (item.IsErr()) {
            return Result<void>::Err(std::move(item).TakeError());
        }
        if (item.Unwrap().activated) {
            EditorCommandInvokeContext invokeCtx{.services = ctx.services};
            auto executed = ctx.services->commands->Execute(record.command, invokeCtx);
            if (executed.IsErr()) {
                return duct::PropagateError(std::move(executed).TakeError(),
                                            "EditorMenuRegistry command");
            }
        }
    }
    return closeCurrentMenu();
}

} // namespace duct::editor_framework
