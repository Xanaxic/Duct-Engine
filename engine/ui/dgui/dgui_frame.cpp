#include "engine/ui/dgui/dgui_frame.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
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
#include <optional>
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

[[nodiscard]] auto ValidateWindowDesc(const WindowDesc& desc) -> Result<void> {
    if (desc.stableId == nullptr || desc.stableId[0] == '\0') {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "WindowScope requires a non-empty stableId",
                                 duct::ErrorSubsystem::Editor);
    }
    if (desc.title == nullptr || desc.title[0] == '\0') {
        return Result<void>::Err(ErrorCode::InvalidData, "WindowScope requires a non-empty title",
                                 duct::ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

[[noreturn]] void TerminateContractViolation() noexcept {
    std::terminate();
}

void NativeEndWindow(std::uint8_t kind, bool nativeEndRequired, std::uint8_t nativeStyleToken) {
    if (nativeEndRequired) {
        switch (static_cast<WindowKind>(kind)) {
        case WindowKind::Normal:
            ImGui::End();
            break;
        case WindowKind::Modal:
            ImGui::EndPopup();
            break;
        case WindowKind::Child:
            ImGui::EndChild();
            break;
        }
    }
    detail::PopNativeStyle(nativeStyleToken);
}

void NativeEndSemanticScope(SemanticScopeKind kind, bool nativeEndRequired, std::uint8_t variant,
                            void* nativeTarget) {
    if (!nativeEndRequired) {
        return;
    }
    switch (kind) {
    case SemanticScopeKind::Group:
        ImGui::EndGroup();
        break;
    case SemanticScopeKind::Style:
        detail::PopNativeStyle(variant);
        break;
    case SemanticScopeKind::Popup:
        ImGui::EndPopup();
        break;
    case SemanticScopeKind::ModalPopup:
        ImGui::EndPopup();
        detail::PopNativeStyle(variant);
        break;
    case SemanticScopeKind::Child:
        ImGui::EndChild();
        break;
    case SemanticScopeKind::MenuBar:
        ImGui::EndMenuBar();
        break;
    case SemanticScopeKind::Menu:
        ImGui::EndMenu();
        break;
    case SemanticScopeKind::TreeNode:
        ImGui::TreePop();
        break;
    case SemanticScopeKind::Clip: {
        auto* drawList = static_cast<ImDrawList*>(nativeTarget);
        if (drawList != nullptr) {
            drawList->PopClipRect();
        }
        break;
    }
    case SemanticScopeKind::Disabled:
        ImGui::EndDisabled();
        break;
    case SemanticScopeKind::Id:
        ImGui::PopID();
        break;
    case SemanticScopeKind::DockHost:
    case SemanticScopeKind::DockPane:
    case SemanticScopeKind::AuxiliaryHostWindow:
        // Their owning runtimes close the corresponding native scopes.
        break;
    }
}

} // namespace

auto Runtime::BeginFrame(ui_runtime::HostFrameToken hostToken, const ui_runtime::UiDrawContext& ui)
    -> Result<Frame> {
    if (!hostToken.IsValid()) {
        return Result<Frame>::Err(ErrorCode::InvalidData,
                                  "Runtime::BeginFrame requires a valid host token",
                                  duct::ErrorSubsystem::Editor);
    }
    if (activeSerial_ != 0) {
        return Result<Frame>::Err(ErrorCode::InvalidState,
                                  "Runtime::BeginFrame called while a frame is active",
                                  duct::ErrorSubsystem::Editor);
    }
    if (ImGui::GetCurrentContext() == nullptr) {
        return Result<Frame>::Err(ErrorCode::InvalidData,
                                  "Runtime::BeginFrame requires a native context",
                                  duct::ErrorSubsystem::Editor);
    }
    if (generation_ == 0) {
        auto generation = AllocateRuntimeGeneration();
        if (generation.IsErr()) {
            return Result<Frame>::Err(std::move(generation).TakeError());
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
    auto context = detail::BuildContext(*this, hostToken, ui);
    if (context.IsErr()) {
        return Result<Frame>::Err(std::move(context).TakeError());
    }

    Frame frame;
    frame.runtime_ = this;
    frame.context_ = context.Unwrap();
    frame.hostToken_ = hostToken;
    frame.active_ = true;
    activeSerial_ = hostToken.Serial();
    inputObservations_.clear();
    return Result<Frame>::Ok(std::move(frame));
}

auto Runtime::IsFrameActive(std::uint64_t serial) const noexcept -> bool {
    return serial != 0 && serial == activeSerial_;
}

void Runtime::Reset() noexcept {
    if (activeSerial_ != 0 || !semanticScopes_.empty()) {
        TerminateContractViolation();
    }
    nextScopeId_ = 1;
    generation_ = 0;
    semanticScopes_.clear();
    activeModalStableId_.clear();
    visibleModalStableId_.clear();
    activeModalNativeId_ = 0;
    observedSemanticTargetId_.clear();
    observedSemanticTarget_.reset();
    deferredScopeCleanupError_.reset();
    inputObservations_.clear();
    numberEdits_.clear();
    dwell_ = {};
}

auto Runtime::CompleteFrame(std::uint64_t serial) -> Result<void> {
    if (!IsFrameActive(serial)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Runtime token does not match the active frame",
                                 duct::ErrorSubsystem::Editor);
    }
    if (!semanticScopes_.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Runtime frame completed with open semantic scopes",
                                 duct::ErrorSubsystem::Editor);
    }
    std::erase_if(numberEdits_,
                  [serial](const auto& entry) { return entry.second.observedFrame != serial; });
    activeSerial_ = 0;
    visibleModalStableId_.clear();
    observedSemanticTargetId_.clear();
    observedSemanticTarget_.reset();
    return Result<void>::Ok();
}

auto Runtime::ObserveSemanticTarget(std::uint64_t serial, std::string_view id) -> Result<void> {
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

auto Runtime::RecordSemanticTarget(std::uint64_t serial, std::string_view id,
                                   SemanticTargetKind kind, Rect logicalRect) -> Result<void> {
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
    observedSemanticTarget_ = SemanticTarget{
        .id = std::string(id),
        .kind = kind,
        .logicalRect = logicalRect,
    };
    return Result<void>::Ok();
}

auto Runtime::ObservedSemanticTarget(std::uint64_t serial) const -> Result<SemanticTarget> {
    if (!IsFrameActive(serial)) {
        return Result<SemanticTarget>::Err(ErrorCode::InvalidState,
                                           "DGUI semantic target query requires the active frame",
                                           duct::ErrorSubsystem::Editor);
    }
    if (observedSemanticTargetId_.empty()) {
        return Result<SemanticTarget>::Err(ErrorCode::InvalidState,
                                           "DGUI frame has no semantic target observation",
                                           duct::ErrorSubsystem::Editor);
    }
    if (!observedSemanticTarget_.has_value()) {
        return Result<SemanticTarget>::Err(
            ErrorCode::InvalidState, "DGUI observed semantic target was not drawn in this frame",
            duct::ErrorSubsystem::Editor);
    }
    return Result<SemanticTarget>::Ok(*observedSemanticTarget_);
}

void Runtime::RecordScopeCleanupFailure(Result<void> failure) noexcept {
    if (failure.IsErr() && !deferredScopeCleanupError_.has_value()) {
        deferredScopeCleanupError_ =
            std::move(failure).TakeError().WithContext("DGUI scope rollback failed");
    }
}

auto Runtime::TakeScopeCleanupFailure() noexcept -> std::optional<Error> {
    std::optional<Error> failure = std::move(deferredScopeCleanupError_);
    deferredScopeCleanupError_.reset();
    return failure;
}

void Runtime::ClearScopeCleanupFailure() noexcept {
    deferredScopeCleanupError_.reset();
}

auto Runtime::AbortFrame(std::uint64_t serial) -> Result<void> {
    inputObservations_.clear();
    numberEdits_.clear();
    dwell_ = {};
    return CompleteFrame(serial);
}

auto Runtime::RegisterSemanticScope(std::uint64_t serial, SemanticScopeKind kind,
                                    bool nativeEndRequired, std::uint8_t variant,
                                    void* nativeTarget, Rect clipRect) -> Result<std::uint64_t> {
    if (!IsFrameActive(serial)) {
        return Result<std::uint64_t>::Err(ErrorCode::InvalidData,
                                          "DGUI semantic scope requires the active frame",
                                          duct::ErrorSubsystem::Editor);
    }
    if (kind == SemanticScopeKind::Clip && nativeEndRequired && nativeTarget == nullptr) {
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
        .clipRect = clipRect,
    });
    return Result<std::uint64_t>::Ok(id);
}

auto Runtime::ClipHitRect(void* nativeTarget, Rect rect) const noexcept -> Rect {
    for (const auto& scope : semanticScopes_) {
        if (scope.kind != SemanticScopeKind::Clip || scope.nativeTarget != nativeTarget) {
            continue;
        }
        rect.min.x = std::max(rect.min.x, scope.clipRect.min.x);
        rect.min.y = std::max(rect.min.y, scope.clipRect.min.y);
        rect.max.x = std::min(rect.max.x, scope.clipRect.max.x);
        rect.max.y = std::min(rect.max.y, scope.clipRect.max.y);
    }
    return rect;
}

auto Runtime::CloseSemanticScope(std::uint64_t serial, std::uint64_t id, SemanticScopeKind kind,
                                 bool nativeEndRequired, std::uint8_t variant) -> Result<void> {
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

auto Runtime::HasSemanticScopes(std::uint64_t serial) const noexcept -> bool {
    return IsFrameActive(serial) && !semanticScopes_.empty();
}

auto Runtime::AbortSemanticScopes(std::uint64_t serial) -> Result<void> {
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

auto Runtime::ValidatePopupOpenRequest(std::uint64_t serial, std::string_view stableId)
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

auto Runtime::RegisterVisibleModal(std::uint64_t serial, std::string_view stableId,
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

auto Runtime::CloseActiveModal(std::uint64_t serial) -> Result<void> {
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

Frame::~Frame() {
    if (active_) {
        TerminateContractViolation();
    }
}

auto Frame::ObserveSemanticTarget(std::string_view id) -> Result<void> {
    if (!active_ || runtime_ == nullptr || !hostToken_.IsValid()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Frame semantic target observation requires an active frame",
                                 duct::ErrorSubsystem::Editor);
    }
    return runtime_->ObserveSemanticTarget(hostToken_.Serial(), id);
}

auto Frame::ObservedSemanticTarget() const -> Result<SemanticTarget> {
    if (!active_ || runtime_ == nullptr || !hostToken_.IsValid()) {
        return Result<SemanticTarget>::Err(ErrorCode::InvalidState,
                                           "Frame semantic target query requires an active frame",
                                           duct::ErrorSubsystem::Editor);
    }
    return runtime_->ObservedSemanticTarget(hostToken_.Serial());
}

auto Frame::DrawMainViewportResizePresentation(const MainViewportResizePresentationDesc& desc)
    -> Result<void> {
    if (!active_ || runtime_ == nullptr || !hostToken_.IsValid()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Frame resize presentation requires an active frame",
                                 duct::ErrorSubsystem::Editor);
    }
    if (!windowScopes_.empty()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Frame resize presentation requires closed window scopes",
                                 duct::ErrorSubsystem::Editor);
    }
    if (desc.label.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Frame resize presentation requires a label",
                                 duct::ErrorSubsystem::Editor);
    }
    if ((desc.backgroundColor & 0xFF000000U) != 0xFF000000U) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Frame resize presentation requires an opaque background color",
                                 duct::ErrorSubsystem::Editor);
    }
    if (ImGui::GetCurrentContext() == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Frame resize presentation requires a native context",
                                 duct::ErrorSubsystem::Editor);
    }
    ImGuiViewport* viewport = ImGui::GetMainViewport();
    if (viewport == nullptr || !std::isfinite(viewport->Pos.x) || !std::isfinite(viewport->Pos.y) ||
        !std::isfinite(viewport->Size.x) || !std::isfinite(viewport->Size.y) ||
        viewport->Size.x <= 0.0F || viewport->Size.y <= 0.0F) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Frame resize presentation requires a finite non-empty viewport",
                                 duct::ErrorSubsystem::Editor);
    }

    const auto* ui = detail::ContextAccess::DrawContext(context_);
    if (ui == nullptr || ui->theme == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Frame resize presentation requires a theme store",
                                 duct::ErrorSubsystem::Editor);
    }
    auto fontBinding = ui_theme::TryFont(*ui->theme, ui_theme::FontRole::ResizePresentation);
    if (fontBinding.IsErr()) {
        return Result<void>::Err(std::move(fontBinding).TakeError());
    }
    auto nativeFont =
        detail::ResolveNativeFont(fontBinding.Unwrap().handle, "Frame resize presentation");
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

auto Frame::RecordSemanticTarget(std::string_view id, SemanticTargetKind kind, Rect logicalRect)
    -> Result<void> {
    if (!active_ || runtime_ == nullptr || !hostToken_.IsValid()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Frame semantic target recording requires an active frame",
                                 duct::ErrorSubsystem::Editor);
    }
    return runtime_->RecordSemanticTarget(hostToken_.Serial(), id, kind, logicalRect);
}

Frame::Frame(Frame&& other) noexcept
    : runtime_(other.runtime_), context_(other.context_), hostToken_(other.hostToken_),
      windowScopes_(std::move(other.windowScopes_)), nextScopeId_(other.nextScopeId_),
      active_(other.active_) {
    other.runtime_ = nullptr;
    other.context_ = dgui::Context{};
    other.hostToken_ = ui_runtime::HostFrameToken{};
    other.nextScopeId_ = 1;
    other.active_ = false;
}

auto Frame::operator=(Frame&& other) noexcept -> Frame& {
    if (this == &other) {
        return *this;
    }
    if (active_) {
        TerminateContractViolation();
    }
    runtime_ = other.runtime_;
    context_ = other.context_;
    hostToken_ = other.hostToken_;
    windowScopes_ = std::move(other.windowScopes_);
    nextScopeId_ = other.nextScopeId_;
    active_ = other.active_;
    other.runtime_ = nullptr;
    other.context_ = dgui::Context{};
    other.hostToken_ = ui_runtime::HostFrameToken{};
    other.nextScopeId_ = 1;
    other.active_ = false;
    return *this;
}

auto Frame::End() -> Result<ui_runtime::SemanticFrameToken> {
    if (!active_ || runtime_ == nullptr || !hostToken_.IsValid()) {
        return Result<ui_runtime::SemanticFrameToken>::Err(
            ErrorCode::InvalidState, "Frame::End called without an active frame",
            duct::ErrorSubsystem::Editor);
    }
    if (!windowScopes_.empty() || runtime_->HasSemanticScopes(hostToken_.Serial())) {
        auto deferredCleanup = runtime_->TakeScopeCleanupFailure();
        if (deferredCleanup.has_value()) {
            return Result<ui_runtime::SemanticFrameToken>::Err(std::move(*deferredCleanup));
        }
        if (!windowScopes_.empty()) {
            return Result<ui_runtime::SemanticFrameToken>::Err(
                ErrorCode::InvalidData, "Frame::End called with open window scopes",
                duct::ErrorSubsystem::Editor);
        }
        return Result<ui_runtime::SemanticFrameToken>::Err(
            ErrorCode::InvalidData, "Frame::End called with open semantic scopes",
            duct::ErrorSubsystem::Editor);
    }
    DUCT_TRY(runtime_->CompleteFrame(hostToken_.Serial()));
    auto deferredCleanup = runtime_->TakeScopeCleanupFailure();

    const std::uint64_t serial = hostToken_.Serial();
    active_ = false;
    runtime_ = nullptr;
    hostToken_ = ui_runtime::HostFrameToken{};
    if (deferredCleanup.has_value()) {
        return Result<ui_runtime::SemanticFrameToken>::Err(std::move(*deferredCleanup));
    }
    return Result<ui_runtime::SemanticFrameToken>::Ok(ui_runtime::SemanticFrameToken{serial});
}

auto Frame::Abort() -> Result<void> {
    if (!active_ || runtime_ == nullptr || !hostToken_.IsValid()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Frame::Abort called without an active frame",
                                 duct::ErrorSubsystem::Editor);
    }
    if (ImGui::GetCurrentContext() == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Frame::Abort requires a live native context",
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
    runtime_->ClearScopeCleanupFailure();
    if (aborted.IsErr()) {
        return aborted;
    }
    active_ = false;
    runtime_ = nullptr;
    hostToken_ = ui_runtime::HostFrameToken{};
    return Result<void>::Ok();
}

auto Frame::RegisterWindowScope(std::uint8_t kind, bool nativeEndRequired,
                                std::uint8_t nativeStyleToken) -> std::uint64_t {
    const std::uint64_t id = nextScopeId_++;
    windowScopes_.push_back(WindowScopeRecord{.id = id,
                                              .kind = kind,
                                              .nativeEndRequired = nativeEndRequired,
                                              .nativeStyleToken = nativeStyleToken});
    return id;
}

auto Frame::CloseWindowScope(std::uint64_t id, std::uint8_t kind, bool nativeEndRequired,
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

WindowScope::~WindowScope() {
    if (!active_) {
        return;
    }
    if (frame_ == nullptr || !frame_->IsActive()) {
        frame_ = nullptr;
        kind_ = WindowKind::Normal;
        active_ = false;
        visible_ = false;
        nativeEndRequired_ = false;
        nativeStyleToken_ = 0;
        scopeId_ = 0;
        return;
    }
    Frame* frame = frame_;
    auto result = End();
    if (result.IsErr()) {
        detail::ContextAccess::RecordScopeCleanupFailure(*frame, std::move(result));
    }
}

WindowScope::WindowScope(WindowScope&& other) noexcept
    : frame_(other.frame_), kind_(other.kind_), active_(other.active_), visible_(other.visible_),
      nativeEndRequired_(other.nativeEndRequired_), nativeStyleToken_(other.nativeStyleToken_),
      scopeId_(other.scopeId_) {
    other.frame_ = nullptr;
    other.kind_ = WindowKind::Normal;
    other.active_ = false;
    other.visible_ = false;
    other.nativeEndRequired_ = false;
    other.nativeStyleToken_ = 0;
    other.scopeId_ = 0;
}

auto WindowScope::operator=(WindowScope&& other) noexcept -> WindowScope& {
    if (this == &other) {
        return *this;
    }
    if (active_) {
        if (frame_ == nullptr || !frame_->IsActive()) {
            frame_ = nullptr;
            kind_ = WindowKind::Normal;
            active_ = false;
            visible_ = false;
            nativeEndRequired_ = false;
            nativeStyleToken_ = 0;
            scopeId_ = 0;
        } else {
            Frame* frame = frame_;
            auto result = End();
            if (result.IsErr()) {
                detail::ContextAccess::RecordScopeCleanupFailure(*frame, std::move(result));
            }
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
    other.kind_ = WindowKind::Normal;
    other.active_ = false;
    other.visible_ = false;
    other.nativeEndRequired_ = false;
    other.nativeStyleToken_ = 0;
    other.scopeId_ = 0;
    return *this;
}

auto WindowScope::BeginPointerPreview(Frame& frame, std::string_view stableId, Rect rect)
    -> Result<WindowScope> {
    if (!frame.IsActive() || stableId.empty() || !IsFiniteNonEmptyRect(rect)) {
        return Result<WindowScope>::Err(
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
    WindowScope scope;
    scope.frame_ = &frame;
    scope.active_ = true;
    scope.visible_ = ImGui::Begin(label.c_str(), nullptr, kFlags);
    scope.nativeEndRequired_ = true;
    scope.nativeStyleToken_ = style;
    scope.scopeId_ = frame.RegisterWindowScope(static_cast<std::uint8_t>(scope.kind_), true, style);
    return Result<WindowScope>::Ok(std::move(scope));
}

auto WindowScope::Begin(Frame& frame, const WindowDesc& desc) -> Result<WindowScope> {
    if (!frame.IsActive()) {
        return Result<WindowScope>::Err(ErrorCode::InvalidData,
                                        "WindowScope requires an active Frame",
                                        duct::ErrorSubsystem::Editor);
    }
    DUCT_TRY(ValidateWindowDesc(desc));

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

    if (desc.placement == WindowPlacement::MainWorkArea ||
        desc.placement == WindowPlacement::MainViewportOverlay) {
        const ImGuiViewport* viewport = ImGui::GetMainViewport();
        if (viewport == nullptr) {
            return Result<WindowScope>::Err(ErrorCode::InvalidData,
                                            "WindowScope placement requires the main viewport",
                                            duct::ErrorSubsystem::Editor);
        }
        if (desc.placement == WindowPlacement::MainWorkArea) {
            if (!std::isfinite(desc.topInset) || desc.topInset < 0.0F ||
                desc.topInset > viewport->WorkSize.y) {
                return Result<WindowScope>::Err(
                    ErrorCode::InvalidData,
                    "WindowScope topInset must be finite and fit the main work area",
                    duct::ErrorSubsystem::Editor);
            }
            ImGui::SetNextWindowPos(
                ImVec2{viewport->WorkPos.x, viewport->WorkPos.y + desc.topInset});
            ImGui::SetNextWindowSize(
                ImVec2{viewport->WorkSize.x, std::max(0.0F, viewport->WorkSize.y - desc.topInset)});
        } else {
            if (!std::isfinite(desc.overlayHeight) || desc.overlayHeight <= 0.0F ||
                desc.overlayHeight > viewport->Size.y) {
                return Result<WindowScope>::Err(
                    ErrorCode::InvalidData,
                    "WindowScope overlay height must be finite and fit the main viewport",
                    duct::ErrorSubsystem::Editor);
            }
            ImGui::SetNextWindowPos(viewport->Pos);
            ImGui::SetNextWindowSize(ImVec2{viewport->Size.x, desc.overlayHeight});
        }
    }

    const std::uint8_t nativeStyleToken =
        detail::PushNativeWindowStyle(desc.noWindowPadding, desc.noWindowBorder);

    WindowScope scope;
    scope.frame_ = &frame;
    scope.kind_ = desc.kind;
    scope.active_ = true;
    if (desc.kind == WindowKind::Modal) {
        scope.visible_ = ImGui::BeginPopupModal(label.c_str(), desc.open, flags);
        scope.nativeEndRequired_ = scope.visible_;
    } else if (desc.kind == WindowKind::Child) {
        scope.visible_ = ImGui::BeginChild(label.c_str());
        scope.nativeEndRequired_ = true;
    } else {
        scope.visible_ = ImGui::Begin(label.c_str(), desc.open, flags);
        scope.nativeEndRequired_ = true;
    }
    scope.nativeStyleToken_ = nativeStyleToken;
    scope.scopeId_ = frame.RegisterWindowScope(static_cast<std::uint8_t>(scope.kind_),
                                               scope.nativeEndRequired_, scope.nativeStyleToken_);
    return Result<WindowScope>::Ok(std::move(scope));
}

auto WindowScope::End() -> Result<void> {
    if (!active_ || frame_ == nullptr || !frame_->IsActive()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "WindowScope::End called without an active scope",
                                 duct::ErrorSubsystem::Editor);
    }
    if (ImGui::GetCurrentContext() == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "WindowScope::End requires a live native context",
                                 duct::ErrorSubsystem::Editor);
    }
    auto closed = frame_->CloseWindowScope(scopeId_, static_cast<std::uint8_t>(kind_),
                                           nativeEndRequired_, nativeStyleToken_);
    if (closed.IsErr()) {
        return closed;
    }
    active_ = false;
    visible_ = false;
    kind_ = WindowKind::Normal;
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
