#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_context.h"
#include "engine/ui/ui_runtime/ui_draw_context.h"

namespace duct::dgui {

class Frame;
struct InputObservation;
struct Id;

namespace detail {

struct ContextAccess final {
    [[nodiscard]] static auto DrawContext(const Context& context) noexcept
        -> const ui_runtime::UiDrawContext*;
    static void RecordScopeCleanupFailure(const Context& context, Result<void> failure) noexcept;
    static void RecordScopeCleanupFailure(Frame& frame, Result<void> failure) noexcept;
    static void RecordInputObservation(const Context& context, InputObservation observation);
    [[nodiscard]] static auto Dwell(const Context& context, Id id, bool hovered, bool focused,
                                    double seconds) -> Result<bool>;
};

[[nodiscard]] auto BuildContext(Runtime& runtime, ui_runtime::HostFrameToken hostToken,
                                const ui_runtime::UiDrawContext& ui) -> Result<Context>;

} // namespace detail
} // namespace duct::dgui
