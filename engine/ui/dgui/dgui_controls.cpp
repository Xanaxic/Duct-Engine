#include "engine/ui/dgui/dgui_controls.h"

#include "engine/core/error/error_code.h"
#include "engine/ui/dgui/dgui_frame.h"
#include "engine/ui/dgui/internal/dgui_native_window.h"

#include <imgui.h>

#include <cmath>
#include <exception>
#include <string>
#include <utility>

namespace duct::dgui {

namespace {
[[nodiscard]] auto ValidateContext(const DguiContext& context, bool requireWindow) -> Result<void> {
    if (!context.IsActive() || ImGui::GetCurrentContext() == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DGUI control requires an active frame context");
    }
    if (requireWindow && !detail::HasActiveNativeWindow()) {
        return Result<void>::Err(ErrorCode::InvalidData, "DGUI control requires an active window");
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ValidateMenuLabel(std::string_view label, std::string_view owner)
    -> Result<void> {
    if (label.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData, std::string(owner) + " requires a label");
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ValidateTreeNodeDesc(const DguiTreeNodeDesc& desc) -> Result<void> {
    if (desc.stableId.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData, "DGUI tree node requires a stable ID");
    }
    if (desc.label.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData, "DGUI tree node requires a label");
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ValidateDockspaceDesc(const DguiDockspaceDesc& desc) -> Result<void> {
    if (desc.stableId.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData, "DGUI dockspace requires a stable ID");
    }
    if (!std::isfinite(desc.size.x) || !std::isfinite(desc.size.y) || desc.size.x <= 0.0F ||
        desc.size.y <= 0.0F) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DGUI dockspace size must be positive and finite");
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ValidateEditIdentity(std::string_view stableId, std::string_view label,
                                        std::string_view owner) -> Result<void> {
    if (stableId.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string(owner) + " requires a stable ID");
    }
    if (label.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData, std::string(owner) + " requires a label");
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto NativeLabel(std::string_view label, std::string_view stableId) -> std::string {
    return std::string(label) + "###" + std::string(stableId);
}

[[noreturn]] void TerminateScopeViolation() noexcept {
    std::terminate();
}
} // namespace

auto HasActiveWindow(const DguiContext& context) noexcept -> bool {
    return context.IsActive() && ImGui::GetCurrentContext() != nullptr &&
           detail::HasActiveNativeWindow();
}

auto CursorScreenPosition(const DguiContext& context) -> Result<DguiVec2> {
    auto valid = ValidateContext(context, true);
    if (valid.IsErr())
        return Result<DguiVec2>::Err(valid.GetError(), std::string(valid.GetMessage()));
    const ImVec2 value = ImGui::GetCursorScreenPos();
    return Result<DguiVec2>::Ok(DguiVec2{value.x, value.y});
}

auto ContentRegionAvailable(const DguiContext& context) -> Result<DguiVec2> {
    auto valid = ValidateContext(context, true);
    if (valid.IsErr())
        return Result<DguiVec2>::Err(valid.GetError(), std::string(valid.GetMessage()));
    const ImVec2 value = ImGui::GetContentRegionAvail();
    return Result<DguiVec2>::Ok(DguiVec2{value.x, value.y});
}

auto LastItemRect(const DguiContext& context) -> Result<DguiRect> {
    auto valid = ValidateContext(context, true);
    if (valid.IsErr())
        return Result<DguiRect>::Err(valid.GetError(), std::string(valid.GetMessage()));
    const ImVec2 min = ImGui::GetItemRectMin();
    const ImVec2 max = ImGui::GetItemRectMax();
    return Result<DguiRect>::Ok(DguiRect{{min.x, min.y}, {max.x, max.y}});
}

auto CurrentFramebufferScale(const DguiContext& context) -> Result<float> {
    auto valid = ValidateContext(context, false);
    if (valid.IsErr())
        return Result<float>::Err(valid.GetError(), std::string(valid.GetMessage()));
    const float scale = ImGui::GetIO().DisplayFramebufferScale.x;
    if (!std::isfinite(scale) || scale <= 0.0F) {
        return Result<float>::Err(ErrorCode::InvalidData,
                                  "DGUI framebuffer scale must be positive and finite");
    }
    return Result<float>::Ok(scale);
}

auto ItemHovered(const DguiContext& context) noexcept -> bool {
    return HasActiveWindow(context) && ImGui::IsItemHovered();
}
auto ItemActive(const DguiContext& context) noexcept -> bool {
    return HasActiveWindow(context) && ImGui::IsItemActive();
}
auto ItemActivated(const DguiContext& context) noexcept -> bool {
    return HasActiveWindow(context) && ImGui::IsItemActivated();
}
auto ItemEdited(const DguiContext& context) noexcept -> bool {
    return HasActiveWindow(context) && ImGui::IsItemEdited();
}
auto ItemId(const DguiContext& context) noexcept -> std::uint32_t {
    return HasActiveWindow(context) ? static_cast<std::uint32_t>(ImGui::GetItemID()) : 0;
}

auto Dummy(const DguiContext& context, DguiVec2 size) -> Result<void> {
    auto valid = ValidateContext(context, true);
    if (valid.IsErr())
        return valid;
    ImGui::Dummy(ImVec2{size.x, size.y});
    return Result<void>::Ok();
}
auto SameLine(const DguiContext& context) -> Result<void> {
    auto valid = ValidateContext(context, true);
    if (valid.IsErr())
        return valid;
    ImGui::SameLine();
    return Result<void>::Ok();
}
auto SetItemDefaultFocus(const DguiContext& context) -> Result<void> {
    auto valid = ValidateContext(context, true);
    if (valid.IsErr())
        return valid;
    ImGui::SetItemDefaultFocus();
    return Result<void>::Ok();
}
auto SetCursorScreenPosition(const DguiContext& context, DguiVec2 position) -> Result<void> {
    auto valid = ValidateContext(context, true);
    if (valid.IsErr())
        return valid;
    if (!std::isfinite(position.x) || !std::isfinite(position.y)) {
        return Result<void>::Err(ErrorCode::InvalidData, "DGUI cursor position must be finite");
    }
    ImGui::SetCursorScreenPos(ImVec2{position.x, position.y});
    return Result<void>::Ok();
}

auto TextUnformatted(const DguiContext& context, std::string_view text) -> Result<void> {
    auto valid = ValidateContext(context, true);
    if (valid.IsErr())
        return valid;
    ImGui::TextUnformatted(text.data(), text.data() + text.size());
    return Result<void>::Ok();
}
auto TextDisabled(const DguiContext& context, std::string_view text) -> Result<void> {
    auto valid = ValidateContext(context, true);
    if (valid.IsErr())
        return valid;
    ImGui::TextDisabled("%.*s", static_cast<int>(text.size()), text.data());
    return Result<void>::Ok();
}
auto TextWrapped(const DguiContext& context, std::string_view text) -> Result<void> {
    auto valid = ValidateContext(context, true);
    if (valid.IsErr())
        return valid;
    ImGui::TextWrapped("%.*s", static_cast<int>(text.size()), text.data());
    return Result<void>::Ok();
}
auto Separator(const DguiContext& context) -> Result<void> {
    auto valid = ValidateContext(context, true);
    if (valid.IsErr())
        return valid;
    ImGui::Separator();
    return Result<void>::Ok();
}
auto SeparatorText(const DguiContext& context, std::string_view text) -> Result<void> {
    auto valid = ValidateContext(context, true);
    if (valid.IsErr())
        return valid;
    ImGui::SeparatorText(std::string(text).c_str());
    return Result<void>::Ok();
}
auto LabelValue(const DguiContext& context, std::string_view label, std::string_view value)
    -> Result<void> {
    auto valid = ValidateContext(context, true);
    if (valid.IsErr())
        return valid;
    ImGui::LabelText(std::string(label).c_str(), "%.*s", static_cast<int>(value.size()),
                     value.data());
    return Result<void>::Ok();
}

DguiGroupScope::~DguiGroupScope() {
    if (!active_)
        return;
    auto ended = End();
    if (ended.IsErr())
        TerminateScopeViolation();
}
DguiGroupScope::DguiGroupScope(DguiGroupScope&& other) noexcept
    : context_(other.context_), active_(other.active_) {
    other.context_ = nullptr;
    other.active_ = false;
}
auto DguiGroupScope::operator=(DguiGroupScope&& other) noexcept -> DguiGroupScope& {
    if (this == &other)
        return *this;
    if (active_) {
        auto ended = End();
        if (ended.IsErr())
            TerminateScopeViolation();
    }
    context_ = other.context_;
    active_ = other.active_;
    other.context_ = nullptr;
    other.active_ = false;
    return *this;
}
auto DguiGroupScope::Begin(const DguiContext& context) -> Result<DguiGroupScope> {
    auto valid = ValidateContext(context, true);
    if (valid.IsErr()) {
        return Result<DguiGroupScope>::Err(valid.GetError(), std::string(valid.GetMessage()));
    }
    ImGui::BeginGroup();
    DguiGroupScope scope;
    scope.context_ = &context;
    scope.active_ = true;
    return Result<DguiGroupScope>::Ok(std::move(scope));
}
auto DguiGroupScope::End() -> Result<void> {
    if (!active_ || context_ == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DguiGroupScope::End called without an active scope");
    }
    auto valid = ValidateContext(*context_, true);
    if (valid.IsErr())
        return valid;
    ImGui::EndGroup();
    active_ = false;
    context_ = nullptr;
    return Result<void>::Ok();
}

DguiMenuBarScope::~DguiMenuBarScope() {
    if (!active_)
        return;
    auto ended = End();
    if (ended.IsErr())
        TerminateScopeViolation();
}

DguiMenuBarScope::DguiMenuBarScope(DguiMenuBarScope&& other) noexcept
    : context_(other.context_), active_(other.active_), visible_(other.visible_) {
    other.context_ = nullptr;
    other.active_ = false;
    other.visible_ = false;
}

auto DguiMenuBarScope::operator=(DguiMenuBarScope&& other) noexcept -> DguiMenuBarScope& {
    if (this == &other)
        return *this;
    if (active_) {
        auto ended = End();
        if (ended.IsErr())
            TerminateScopeViolation();
    }
    context_ = other.context_;
    active_ = other.active_;
    visible_ = other.visible_;
    other.context_ = nullptr;
    other.active_ = false;
    other.visible_ = false;
    return *this;
}

auto DguiMenuBarScope::Begin(const DguiContext& context) -> Result<DguiMenuBarScope> {
    auto valid = ValidateContext(context, true);
    if (valid.IsErr()) {
        return Result<DguiMenuBarScope>::Err(valid.GetError(), std::string(valid.GetMessage()));
    }

    DguiMenuBarScope scope;
    scope.context_ = &context;
    scope.visible_ = ImGui::BeginMenuBar();
    scope.active_ = scope.visible_;
    return Result<DguiMenuBarScope>::Ok(std::move(scope));
}

auto DguiMenuBarScope::End() -> Result<void> {
    if (!active_ || context_ == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DguiMenuBarScope::End called without an active scope");
    }
    auto valid = ValidateContext(*context_, true);
    if (valid.IsErr())
        return valid;
    ImGui::EndMenuBar();
    active_ = false;
    visible_ = false;
    context_ = nullptr;
    return Result<void>::Ok();
}

DguiMenuScope::~DguiMenuScope() {
    if (!active_)
        return;
    auto ended = End();
    if (ended.IsErr())
        TerminateScopeViolation();
}

DguiMenuScope::DguiMenuScope(DguiMenuScope&& other) noexcept
    : context_(other.context_), active_(other.active_), visible_(other.visible_) {
    other.context_ = nullptr;
    other.active_ = false;
    other.visible_ = false;
}

auto DguiMenuScope::operator=(DguiMenuScope&& other) noexcept -> DguiMenuScope& {
    if (this == &other)
        return *this;
    if (active_) {
        auto ended = End();
        if (ended.IsErr())
            TerminateScopeViolation();
    }
    context_ = other.context_;
    active_ = other.active_;
    visible_ = other.visible_;
    other.context_ = nullptr;
    other.active_ = false;
    other.visible_ = false;
    return *this;
}

auto DguiMenuScope::Begin(const DguiContext& context, std::string_view label)
    -> Result<DguiMenuScope> {
    auto validLabel = ValidateMenuLabel(label, "DGUI menu");
    if (validLabel.IsErr()) {
        return Result<DguiMenuScope>::Err(validLabel.GetError(),
                                          std::string(validLabel.GetMessage()));
    }
    auto valid = ValidateContext(context, true);
    if (valid.IsErr()) {
        return Result<DguiMenuScope>::Err(valid.GetError(), std::string(valid.GetMessage()));
    }

    DguiMenuScope scope;
    scope.context_ = &context;
    scope.visible_ = ImGui::BeginMenu(std::string(label).c_str());
    scope.active_ = scope.visible_;
    return Result<DguiMenuScope>::Ok(std::move(scope));
}

auto DguiMenuScope::End() -> Result<void> {
    if (!active_ || context_ == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DguiMenuScope::End called without an active scope");
    }
    auto valid = ValidateContext(*context_, true);
    if (valid.IsErr())
        return valid;
    ImGui::EndMenu();
    active_ = false;
    visible_ = false;
    context_ = nullptr;
    return Result<void>::Ok();
}

auto MenuItem(const DguiContext& context, const DguiMenuItemDesc& desc)
    -> Result<DguiMenuItemResult> {
    auto validLabel = ValidateMenuLabel(desc.label, "DGUI menu item");
    if (validLabel.IsErr()) {
        return Result<DguiMenuItemResult>::Err(validLabel.GetError(),
                                               std::string(validLabel.GetMessage()));
    }
    auto valid = ValidateContext(context, true);
    if (valid.IsErr()) {
        return Result<DguiMenuItemResult>::Err(valid.GetError(), std::string(valid.GetMessage()));
    }
    const std::string label{desc.label};
    const std::string shortcut{desc.shortcut};
    const bool activated =
        ImGui::MenuItem(label.c_str(), shortcut.empty() ? nullptr : shortcut.c_str(), desc.selected,
                        !desc.disabled);
    return Result<DguiMenuItemResult>::Ok(DguiMenuItemResult{
        .activated = !desc.disabled && activated,
    });
}

auto Dockspace(const DguiContext& context, const DguiDockspaceDesc& desc)
    -> Result<DguiDockspaceResult> {
    auto validDesc = ValidateDockspaceDesc(desc);
    if (validDesc.IsErr()) {
        return Result<DguiDockspaceResult>::Err(validDesc.GetError(),
                                                std::string(validDesc.GetMessage()));
    }
    auto valid = ValidateContext(context, true);
    if (valid.IsErr()) {
        return Result<DguiDockspaceResult>::Err(valid.GetError(), std::string(valid.GetMessage()));
    }

    const auto nativeId = static_cast<ImGuiID>(HashStableId(desc.stableId));
    ImGui::DockSpace(nativeId, ImVec2{desc.size.x, desc.size.y});
    return Result<DguiDockspaceResult>::Ok(DguiDockspaceResult{
        .nativeId = static_cast<std::uint32_t>(nativeId),
    });
}

auto BoolEdit(const DguiContext& context, const DguiBoolEditDesc& desc)
    -> Result<DguiEditResult<bool>> {
    auto identity = ValidateEditIdentity(desc.stableId, desc.label, "DGUI bool edit");
    if (identity.IsErr()) {
        return Result<DguiEditResult<bool>>::Err(identity.GetError(),
                                                 std::string(identity.GetMessage()));
    }
    auto valid = ValidateContext(context, true);
    if (valid.IsErr()) {
        return Result<DguiEditResult<bool>>::Err(valid.GetError(), std::string(valid.GetMessage()));
    }
    bool value = desc.value;
    const bool changed = ImGui::Checkbox(NativeLabel(desc.label, desc.stableId).c_str(), &value);
    return Result<DguiEditResult<bool>>::Ok(DguiEditResult<bool>{
        .changed = changed,
        .active = ImGui::IsItemActive(),
        .value = value,
    });
}

auto Int32Edit(const DguiContext& context, const DguiInt32EditDesc& desc)
    -> Result<DguiEditResult<std::int32_t>> {
    auto identity = ValidateEditIdentity(desc.stableId, desc.label, "DGUI int32 edit");
    if (identity.IsErr()) {
        return Result<DguiEditResult<std::int32_t>>::Err(identity.GetError(),
                                                         std::string(identity.GetMessage()));
    }
    auto valid = ValidateContext(context, true);
    if (valid.IsErr()) {
        return Result<DguiEditResult<std::int32_t>>::Err(valid.GetError(),
                                                         std::string(valid.GetMessage()));
    }
    int value = desc.value;
    const bool changed = ImGui::InputInt(NativeLabel(desc.label, desc.stableId).c_str(), &value);
    return Result<DguiEditResult<std::int32_t>>::Ok(DguiEditResult<std::int32_t>{
        .changed = changed,
        .active = ImGui::IsItemActive(),
        .value = static_cast<std::int32_t>(value),
    });
}

auto FloatEdit(const DguiContext& context, const DguiFloatEditDesc& desc)
    -> Result<DguiEditResult<float>> {
    auto identity = ValidateEditIdentity(desc.stableId, desc.label, "DGUI float edit");
    if (identity.IsErr()) {
        return Result<DguiEditResult<float>>::Err(identity.GetError(),
                                                  std::string(identity.GetMessage()));
    }
    auto valid = ValidateContext(context, true);
    if (valid.IsErr()) {
        return Result<DguiEditResult<float>>::Err(valid.GetError(),
                                                  std::string(valid.GetMessage()));
    }
    float value = desc.value;
    const bool changed = ImGui::InputFloat(NativeLabel(desc.label, desc.stableId).c_str(), &value);
    return Result<DguiEditResult<float>>::Ok(DguiEditResult<float>{
        .changed = changed,
        .active = ImGui::IsItemActive(),
        .value = value,
    });
}

auto Float3Edit(const DguiContext& context, const DguiFloat3EditDesc& desc)
    -> Result<DguiEditResult<math::float3>> {
    auto identity = ValidateEditIdentity(desc.stableId, desc.label, "DGUI float3 edit");
    if (identity.IsErr()) {
        return Result<DguiEditResult<math::float3>>::Err(identity.GetError(),
                                                         std::string(identity.GetMessage()));
    }
    auto valid = ValidateContext(context, true);
    if (valid.IsErr()) {
        return Result<DguiEditResult<math::float3>>::Err(valid.GetError(),
                                                         std::string(valid.GetMessage()));
    }
    float value[3] = {desc.value.x, desc.value.y, desc.value.z};
    const bool changed = ImGui::InputFloat3(NativeLabel(desc.label, desc.stableId).c_str(), value);
    return Result<DguiEditResult<math::float3>>::Ok(DguiEditResult<math::float3>{
        .changed = changed,
        .active = ImGui::IsItemActive(),
        .value = math::float3{value[0], value[1], value[2]},
    });
}

DguiTreeNodeScope::~DguiTreeNodeScope() {
    if (!active_)
        return;
    auto ended = End();
    if (ended.IsErr())
        TerminateScopeViolation();
}

DguiTreeNodeScope::DguiTreeNodeScope(DguiTreeNodeScope&& other) noexcept
    : context_(other.context_), active_(other.active_), open_(other.open_),
      clicked_(other.clicked_), popRequired_(other.popRequired_) {
    other.context_ = nullptr;
    other.active_ = false;
    other.open_ = false;
    other.clicked_ = false;
    other.popRequired_ = false;
}

auto DguiTreeNodeScope::operator=(DguiTreeNodeScope&& other) noexcept -> DguiTreeNodeScope& {
    if (this == &other)
        return *this;
    if (active_) {
        auto ended = End();
        if (ended.IsErr())
            TerminateScopeViolation();
    }
    context_ = other.context_;
    active_ = other.active_;
    open_ = other.open_;
    clicked_ = other.clicked_;
    popRequired_ = other.popRequired_;
    other.context_ = nullptr;
    other.active_ = false;
    other.open_ = false;
    other.clicked_ = false;
    other.popRequired_ = false;
    return *this;
}

auto DguiTreeNodeScope::Begin(const DguiContext& context, const DguiTreeNodeDesc& desc)
    -> Result<DguiTreeNodeScope> {
    auto validDesc = ValidateTreeNodeDesc(desc);
    if (validDesc.IsErr()) {
        return Result<DguiTreeNodeScope>::Err(validDesc.GetError(),
                                              std::string(validDesc.GetMessage()));
    }
    auto valid = ValidateContext(context, true);
    if (valid.IsErr()) {
        return Result<DguiTreeNodeScope>::Err(valid.GetError(), std::string(valid.GetMessage()));
    }

    ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_SpanAvailWidth;
    if (desc.leaf)
        flags |= ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen;
    if (desc.selected)
        flags |= ImGuiTreeNodeFlags_Selected;
    if (desc.defaultOpen)
        flags |= ImGuiTreeNodeFlags_DefaultOpen;

    const std::string nativeLabel = std::string(desc.label) + "###" + std::string(desc.stableId);
    DguiTreeNodeScope scope;
    scope.context_ = &context;
    scope.open_ = ImGui::TreeNodeEx(nativeLabel.c_str(), flags);
    scope.clicked_ = ImGui::IsItemClicked();
    scope.popRequired_ = scope.open_ && !desc.leaf;
    scope.active_ = true;
    return Result<DguiTreeNodeScope>::Ok(std::move(scope));
}

auto DguiTreeNodeScope::End() -> Result<void> {
    if (!active_ || context_ == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DguiTreeNodeScope::End called without an active scope");
    }
    auto valid = ValidateContext(*context_, true);
    if (valid.IsErr())
        return valid;
    if (popRequired_) {
        ImGui::TreePop();
    }
    context_ = nullptr;
    active_ = false;
    open_ = false;
    clicked_ = false;
    popRequired_ = false;
    return Result<void>::Ok();
}

auto PackColor(const math::float4& color) noexcept -> std::uint32_t {
    return ImGui::ColorConvertFloat4ToU32(ImVec4{color.x, color.y, color.z, color.w});
}

} // namespace duct::dgui
