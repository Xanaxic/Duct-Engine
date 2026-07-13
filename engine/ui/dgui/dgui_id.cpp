#include "engine/ui/dgui/dgui_id.h"

#include "engine/core/error/error_code.h"
#include "engine/ui/dgui/internal/dgui_native_window.h"

#include <imgui.h>

#include <exception>
#include <string>
#include <utility>

namespace duct::dgui {

namespace {

[[nodiscard]] auto ValidateContext(const DguiContext& context) -> Result<void> {
    if (!context.IsActive() || ImGui::GetCurrentContext() == nullptr ||
        !detail::HasActiveNativeWindow()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DguiIdScope requires an active DGUI window",
                                 duct::ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

[[noreturn]] void TerminateScopeViolation() noexcept {
    std::terminate();
}

} // namespace

DguiIdScope::~DguiIdScope() {
    if (!active_) {
        return;
    }
    if (context_ == nullptr || !context_->IsActive()) {
        context_ = nullptr;
        scopeId_ = 0;
        active_ = false;
        return;
    }
    auto ended = End();
    if (ended.IsErr()) {
        TerminateScopeViolation();
    }
}

DguiIdScope::DguiIdScope(DguiIdScope&& other) noexcept
    : context_(other.context_), scopeId_(other.scopeId_), active_(other.active_) {
    other.context_ = nullptr;
    other.scopeId_ = 0;
    other.active_ = false;
}

auto DguiIdScope::operator=(DguiIdScope&& other) noexcept -> DguiIdScope& {
    if (this == &other) {
        return *this;
    }
    if (active_) {
        auto ended = End();
        if (ended.IsErr()) {
            TerminateScopeViolation();
        }
    }
    context_ = other.context_;
    scopeId_ = other.scopeId_;
    active_ = other.active_;
    other.context_ = nullptr;
    other.scopeId_ = 0;
    other.active_ = false;
    return *this;
}

auto DguiIdScope::Begin(const DguiContext& context, DguiId id) -> Result<DguiIdScope> {
    if (!id.IsValid()) {
        return Result<DguiIdScope>::Err(ErrorCode::InvalidData,
                                        "DguiIdScope requires a non-empty DguiId",
                                        duct::ErrorSubsystem::Editor);
    }
    auto valid = ValidateContext(context);
    if (valid.IsErr()) {
        return Result<DguiIdScope>::Err(std::move(valid).TakeError());
    }
    auto scopeId = context.RegisterSemanticScope(DguiSemanticScopeKind::Id, true);
    if (scopeId.IsErr()) {
        return Result<DguiIdScope>::Err(std::move(scopeId).TakeError());
    }

    ImGui::PushID(id.value.data(), id.value.data() + id.value.size());
    DguiIdScope scope;
    scope.context_ = &context;
    scope.scopeId_ = scopeId.Unwrap();
    scope.active_ = true;
    return Result<DguiIdScope>::Ok(std::move(scope));
}

auto DguiIdScope::End() -> Result<void> {
    if (!active_ || context_ == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DguiIdScope::End called without an active scope",
                                 duct::ErrorSubsystem::Editor);
    }
    auto valid = ValidateContext(*context_);
    if (valid.IsErr()) {
        return valid;
    }
    auto closed = context_->CloseSemanticScope(scopeId_, DguiSemanticScopeKind::Id, true);
    if (closed.IsErr()) {
        return closed;
    }
    context_ = nullptr;
    scopeId_ = 0;
    active_ = false;
    return Result<void>::Ok();
}

} // namespace duct::dgui
