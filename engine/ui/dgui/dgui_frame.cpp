#include "engine/ui/dgui/dgui_frame.h"

#include "engine/core/error/error_code.h"
#include "engine/ui/dgui/dgui_layout.h"
#include "engine/ui/dgui/internal/dgui_context_internal.h"
#include "engine/ui/dgui/internal/dgui_native_font.h"
#include "engine/ui/dgui/internal/dgui_native_style.h"
#include "engine/ui/ui_theme/ui_theme.h"

#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <exception>
#include <limits>
#include <string>
#include <utility>

namespace duct::dgui {

namespace {

std::atomic<std::uint64_t> gNextRuntimeGeneration{1};

[[nodiscard]] auto AllocateRuntimeGeneration() noexcept -> Result<std::uint64_t> {
    std::uint64_t candidate = gNextRuntimeGeneration.load(std::memory_order_relaxed);
    while (candidate != 0 &&
           !gNextRuntimeGeneration.compare_exchange_weak(
               candidate, candidate + 1, std::memory_order_relaxed, std::memory_order_relaxed)) {
    }
    if (candidate == 0) {
        return Result<std::uint64_t>::Err(ErrorCode::PoolExhausted,
                                          "DGUI runtime generation space is exhausted",
                                          duct::ErrorSubsystem::Editor);
    }
    return Result<std::uint64_t>::Ok(candidate);
}

[[nodiscard]] auto ValidateWindowDesc(const DguiWindowDesc& desc) -> Result<void> {
    if (desc.stableId == nullptr || desc.stableId[0] == '\0') {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DguiWindowScope requires a non-empty stableId",
                                 duct::ErrorSubsystem::Editor);
    }
    if (desc.title == nullptr || desc.title[0] == '\0') {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DguiWindowScope requires a non-empty title",
                                 duct::ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

[[noreturn]] void TerminateDguiContractViolation() noexcept {
    std::terminate();
}

void NativeEndWindow(std::uint8_t kind, bool nativeEndRequired, std::uint8_t nativeStyleToken) {
    if (nativeEndRequired) {
        switch (static_cast<DguiWindowKind>(kind)) {
        case DguiWindowKind::Normal:
            ImGui::End();
            break;
        case DguiWindowKind::Modal:
            ImGui::EndPopup();
            break;
        case DguiWindowKind::Child:
            ImGui::EndChild();
            break;
        }
    }
    detail::PopNativeStyle(nativeStyleToken);
}

void NativeEndSemanticScope(DguiSemanticScopeKind kind, bool nativeEndRequired,
                            std::uint8_t variant, void* nativeTarget) {
    if (!nativeEndRequired) {
        return;
    }
    switch (kind) {
    case DguiSemanticScopeKind::Group:
        ImGui::EndGroup();
        break;
    case DguiSemanticScopeKind::Style:
        detail::PopNativeStyle(variant);
        break;
    case DguiSemanticScopeKind::Popup:
        ImGui::EndPopup();
        break;
    case DguiSemanticScopeKind::ModalPopup:
        ImGui::EndPopup();
        detail::PopNativeStyle(variant);
        break;
    case DguiSemanticScopeKind::Child:
        ImGui::EndChild();
        break;
    case DguiSemanticScopeKind::MenuBar:
        ImGui::EndMenuBar();
        break;
    case DguiSemanticScopeKind::Menu:
        ImGui::EndMenu();
        break;
    case DguiSemanticScopeKind::TreeNode:
        ImGui::TreePop();
        break;
    case DguiSemanticScopeKind::Clip: {
        auto* drawList = static_cast<ImDrawList*>(nativeTarget);
        if (drawList != nullptr) {
            drawList->PopClipRect();
        }
        break;
    }
    case DguiSemanticScopeKind::Disabled:
        ImGui::EndDisabled();
        break;
    case DguiSemanticScopeKind::Id:
        ImGui::PopID();
        break;
    case DguiSemanticScopeKind::DockHost:
    case DguiSemanticScopeKind::DockPane:
    case DguiSemanticScopeKind::AuxiliaryHostWindow:
        // Their owning runtimes close the corresponding native scopes.
        break;
    }
}

} // namespace

auto DguiRuntime::BeginFrame(ui_runtime::UiHostFrameToken hostToken,
                             const ui_runtime::UiDrawContext& ui) -> Result<DguiFrame> {
    if (!hostToken.IsValid()) {
        return Result<DguiFrame>::Err(ErrorCode::InvalidData,
                                      "DguiRuntime::BeginFrame requires a valid host token",
                                      duct::ErrorSubsystem::Editor);
    }
    if (activeSerial_ != 0) {
        return Result<DguiFrame>::Err(ErrorCode::InvalidState,
                                      "DguiRuntime::BeginFrame called while a frame is active",
                                      duct::ErrorSubsystem::Editor);
    }
    if (ImGui::GetCurrentContext() == nullptr) {
        return Result<DguiFrame>::Err(ErrorCode::InvalidData,
                                      "DguiRuntime::BeginFrame requires a native context",
                                      duct::ErrorSubsystem::Editor);
    }
    if (generation_ == 0) {
        auto generation = AllocateRuntimeGeneration();
        if (generation.IsErr()) {
            return Result<DguiFrame>::Err(std::move(generation).TakeError());
        }
        generation_ = generation.Unwrap();
    }
    if (!activeModalStableId_.empty()) {
        const ImGuiID activeModalId = static_cast<ImGuiID>(activeModalNativeId_);
        bool activeModalIsOpen = false;
        for (int index = 0; index < GImGui->OpenPopupStack.Size; ++index) {
            if (GImGui->OpenPopupStack[index].PopupId == activeModalId) {
                activeModalIsOpen = true;
                break;
            }
        }
        if (!activeModalIsOpen) {
            activeModalStableId_.clear();
            activeModalNativeId_ = 0;
        }
    }
    visibleModalStableId_.clear();
    auto context = detail::BuildDguiContext(*this, hostToken, ui);
    if (context.IsErr()) {
        return Result<DguiFrame>::Err(std::move(context).TakeError());
    }

    DguiFrame frame;
    frame.runtime_ = this;
    frame.context_ = context.Unwrap();
    frame.hostToken_ = hostToken;
    frame.active_ = true;
    activeSerial_ = hostToken.Serial();
    return Result<DguiFrame>::Ok(std::move(frame));
}

auto DguiRuntime::IsFrameActive(std::uint64_t serial) const noexcept -> bool {
    return serial != 0 && serial == activeSerial_;
}

void DguiRuntime::Reset() noexcept {
    if (activeSerial_ != 0 || !semanticScopes_.empty()) {
        TerminateDguiContractViolation();
    }
    nextScopeId_ = 1;
    generation_ = 0;
    semanticScopes_.clear();
    activeModalStableId_.clear();
    visibleModalStableId_.clear();
    activeModalNativeId_ = 0;
    observedSemanticTargetId_.clear();
    observedSemanticTarget_.reset();
}

auto DguiRuntime::CompleteFrame(std::uint64_t serial) -> Result<void> {
    if (!IsFrameActive(serial)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DguiRuntime token does not match the active frame",
                                 duct::ErrorSubsystem::Editor);
    }
    if (!semanticScopes_.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DguiRuntime frame completed with open semantic scopes",
                                 duct::ErrorSubsystem::Editor);
    }
    activeSerial_ = 0;
    visibleModalStableId_.clear();
    observedSemanticTargetId_.clear();
    observedSemanticTarget_.reset();
    return Result<void>::Ok();
}

auto DguiRuntime::ObserveSemanticTarget(std::uint64_t serial, std::string_view id) -> Result<void> {
    if (!IsFrameActive(serial)) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "DGUI semantic target observation requires the active frame",
                                 duct::ErrorSubsystem::Editor);
    }
    if (id.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DGUI semantic target observation requires a non-empty id",
                                 duct::ErrorSubsystem::Editor);
    }
    if (!observedSemanticTargetId_.empty()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "DGUI frame already observes a semantic target",
                                 duct::ErrorSubsystem::Editor);
    }
    observedSemanticTargetId_ = id;
    observedSemanticTarget_.reset();
    return Result<void>::Ok();
}

auto DguiRuntime::RecordSemanticTarget(std::uint64_t serial, std::string_view id,
                                       DguiSemanticTargetKind kind, DguiRect logicalRect)
    -> Result<void> {
    if (!IsFrameActive(serial)) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "DGUI semantic target recording requires the active frame",
                                 duct::ErrorSubsystem::Editor);
    }
    if (observedSemanticTargetId_.empty() || observedSemanticTargetId_ != id) {
        return Result<void>::Ok();
    }
    if (!IsFiniteNonEmptyRect(logicalRect)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DGUI semantic target requires a finite non-empty logical rect",
                                 duct::ErrorSubsystem::Editor);
    }
    if (observedSemanticTarget_.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "DGUI observed semantic target was recorded more than once",
                                 duct::ErrorSubsystem::Editor);
    }
    observedSemanticTarget_ = DguiSemanticTarget{
        .id = std::string(id),
        .kind = kind,
        .logicalRect = logicalRect,
    };
    return Result<void>::Ok();
}

auto DguiRuntime::ObservedSemanticTarget(std::uint64_t serial) const -> Result<DguiSemanticTarget> {
    if (!IsFrameActive(serial)) {
        return Result<DguiSemanticTarget>::Err(
            ErrorCode::InvalidState, "DGUI semantic target query requires the active frame",
            duct::ErrorSubsystem::Editor);
    }
    if (observedSemanticTargetId_.empty()) {
        return Result<DguiSemanticTarget>::Err(ErrorCode::InvalidState,
                                               "DGUI frame has no semantic target observation",
                                               duct::ErrorSubsystem::Editor);
    }
    if (!observedSemanticTarget_.has_value()) {
        return Result<DguiSemanticTarget>::Err(
            ErrorCode::InvalidState, "DGUI observed semantic target was not drawn in this frame",
            duct::ErrorSubsystem::Editor);
    }
    return Result<DguiSemanticTarget>::Ok(*observedSemanticTarget_);
}

auto DguiRuntime::AbortFrame(std::uint64_t serial) -> Result<void> {
    return CompleteFrame(serial);
}

auto DguiRuntime::RegisterSemanticScope(std::uint64_t serial, DguiSemanticScopeKind kind,
                                        bool nativeEndRequired, std::uint8_t variant,
                                        void* nativeTarget) -> Result<std::uint64_t> {
    if (!IsFrameActive(serial)) {
        return Result<std::uint64_t>::Err(ErrorCode::InvalidData,
                                          "DGUI semantic scope requires the active frame",
                                          duct::ErrorSubsystem::Editor);
    }
    if (kind == DguiSemanticScopeKind::Clip && nativeEndRequired && nativeTarget == nullptr) {
        return Result<std::uint64_t>::Err(ErrorCode::InvalidData,
                                          "DGUI clip scope requires the bound native draw target",
                                          duct::ErrorSubsystem::Editor);
    }
    const std::uint64_t id = nextScopeId_++;
    semanticScopes_.push_back(SemanticScopeRecord{
        .id = id,
        .kind = kind,
        .nativeEndRequired = nativeEndRequired,
        .variant = variant,
        .nativeTarget = nativeTarget,
    });
    return Result<std::uint64_t>::Ok(id);
}

auto DguiRuntime::CloseSemanticScope(std::uint64_t serial, std::uint64_t id,
                                     DguiSemanticScopeKind kind, bool nativeEndRequired,
                                     std::uint8_t variant) -> Result<void> {
    if (!IsFrameActive(serial) || semanticScopes_.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData, "DGUI semantic scope stack is empty",
                                 duct::ErrorSubsystem::Editor);
    }
    const SemanticScopeRecord record = semanticScopes_.back();
    if (record.id != id || record.kind != kind || record.nativeEndRequired != nativeEndRequired ||
        record.variant != variant) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DGUI semantic scopes must close in reverse order",
                                 duct::ErrorSubsystem::Editor);
    }
    NativeEndSemanticScope(record.kind, record.nativeEndRequired, record.variant,
                           record.nativeTarget);
    semanticScopes_.pop_back();
    return Result<void>::Ok();
}

auto DguiRuntime::HasSemanticScopes(std::uint64_t serial) const noexcept -> bool {
    return IsFrameActive(serial) && !semanticScopes_.empty();
}

auto DguiRuntime::AbortSemanticScopes(std::uint64_t serial) -> Result<void> {
    if (!IsFrameActive(serial)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DGUI semantic scope abort requires the active frame",
                                 duct::ErrorSubsystem::Editor);
    }
    while (!semanticScopes_.empty()) {
        const SemanticScopeRecord record = semanticScopes_.back();
        NativeEndSemanticScope(record.kind, record.nativeEndRequired, record.variant,
                               record.nativeTarget);
        semanticScopes_.pop_back();
    }
    return Result<void>::Ok();
}

auto DguiRuntime::ValidatePopupOpenRequest(std::uint64_t serial, std::string_view stableId)
    -> Result<void> {
    if (!IsFrameActive(serial)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DGUI popup request requires the active frame",
                                 duct::ErrorSubsystem::Editor);
    }
    if ((!activeModalStableId_.empty() && activeModalStableId_ != stableId) ||
        (!visibleModalStableId_.empty() && visibleModalStableId_ != stableId)) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "DGUI modal replacement requires closing the active modal in a later frame",
            duct::ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

auto DguiRuntime::RegisterVisibleModal(std::uint64_t serial, std::string_view stableId,
                                       std::uint32_t nativeId) -> Result<void> {
    auto allowed = ValidatePopupOpenRequest(serial, stableId);
    if (allowed.IsErr()) {
        return allowed;
    }
    if (nativeId == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DGUI visible modal requires a native popup identity",
                                 duct::ErrorSubsystem::Editor);
    }
    if (activeModalStableId_.empty()) {
        activeModalStableId_ = stableId;
        activeModalNativeId_ = nativeId;
    } else if (activeModalNativeId_ != nativeId) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DGUI active modal identity changed unexpectedly",
                                 duct::ErrorSubsystem::Editor);
    }
    visibleModalStableId_ = stableId;
    return Result<void>::Ok();
}

auto DguiRuntime::CloseActiveModal(std::uint64_t serial) -> Result<void> {
    if (!IsFrameActive(serial)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DGUI modal close requires the active frame",
                                 duct::ErrorSubsystem::Editor);
    }
    if (activeModalStableId_.empty() || activeModalNativeId_ == 0) {
        return Result<void>::Err(ErrorCode::InvalidState, "DGUI has no active modal to close",
                                 duct::ErrorSubsystem::Editor);
    }
    ImGuiContext* nativeContext = ImGui::GetCurrentContext();
    if (nativeContext == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DGUI modal close requires a native context",
                                 duct::ErrorSubsystem::Editor);
    }
    ImGuiContext& native = *nativeContext;
    const ImGuiID nativeId = static_cast<ImGuiID>(activeModalNativeId_);
    for (int index = native.OpenPopupStack.Size - 1; index >= 0; --index) {
        if (native.OpenPopupStack[index].PopupId == nativeId) {
            ImGui::ClosePopupToLevel(index, true);
            return Result<void>::Ok();
        }
    }
    return Result<void>::Ok();
}

DguiFrame::~DguiFrame() {
    if (active_) {
        TerminateDguiContractViolation();
    }
}

auto DguiFrame::ObserveSemanticTarget(std::string_view id) -> Result<void> {
    if (!active_ || runtime_ == nullptr || !hostToken_.IsValid()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "DguiFrame semantic target observation requires an active frame",
                                 duct::ErrorSubsystem::Editor);
    }
    return runtime_->ObserveSemanticTarget(hostToken_.Serial(), id);
}

auto DguiFrame::ObservedSemanticTarget() const -> Result<DguiSemanticTarget> {
    if (!active_ || runtime_ == nullptr || !hostToken_.IsValid()) {
        return Result<DguiSemanticTarget>::Err(
            ErrorCode::InvalidState, "DguiFrame semantic target query requires an active frame",
            duct::ErrorSubsystem::Editor);
    }
    return runtime_->ObservedSemanticTarget(hostToken_.Serial());
}

auto DguiFrame::DrawMainViewportResizePresentation(
    const DguiMainViewportResizePresentationDesc& desc) -> Result<void> {
    if (!active_ || runtime_ == nullptr || !hostToken_.IsValid()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "DguiFrame resize presentation requires an active frame",
                                 duct::ErrorSubsystem::Editor);
    }
    if (!windowScopes_.empty()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "DguiFrame resize presentation requires closed window scopes",
                                 duct::ErrorSubsystem::Editor);
    }
    if (desc.label.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DguiFrame resize presentation requires a label",
                                 duct::ErrorSubsystem::Editor);
    }
    if ((desc.backgroundColor & 0xFF000000U) != 0xFF000000U) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "DguiFrame resize presentation requires an opaque background color",
            duct::ErrorSubsystem::Editor);
    }
    if (ImGui::GetCurrentContext() == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "DguiFrame resize presentation requires a native context",
                                 duct::ErrorSubsystem::Editor);
    }
    ImGuiViewport* viewport = ImGui::GetMainViewport();
    if (viewport == nullptr || !std::isfinite(viewport->Pos.x) || !std::isfinite(viewport->Pos.y) ||
        !std::isfinite(viewport->Size.x) || !std::isfinite(viewport->Size.y) ||
        viewport->Size.x <= 0.0F || viewport->Size.y <= 0.0F) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "DguiFrame resize presentation requires a finite non-empty viewport",
            duct::ErrorSubsystem::Editor);
    }

    const auto* ui = detail::DguiContextAccess::DrawContext(context_);
    if (ui == nullptr || ui->theme == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DguiFrame resize presentation requires a theme store",
                                 duct::ErrorSubsystem::Editor);
    }
    auto fontBinding = ui_theme::TryFont(*ui->theme, ui_theme::UiFontRole::ResizePresentation);
    if (fontBinding.IsErr()) {
        return Result<void>::Err(std::move(fontBinding).TakeError());
    }
    auto nativeFont =
        detail::ResolveNativeFont(fontBinding.Unwrap().handle, "DguiFrame resize presentation");
    if (nativeFont.IsErr()) {
        return Result<void>::Err(std::move(nativeFont).TakeError());
    }

    const char* textBegin = desc.label.data();
    const char* textEnd = textBegin + desc.label.size();
    ImFont* font = nativeFont.Unwrap();
    const float fontSizePx = fontBinding.Unwrap().sizePx;
    const ImVec2 textSize = font->CalcTextSizeA(fontSizePx, std::numeric_limits<float>::max(), 0.0F,
                                                textBegin, textEnd);
    const ImVec2 textPosition{
        viewport->Pos.x + (viewport->Size.x - textSize.x) * 0.5F,
        viewport->Pos.y + (viewport->Size.y - textSize.y) * 0.5F,
    };
    ImDrawList* foreground = ImGui::GetForegroundDrawList(viewport);
    foreground->AddRectFilled(
        viewport->Pos,
        ImVec2{viewport->Pos.x + viewport->Size.x, viewport->Pos.y + viewport->Size.y},
        static_cast<ImU32>(desc.backgroundColor));
    foreground->AddText(font, fontSizePx, textPosition, static_cast<ImU32>(desc.labelColor),
                        textBegin, textEnd);
    return Result<void>::Ok();
}

auto DguiFrame::RecordSemanticTarget(std::string_view id, DguiSemanticTargetKind kind,
                                     DguiRect logicalRect) -> Result<void> {
    if (!active_ || runtime_ == nullptr || !hostToken_.IsValid()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "DguiFrame semantic target recording requires an active frame",
                                 duct::ErrorSubsystem::Editor);
    }
    return runtime_->RecordSemanticTarget(hostToken_.Serial(), id, kind, logicalRect);
}

DguiFrame::DguiFrame(DguiFrame&& other) noexcept
    : runtime_(other.runtime_), context_(other.context_), hostToken_(other.hostToken_),
      windowScopes_(std::move(other.windowScopes_)), nextScopeId_(other.nextScopeId_),
      active_(other.active_) {
    other.runtime_ = nullptr;
    other.context_ = DguiContext{};
    other.hostToken_ = ui_runtime::UiHostFrameToken{};
    other.nextScopeId_ = 1;
    other.active_ = false;
}

auto DguiFrame::operator=(DguiFrame&& other) noexcept -> DguiFrame& {
    if (this == &other) {
        return *this;
    }
    if (active_) {
        TerminateDguiContractViolation();
    }
    runtime_ = other.runtime_;
    context_ = other.context_;
    hostToken_ = other.hostToken_;
    windowScopes_ = std::move(other.windowScopes_);
    nextScopeId_ = other.nextScopeId_;
    active_ = other.active_;
    other.runtime_ = nullptr;
    other.context_ = DguiContext{};
    other.hostToken_ = ui_runtime::UiHostFrameToken{};
    other.nextScopeId_ = 1;
    other.active_ = false;
    return *this;
}

auto DguiFrame::End() -> Result<ui_runtime::UiSemanticFrameToken> {
    if (!active_ || runtime_ == nullptr || !hostToken_.IsValid()) {
        return Result<ui_runtime::UiSemanticFrameToken>::Err(
            ErrorCode::InvalidState, "DguiFrame::End called without an active frame",
            duct::ErrorSubsystem::Editor);
    }
    if (!windowScopes_.empty()) {
        return Result<ui_runtime::UiSemanticFrameToken>::Err(
            ErrorCode::InvalidData, "DguiFrame::End called with open window scopes",
            duct::ErrorSubsystem::Editor);
    }
    if (runtime_->HasSemanticScopes(hostToken_.Serial())) {
        return Result<ui_runtime::UiSemanticFrameToken>::Err(
            ErrorCode::InvalidData, "DguiFrame::End called with open semantic scopes",
            duct::ErrorSubsystem::Editor);
    }
    auto completed = runtime_->CompleteFrame(hostToken_.Serial());
    if (completed.IsErr()) {
        return Result<ui_runtime::UiSemanticFrameToken>::Err(std::move(completed).TakeError());
    }

    const std::uint64_t serial = hostToken_.Serial();
    active_ = false;
    runtime_ = nullptr;
    hostToken_ = ui_runtime::UiHostFrameToken{};
    return Result<ui_runtime::UiSemanticFrameToken>::Ok(ui_runtime::UiSemanticFrameToken{serial});
}

auto DguiFrame::Abort() -> Result<void> {
    if (!active_ || runtime_ == nullptr || !hostToken_.IsValid()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "DguiFrame::Abort called without an active frame",
                                 duct::ErrorSubsystem::Editor);
    }
    if (ImGui::GetCurrentContext() == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DguiFrame::Abort requires a live native context",
                                 duct::ErrorSubsystem::Editor);
    }
    auto semanticAborted = runtime_->AbortSemanticScopes(hostToken_.Serial());
    if (semanticAborted.IsErr()) {
        return semanticAborted;
    }
    while (!windowScopes_.empty()) {
        const WindowScopeRecord record = windowScopes_.back();
        NativeEndWindow(record.kind, record.nativeEndRequired, record.nativeStyleToken);
        windowScopes_.pop_back();
    }
    auto aborted = runtime_->AbortFrame(hostToken_.Serial());
    if (aborted.IsErr()) {
        return aborted;
    }
    active_ = false;
    runtime_ = nullptr;
    hostToken_ = ui_runtime::UiHostFrameToken{};
    return Result<void>::Ok();
}

auto DguiFrame::RegisterWindowScope(std::uint8_t kind, bool nativeEndRequired,
                                    std::uint8_t nativeStyleToken) -> std::uint64_t {
    const std::uint64_t id = nextScopeId_++;
    windowScopes_.push_back(WindowScopeRecord{.id = id,
                                              .kind = kind,
                                              .nativeEndRequired = nativeEndRequired,
                                              .nativeStyleToken = nativeStyleToken});
    return id;
}

auto DguiFrame::CloseWindowScope(std::uint64_t id, std::uint8_t kind, bool nativeEndRequired,
                                 std::uint8_t nativeStyleToken) -> Result<void> {
    if (!active_ || windowScopes_.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData, "DGUI window scope stack is empty",
                                 duct::ErrorSubsystem::Editor);
    }
    const WindowScopeRecord record = windowScopes_.back();
    if (record.id != id || record.kind != kind || record.nativeEndRequired != nativeEndRequired ||
        record.nativeStyleToken != nativeStyleToken) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DGUI window scopes must close in reverse order",
                                 duct::ErrorSubsystem::Editor);
    }
    NativeEndWindow(kind, nativeEndRequired, nativeStyleToken);
    windowScopes_.pop_back();
    return Result<void>::Ok();
}

DguiWindowScope::~DguiWindowScope() {
    if (!active_) {
        return;
    }
    auto result = End();
    if (result.IsErr()) {
        TerminateDguiContractViolation();
    }
}

DguiWindowScope::DguiWindowScope(DguiWindowScope&& other) noexcept
    : frame_(other.frame_), kind_(other.kind_), active_(other.active_), visible_(other.visible_),
      nativeEndRequired_(other.nativeEndRequired_), nativeStyleToken_(other.nativeStyleToken_),
      scopeId_(other.scopeId_) {
    other.frame_ = nullptr;
    other.kind_ = DguiWindowKind::Normal;
    other.active_ = false;
    other.visible_ = false;
    other.nativeEndRequired_ = false;
    other.nativeStyleToken_ = 0;
    other.scopeId_ = 0;
}

auto DguiWindowScope::operator=(DguiWindowScope&& other) noexcept -> DguiWindowScope& {
    if (this == &other) {
        return *this;
    }
    if (active_) {
        auto result = End();
        if (result.IsErr()) {
            TerminateDguiContractViolation();
        }
    }
    frame_ = other.frame_;
    kind_ = other.kind_;
    active_ = other.active_;
    visible_ = other.visible_;
    nativeEndRequired_ = other.nativeEndRequired_;
    nativeStyleToken_ = other.nativeStyleToken_;
    scopeId_ = other.scopeId_;
    other.frame_ = nullptr;
    other.kind_ = DguiWindowKind::Normal;
    other.active_ = false;
    other.visible_ = false;
    other.nativeEndRequired_ = false;
    other.nativeStyleToken_ = 0;
    other.scopeId_ = 0;
    return *this;
}

auto DguiWindowScope::BeginPointerPreview(DguiFrame& frame, std::string_view stableId,
                                          DguiRect rect) -> Result<DguiWindowScope> {
    if (!frame.IsActive() || stableId.empty() || !IsFiniteNonEmptyRect(rect)) {
        return Result<DguiWindowScope>::Err(
            ErrorCode::InvalidData,
            "Pointer preview requires an active frame, stable identity, and finite positive bounds",
            ErrorSubsystem::Editor);
    }

    ImGuiWindowClass windowClass{};
    windowClass.ParentViewportId = ImGui::GetMainViewport()->ID;
    windowClass.ViewportFlagsOverrideSet =
        ImGuiViewportFlags_NoAutoMerge | ImGuiViewportFlags_NoDecoration |
        ImGuiViewportFlags_NoTaskBarIcon | ImGuiViewportFlags_NoInputs |
        ImGuiViewportFlags_NoFocusOnAppearing | ImGuiViewportFlags_NoFocusOnClick |
        ImGuiViewportFlags_TopMost;
    ImGui::SetNextWindowClass(&windowClass);
    ImGui::SetNextWindowPos(ImVec2{rect.min.x, rect.min.y});
    ImGui::SetNextWindowSize(ImVec2{rect.Width(), rect.Height()});

    constexpr ImGuiWindowFlags kFlags =
        ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
        ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoDocking |
        ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoFocusOnAppearing |
        ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse;
    const auto style = detail::PushNativePointerPreviewStyle();
    const std::string label = "Pointer Preview###" + std::string(stableId);
    DguiWindowScope scope;
    scope.frame_ = &frame;
    scope.active_ = true;
    scope.visible_ = ImGui::Begin(label.c_str(), nullptr, kFlags);
    scope.nativeEndRequired_ = true;
    scope.nativeStyleToken_ = style;
    scope.scopeId_ = frame.RegisterWindowScope(static_cast<std::uint8_t>(scope.kind_), true, style);
    return Result<DguiWindowScope>::Ok(std::move(scope));
}

auto DguiWindowScope::Begin(DguiFrame& frame, const DguiWindowDesc& desc)
    -> Result<DguiWindowScope> {
    if (!frame.IsActive()) {
        return Result<DguiWindowScope>::Err(ErrorCode::InvalidData,
                                            "DguiWindowScope requires an active DguiFrame",
                                            duct::ErrorSubsystem::Editor);
    }
    auto valid = ValidateWindowDesc(desc);
    if (valid.IsErr()) {
        return Result<DguiWindowScope>::Err(std::move(valid).TakeError());
    }

    std::string label = std::string(desc.title) + "###" + desc.stableId;
    ImGuiWindowFlags flags = ImGuiWindowFlags_None;
    if (desc.noSavedState)
        flags |= ImGuiWindowFlags_NoSavedSettings;
    if (desc.noBackground)
        flags |= ImGuiWindowFlags_NoBackground;
    if (desc.noTitleBar)
        flags |= ImGuiWindowFlags_NoTitleBar;
    if (desc.noCollapse)
        flags |= ImGuiWindowFlags_NoCollapse;
    if (desc.noResize)
        flags |= ImGuiWindowFlags_NoResize;
    if (desc.noMove)
        flags |= ImGuiWindowFlags_NoMove;
    if (desc.noBringToFront)
        flags |= ImGuiWindowFlags_NoBringToFrontOnFocus;
    if (desc.noNavigation)
        flags |= ImGuiWindowFlags_NoNav;
    if (desc.noScrollbar)
        flags |= ImGuiWindowFlags_NoScrollbar;
    if (desc.noScrollWithMouse)
        flags |= ImGuiWindowFlags_NoScrollWithMouse;
    if (desc.autoResize)
        flags |= ImGuiWindowFlags_AlwaysAutoResize;
    if (desc.menuBar)
        flags |= ImGuiWindowFlags_MenuBar;

    if (desc.placement == DguiWindowPlacement::MainWorkArea ||
        desc.placement == DguiWindowPlacement::MainViewportOverlay) {
        const ImGuiViewport* viewport = ImGui::GetMainViewport();
        if (viewport == nullptr) {
            return Result<DguiWindowScope>::Err(
                ErrorCode::InvalidData, "DguiWindowScope placement requires the main viewport",
                duct::ErrorSubsystem::Editor);
        }
        if (desc.placement == DguiWindowPlacement::MainWorkArea) {
            if (!std::isfinite(desc.topInset) || desc.topInset < 0.0F ||
                desc.topInset > viewport->WorkSize.y) {
                return Result<DguiWindowScope>::Err(
                    ErrorCode::InvalidData,
                    "DguiWindowScope topInset must be finite and fit the main work area",
                    duct::ErrorSubsystem::Editor);
            }
            ImGui::SetNextWindowPos(
                ImVec2{viewport->WorkPos.x, viewport->WorkPos.y + desc.topInset});
            ImGui::SetNextWindowSize(
                ImVec2{viewport->WorkSize.x, std::max(0.0F, viewport->WorkSize.y - desc.topInset)});
        } else {
            if (!std::isfinite(desc.overlayHeight) || desc.overlayHeight <= 0.0F ||
                desc.overlayHeight > viewport->Size.y) {
                return Result<DguiWindowScope>::Err(
                    ErrorCode::InvalidData,
                    "DguiWindowScope overlay height must be finite and fit the main viewport",
                    duct::ErrorSubsystem::Editor);
            }
            ImGui::SetNextWindowPos(viewport->Pos);
            ImGui::SetNextWindowSize(ImVec2{viewport->Size.x, desc.overlayHeight});
        }
    }

    const std::uint8_t nativeStyleToken =
        detail::PushNativeWindowStyle(desc.noWindowPadding, desc.noWindowBorder);

    DguiWindowScope scope;
    scope.frame_ = &frame;
    scope.kind_ = desc.kind;
    scope.active_ = true;
    if (desc.kind == DguiWindowKind::Modal) {
        scope.visible_ = ImGui::BeginPopupModal(label.c_str(), desc.open, flags);
        scope.nativeEndRequired_ = scope.visible_;
    } else if (desc.kind == DguiWindowKind::Child) {
        scope.visible_ = ImGui::BeginChild(label.c_str());
        scope.nativeEndRequired_ = true;
    } else {
        scope.visible_ = ImGui::Begin(label.c_str(), desc.open, flags);
        scope.nativeEndRequired_ = true;
    }
    scope.nativeStyleToken_ = nativeStyleToken;
    scope.scopeId_ = frame.RegisterWindowScope(static_cast<std::uint8_t>(scope.kind_),
                                               scope.nativeEndRequired_, scope.nativeStyleToken_);
    return Result<DguiWindowScope>::Ok(std::move(scope));
}

auto DguiWindowScope::End() -> Result<void> {
    if (!active_ || frame_ == nullptr || !frame_->IsActive()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DguiWindowScope::End called without an active scope",
                                 duct::ErrorSubsystem::Editor);
    }
    if (ImGui::GetCurrentContext() == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DguiWindowScope::End requires a live native context",
                                 duct::ErrorSubsystem::Editor);
    }
    auto closed = frame_->CloseWindowScope(scopeId_, static_cast<std::uint8_t>(kind_),
                                           nativeEndRequired_, nativeStyleToken_);
    if (closed.IsErr()) {
        return closed;
    }
    active_ = false;
    visible_ = false;
    kind_ = DguiWindowKind::Normal;
    nativeEndRequired_ = false;
    nativeStyleToken_ = 0;
    frame_ = nullptr;
    scopeId_ = 0;
    return Result<void>::Ok();
}

auto HashStableId(std::string_view stableId) noexcept -> std::uint64_t {
    std::uint64_t hash = 1469598103934665603ULL;
    for (const unsigned char value : stableId) {
        hash ^= value;
        hash *= 1099511628211ULL;
    }
    return hash == 0 ? 1 : hash;
}

} // namespace duct::dgui
