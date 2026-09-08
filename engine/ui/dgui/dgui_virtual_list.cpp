#include "engine/ui/dgui/dgui_virtual_list.h"

#include "engine/core/error/error_code.h"
#include "engine/ui/dgui/internal/dgui_native_window.h"

#include <imgui.h>

#include <cmath>
#include <string>

namespace duct::dgui {

struct VirtualList::Impl {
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

VirtualList::VirtualList() : impl_(std::make_unique<Impl>()) {}

VirtualList::~VirtualList() = default;

VirtualList::VirtualList(VirtualList&&) noexcept = default;

auto VirtualList::operator=(VirtualList&&) noexcept -> VirtualList& = default;

auto VirtualList::Begin(const VirtualListDesc& desc) -> Result<void> {
    auto validImpl = ValidateImpl(impl_.get(), "VirtualList::Begin");
    if (validImpl.IsErr()) {
        return validImpl;
    }
    if (impl_->active) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "VirtualList::Begin called while already active",
                                 duct::ErrorSubsystem::Editor);
    }
    if (desc.itemCount < 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "VirtualList item count must be non-negative",
                                 duct::ErrorSubsystem::Editor);
    }
    if (!std::isfinite(desc.itemHeight) || desc.itemHeight <= 0.0F) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "VirtualList item height must be finite and positive",
                                 duct::ErrorSubsystem::Editor);
    }
    if (ImGui::GetCurrentContext() == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "VirtualList requires a live ImGui context",
                                 duct::ErrorSubsystem::Editor);
    }
    if (!detail::HasActiveNativeWindow()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "VirtualList requires an active ImGui window",
                                 duct::ErrorSubsystem::Editor);
    }

    impl_->clipper.Begin(desc.itemCount, desc.itemHeight);
    impl_->active = true;
    return Result<void>::Ok();
}

auto VirtualList::Step() -> Result<VirtualListStep> {
    auto validImpl = ValidateImpl(impl_.get(), "VirtualList::Step");
    if (validImpl.IsErr()) {
        return Result<VirtualListStep>::Err(std::move(validImpl).TakeError());
    }
    if (!impl_->active) {
        return Result<VirtualListStep>::Err(ErrorCode::InvalidData,
                                                "VirtualList::Step called before Begin",
                                                duct::ErrorSubsystem::Editor);
    }

    const bool visible = impl_->clipper.Step();
    return Result<VirtualListStep>::Ok(VirtualListStep{
        .visible = visible,
        .range =
            VirtualListRange{
                .start = impl_->clipper.DisplayStart,
                .end = impl_->clipper.DisplayEnd,
            },
    });
}

auto VirtualList::End() -> Result<void> {
    auto validImpl = ValidateImpl(impl_.get(), "VirtualList::End");
    if (validImpl.IsErr()) {
        return validImpl;
    }
    if (!impl_->active) {
        return Result<void>::Err(ErrorCode::InvalidData, "VirtualList::End called before Begin",
                                 duct::ErrorSubsystem::Editor);
    }

    impl_->clipper.End();
    impl_->active = false;
    return Result<void>::Ok();
}

auto VirtualList::IsActive() const noexcept -> bool {
    return impl_ != nullptr && impl_->active;
}

} // namespace duct::dgui
