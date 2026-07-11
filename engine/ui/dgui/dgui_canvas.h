#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_context.h"
#include "engine/ui/ui_runtime/ui_resource_handles.h"
#include "engine/ui/ui_theme/ui_theme_tokens.h"

#include <cstddef>
#include <cstdint>
#include <string_view>

namespace duct::dgui {

class DguiFrame;

using DguiColor = std::uint32_t;

struct DguiUvRect {
    float u0 = 0.0F;
    float v0 = 0.0F;
    float u1 = 1.0F;
    float v1 = 1.0F;
};

struct DguiHitTargetDesc {
    std::string_view stableId{};
    DguiRect rect{};
    bool disabled = false;
};

struct DguiHitTargetResult {
    bool pressed = false;
    bool hovered = false;
    bool active = false;
};

enum class DguiCanvasStylePreset : std::uint8_t {
    TransparentInput,
    Popup,
    ModalPopup,
    ChildList,
};

/// DGUI's bounded canvas adapter for bespoke product surfaces.
///
/// The adapter deliberately exposes Duct-owned geometry, colors, font
/// bindings, texture handles and interaction results only. Native draw-list,
/// popup, child-window and style calls are implemented in dgui_canvas.cpp.
/// Product/app code must never include the native UI header to draw a custom
/// surface.
class DguiCanvas final {
  public:
    DguiCanvas() = default;
    ~DguiCanvas() = default;

    DguiCanvas(const DguiCanvas&) = delete;
    auto operator=(const DguiCanvas&) -> DguiCanvas& = delete;
    DguiCanvas(DguiCanvas&&) noexcept = default;
    auto operator=(DguiCanvas&&) noexcept -> DguiCanvas& = default;

    [[nodiscard]] static auto Create(DguiFrame& frame) -> Result<DguiCanvas>;

    [[nodiscard]] auto HostFrameSerial() const noexcept -> std::uint64_t {
        return hostFrameSerial_;
    }

    [[nodiscard]] auto MeasureText(const ui_theme::UiFontBinding& font,
                                   std::string_view text) const -> DguiVec2;
    [[nodiscard]] auto FramebufferScale() const noexcept -> float;
    [[nodiscard]] auto CursorScreenPosition() const noexcept -> DguiVec2;
    [[nodiscard]] auto ContentRegionAvailable() const noexcept -> DguiVec2;
    [[nodiscard]] auto WindowPosition() const noexcept -> DguiVec2;
    [[nodiscard]] auto WindowSize() const noexcept -> DguiVec2;
    [[nodiscard]] auto ItemSpacingX() const noexcept -> float;

    [[nodiscard]] auto HitTarget(const DguiHitTargetDesc& desc) -> Result<DguiHitTargetResult>;

    void AddRectFilled(DguiVec2 min, DguiVec2 max, DguiColor color, float rounding = 0.0F);
    void AddRect(DguiVec2 min, DguiVec2 max, DguiColor color, float rounding = 0.0F,
                 float thickness = 1.0F);
    void AddLine(DguiVec2 start, DguiVec2 end, DguiColor color, float thickness = 1.0F);
    void AddCircleFilled(DguiVec2 center, float radius, DguiColor color);
    void AddText(const ui_theme::UiFontBinding& font, DguiVec2 position, DguiColor color,
                 std::string_view text);
    void AddTextClipped(const ui_theme::UiFontBinding& font, DguiVec2 position, DguiColor color,
                        std::string_view text, DguiVec2 clipMin, DguiVec2 clipMax);
    void AddImage(ui_runtime::UiTextureHandle texture, DguiVec2 min, DguiVec2 max,
                  DguiUvRect uv, DguiColor tint);
    void AddImageQuad(ui_runtime::UiTextureHandle texture, DguiVec2 p0, DguiVec2 p1,
                      DguiVec2 p2, DguiVec2 p3, DguiUvRect uv, DguiColor tint);
    void PushClipRect(DguiVec2 min, DguiVec2 max, bool intersect);
    void PopClipRect();

    void SetCursorScreenPosition(DguiVec2 position);
    void SetNextItemWidth(float width);
    void SetNextWindowPosition(DguiVec2 position);
    void SetNextWindowSize(DguiVec2 size);
    void Spacing();
    void PushId(std::string_view id);
    void PushId(int id);
    void PopId();

    [[nodiscard]] auto InvisibleButton(std::string_view id, DguiVec2 size) -> bool;
    [[nodiscard]] auto Button(std::string_view label, DguiVec2 size) -> bool;
    [[nodiscard]] auto IsItemHovered() const noexcept -> bool;
    [[nodiscard]] auto IsItemActive() const noexcept -> bool;
    [[nodiscard]] auto IsItemEdited() const noexcept -> bool;
    [[nodiscard]] auto IsKeyPressedEscape() const noexcept -> bool;

    [[nodiscard]] auto InputText(std::string_view id, char* buffer, std::size_t bufferSize) -> bool;
    [[nodiscard]] auto InputTextWithHint(std::string_view id, std::string_view hint, char* buffer,
                                         std::size_t bufferSize) -> bool;
    [[nodiscard]] auto InputTextMultiline(std::string_view id, char* buffer,
                                           std::size_t bufferSize, DguiVec2 size) -> bool;
    [[nodiscard]] auto Selectable(std::string_view label, bool selected) -> bool;

    void OpenPopup(std::string_view id);
    void CloseCurrentPopup();
    [[nodiscard]] auto IsPopupOpen(std::string_view id) const noexcept -> bool;
    [[nodiscard]] auto BeginPopup(std::string_view id) -> bool;
    [[nodiscard]] auto BeginPopupModal(std::string_view id, bool noCollapse, bool autoResize)
        -> bool;
    void EndPopup();
    [[nodiscard]] auto BeginChild(std::string_view id, DguiVec2 size, bool border,
                                  bool noScrollbar = false) -> bool;
    void EndChild();
    void Dummy(DguiVec2 size);

    void PushStylePreset(DguiCanvasStylePreset preset, DguiVec2 padding = {},
                         DguiColor firstColor = 0, DguiColor secondColor = 0,
                         DguiColor thirdColor = 0, DguiColor fourthColor = 0);
    void PopStylePreset(DguiCanvasStylePreset preset);

  private:
    DguiFrame* frame_ = nullptr;
    std::uint64_t hostFrameSerial_ = 0;
};

[[nodiscard]] auto MeasureText(const ui_theme::UiFontBinding& font, std::string_view text)
    -> Result<DguiVec2>;

} // namespace duct::dgui
