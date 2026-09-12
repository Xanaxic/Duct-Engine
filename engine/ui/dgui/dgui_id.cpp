#include "engine/ui/dgui/dgui_id.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/ui/dgui/internal/dgui_context_internal.h"
#include "engine/ui/dgui/internal/dgui_native_window.h"

#include <imgui.h>

#include <string>
#include <utility>

namespace duct::dgui {

namespace {

[[nodiscard]] auto ValidateContext(const Context& context) -> Result<void> {
    if (!context.IsActive() || ImGui::GetCurrentContext() == nullptr ||
        !detail::HasActiveNativeWindow()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "IdScope requires an active DGUI window",
                                 duct::ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

} // namespace

IdScope::~IdScope() {
    if (!active_) {
        return;
    }
    if (context_ == nullptr || !context_->IsActive()) {
        context_ = nullptr;
        scopeId_ = 0;
        active_ = false;
        return;
    }
    const Context* context = context_;
    auto ended = End();
    if (ended.IsErr()) {
        detail::ContextAccess::RecordScopeCleanupFailure(*context, std::move(ended));
    }
}

IdScope::IdScope(IdScope&& other) noexcept
    : context_(other.context_), scopeId_(other.scopeId_), active_(other.active_) {
    other.context_ = nullptr;
    other.scopeId_ = 0;
    other.active_ = false;
}

auto IdScope::operator=(IdScope&& other) noexcept -> IdScope& {
    if (this == &other) {
        return *this;
    }
    if (active_) {
        if (context_ == nullptr || !context_->IsActive()) {
            context_ = nullptr;
            scopeId_ = 0;
            active_ = false;
        } else {
            const Context* context = context_;
            auto ended = End();
            if (ended.IsErr()) {
                detail::ContextAccess::RecordScopeCleanupFailure(*context, std::move(ended));
            }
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

auto IdScope::Begin(const Context& context, Id id) -> Result<IdScope> {
    if (!id.IsValid()) {
        return Result<IdScope>::Err(ErrorCode::InvalidData,
                                        "IdScope requires a non-empty Id",
                                        duct::ErrorSubsystem::Editor);
    }
    DUCT_TRY(ValidateContext(context));
    auto scopeId = context.RegisterSemanticScope(SemanticScopeKind::Id, true);
    if (scopeId.IsErr()) {
        return Result<IdScope>::Err(std::move(scopeId).TakeError());
    }

    ImGui::PushID(id.value.data(), id.value.data() + id.value.size());
    IdScope scope;
    scope.context_ = &context;
    scope.scopeId_ = scopeId.Unwrap();
    scope.active_ = true;
    return Result<IdScope>::Ok(std::move(scope));
}

auto IdScope::End() -> Result<void> {
    if (!active_ || context_ == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "IdScope::End called without an active scope",
                                 duct::ErrorSubsystem::Editor);
    }
    auto valid = ValidateContext(*context_);
    if (valid.IsErr()) {
        return valid;
    }
    auto closed = context_->CloseSemanticScope(scopeId_, SemanticScopeKind::Id, true);
    if (closed.IsErr()) {
        return closed;
    }
    context_ = nullptr;
    scopeId_ = 0;
    active_ = false;
    return Result<void>::Ok();
}

} // namespace duct::dgui
