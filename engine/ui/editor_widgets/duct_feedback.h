#pragma once

#include "engine/ui/dgui/dgui_context.h"
#include "engine/ui/dgui/dgui_id.h"

#include "engine/core/error/result.h"
#include "engine/ui/editor_widgets/duct_widget_action.h"
#include "engine/ui/ui_theme/ui_theme_tokens.h"

#include <cstdint>
#include <span>

namespace duct::editor_widgets {

enum class DuctFeedbackKind {
    Info,
    Warning,
    Error,
    Success,
};

struct DuctFeedbackBannerDesc {
    dgui::DguiId id{};
    DuctFeedbackKind kind = DuctFeedbackKind::Info;
    const char* message = nullptr;
    // Optional short badge text; defaults to the severity name instead of duplicating message.
    const char* severityLabel = nullptr;
    const DuctWidgetActionDesc* action = nullptr;
    // Total grouped width, including the message row, severity badge, and optional action rail.
    float width = 0.0F;
};

struct DuctFeedbackBannerResult {
    DuctWidgetActionId clickedActionId{};
};

[[nodiscard]] auto DuctFeedbackBanner(const dgui::DguiContext& context,
                                      const DuctFeedbackBannerDesc& desc)
    -> Result<DuctFeedbackBannerResult>;

struct DuctToastDesc {
    dgui::DguiId id{};
    DuctFeedbackKind kind = DuctFeedbackKind::Info;
    const char* message = nullptr;
};

struct DuctToastStackDesc {
    std::span<const DuctToastDesc> toasts{};
    float width = 0.0F;
};

[[nodiscard]] auto DuctToastStack(const dgui::DguiContext& context, const DuctToastStackDesc& desc)
    -> Result<void>;

enum class DuctModalSurfaceActionSlot : std::uint8_t {
    None,
    Primary,
    Secondary,
    Tertiary,
};

struct DuctModalSurfaceDesc {
    dgui::DguiId id{};
    const char* title = nullptr;
    const char* message = nullptr;
    const DuctWidgetActionDesc* primaryAction = nullptr;
    const DuctWidgetActionDesc* secondaryAction = nullptr;
    const DuctWidgetActionDesc* tertiaryAction = nullptr;
    DuctModalSurfaceActionSlot defaultFocusedAction = DuctModalSurfaceActionSlot::Primary;
    DuctModalSurfaceActionSlot confirmAction = DuctModalSurfaceActionSlot::Primary;
    DuctModalSurfaceActionSlot cancelAction = DuctModalSurfaceActionSlot::Tertiary;
    std::uint32_t activeModalDepth = 1;
    bool danger = false;
    float width = 0.0F;
};

struct DuctModalSurfaceResult {
    DuctWidgetActionId clickedActionId{};
    DuctWidgetActionId defaultFocusedActionId{};
    DuctWidgetActionId confirmActionId{};
    DuctWidgetActionId cancelActionId{};
};

[[nodiscard]] auto DuctModalSurface(const dgui::DguiContext& context,
                                    const DuctModalSurfaceDesc& desc)
    -> Result<DuctModalSurfaceResult>;

} // namespace duct::editor_widgets
