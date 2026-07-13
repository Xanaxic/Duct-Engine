#include "engine/ui/dgui/dgui_virtual_list.h"

#include "engine/core/error/error_code.h"
#include "engine/ui/dgui/internal/dgui_native_window.h"

#include <imgui.h>

#include <cmath>
#include <string>

namespace duct::dgui {

struct DguiVirtualList::Impl {
    ImGuiListClipper clipper{};
    bool active = false;
};

namespace {

[[nodiscard]] auto ValidateImpl(const void* impl, const char* owner) -> Result<void> {
    if (impl == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string(owner) + " called on a moved-from list",
                                 duct::ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

} // namespace

DguiVirtualList::DguiVirtualList() : impl_(std::make_unique<Impl>()) {}

DguiVirtualList::~DguiVirtualList() = default;

DguiVirtualList::DguiVirtualList(DguiVirtualList&&) noexcept = default;

auto DguiVirtualList::operator=(DguiVirtualList&&) noexcept -> DguiVirtualList& = default;

auto DguiVirtualList::Begin(const DguiVirtualListDesc& desc) -> Result<void> {
    auto validImpl = ValidateImpl(impl_.get(), "DguiVirtualList::Begin");
    if (validImpl.IsErr()) {
        return validImpl;
    }
    if (impl_->active) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DguiVirtualList::Begin called while already active",
                                 duct::ErrorSubsystem::Editor);
    }
    if (desc.itemCount < 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DguiVirtualList item count must be non-negative",
                                 duct::ErrorSubsystem::Editor);
    }
    if (!std::isfinite(desc.itemHeight) || desc.itemHeight <= 0.0F) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DguiVirtualList item height must be finite and positive",
                                 duct::ErrorSubsystem::Editor);
    }
    if (ImGui::GetCurrentContext() == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DguiVirtualList requires a live ImGui context",
                                 duct::ErrorSubsystem::Editor);
    }
    if (!detail::HasActiveNativeWindow()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DguiVirtualList requires an active ImGui window",
                                 duct::ErrorSubsystem::Editor);
    }

    impl_->clipper.Begin(desc.itemCount, desc.itemHeight);
    impl_->active = true;
    return Result<void>::Ok();
}

auto DguiVirtualList::Step() -> Result<DguiVirtualListStep> {
    auto validImpl = ValidateImpl(impl_.get(), "DguiVirtualList::Step");
    if (validImpl.IsErr()) {
        return Result<DguiVirtualListStep>::Err(std::move(validImpl).TakeError());
    }
    if (!impl_->active) {
        return Result<DguiVirtualListStep>::Err(ErrorCode::InvalidData,
                                                "DguiVirtualList::Step called before Begin",
                                                duct::ErrorSubsystem::Editor);
    }

    const bool visible = impl_->clipper.Step();
    return Result<DguiVirtualListStep>::Ok(DguiVirtualListStep{
        .visible = visible,
        .range =
            DguiVirtualListRange{
                .start = impl_->clipper.DisplayStart,
                .end = impl_->clipper.DisplayEnd,
            },
    });
}

auto DguiVirtualList::End() -> Result<void> {
    auto validImpl = ValidateImpl(impl_.get(), "DguiVirtualList::End");
    if (validImpl.IsErr()) {
        return validImpl;
    }
    if (!impl_->active) {
        return Result<void>::Err(ErrorCode::InvalidData, "DguiVirtualList::End called before Begin",
                                 duct::ErrorSubsystem::Editor);
    }

    impl_->clipper.End();
    impl_->active = false;
    return Result<void>::Ok();
}

auto DguiVirtualList::IsActive() const noexcept -> bool {
    return impl_ != nullptr && impl_->active;
}

} // namespace duct::dgui
