#include "labs/ui_lab/windows/dgui_foundation_window.h"

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_draw.h"
#include "engine/ui/dgui/dgui_effects.h"
#include "engine/ui/dgui/dgui_frame_stats.h"
#include "engine/ui/dgui/dgui_visual_budget.h"
#include "engine/ui/dgui/dgui_widgets.h"
#include "engine/ui/imgui_theme/imgui_theme.h"
#include "engine/ui/imgui_theme/imgui_theme_tokens.h"
#include "engine/ui/ui_runtime/ui_texture_policy.h"

#include <imgui.h>

#include <array>
#include <cstdint>
#include <string>

namespace duct::ui_lab {

namespace {

struct SurfaceSample {
    const char* label = nullptr;
    dgui::DguiSurfaceRole role = dgui::DguiSurfaceRole::Panel;
    bool selected = false;
    bool elevated = false;
};

struct StatRow {
    const char* label = nullptr;
    int value = 0;
    int budget = 0;
};

struct TypographySample {
    const char* label = nullptr;
    imgui_theme::EditorFontRole font = imgui_theme::EditorFontRole::Ui;
    dgui::DguiTextRole text = dgui::DguiTextRole::Primary;
};

void ApplyWindowPlacement(const UiLabAppState& state) {
    if (state.resetWindowLayout) {
        ImGui::SetNextWindowPos(ImVec2{320.0F, 16.0F}, ImGuiCond_Always);
        ImGui::SetNextWindowSize(ImVec2{560.0F, 500.0F}, ImGuiCond_Always);
        return;
    }
    ImGui::SetNextWindowSize(ImVec2{560.0F, 500.0F}, ImGuiCond_FirstUseEver);
}

[[nodiscard]] auto TierName(dgui::DguiVisualTier tier) noexcept -> const char* {
    switch (tier) {
    case dgui::DguiVisualTier::Basic:
        return "Basic";
    case dgui::DguiVisualTier::Refined:
        return "Refined";
    case dgui::DguiVisualTier::Product:
        return "Product";
    case dgui::DguiVisualTier::Cinematic:
        return "Cinematic";
    }
    return "Unknown";
}

[[nodiscard]] auto BuildBudget(dgui::DguiVisualTier tier) noexcept -> dgui::DguiVisualBudget {
    dgui::DguiVisualBudget budget = dgui::kDguiFoundationGalleryBudget;
    budget.requestedTier = tier;
    if (tier == dgui::DguiVisualTier::Cinematic) {
        budget.maxOffscreenPasses = 1;
    }
    return budget;
}

[[nodiscard]] auto ToRect(const ImVec2& min, const ImVec2& size) noexcept -> dgui::DguiRect {
    return dgui::DguiRect{
        .min = dgui::DguiVec2{.x = min.x, .y = min.y},
        .max = dgui::DguiVec2{.x = min.x + size.x, .y = min.y + size.y},
    };
}

[[nodiscard]] auto FontForRole(const dgui::DguiContext& ctx, imgui_theme::EditorFontRole role)
    -> ImFont* {
    if (ctx.ui == nullptr || ctx.ui->theme == nullptr || ctx.ui->theme->Current() == nullptr) {
        return nullptr;
    }
    const std::size_t index = static_cast<std::size_t>(role);
    if (index >= imgui_theme::kEditorFontRoleCount) {
        return nullptr;
    }
    return ctx.ui->theme->Current()->fonts[index].font;
}

[[nodiscard]] auto EffectTextureStatus(const dgui::DguiContext& ctx, ui_runtime::UiTextureRole role)
    -> const char* {
    if (ctx.ui == nullptr || ctx.ui->effectTextures == nullptr) {
        return "catalog missing";
    }
    if (!ctx.ui->effectTextures->HasTexture(role)) {
        return "missing";
    }
    if (ctx.ui->texturePolicy == nullptr) {
        return "policy missing";
    }
    auto policy = ctx.ui->texturePolicy->Role(role);
    if (policy.IsErr()) {
        return "policy unavailable";
    }
    return policy.Unwrap().availableSlots > 0 ? "available" : "not available";
}

void CaptureDguiDiagnostic(UiLabAppState& state, const char* label, const Result<void>& result) {
    if (result.IsOk()) {
        return;
    }

    const std::string message = std::string(label) + ": " + std::string(result.GetMessage());
    if (state.diagnostics.dgui.empty()) {
        state.diagnostics.dgui = message;
    }
    ImGui::TextUnformatted(message.c_str());
}

template <typename T>
void CaptureDguiDiagnostic(UiLabAppState& state, const char* label, const Result<T>& result) {
    if (result.IsOk()) {
        return;
    }

    const std::string message = std::string(label) + ": " + std::string(result.GetMessage());
    if (state.diagnostics.dgui.empty()) {
        state.diagnostics.dgui = message;
    }
    ImGui::TextUnformatted(message.c_str());
}

void DrawSurfaceSwatch(UiLabAppState& state, const dgui::DguiContext& ctx,
                       const SurfaceSample& sample) {
    const ImVec2 size{120.0F, 38.0F};
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    ImGui::Dummy(size);
    CaptureDguiDiagnostic(state, sample.label,
                          dgui::DrawSurface(ctx, dgui::DguiSurfaceDesc{
                                                     .rect = ToRect(pos, size),
                                                     .surface = sample.role,
                                                     .stroke = dgui::DguiStrokeRole::Subtle,
                                                     .radius = ctx.style.metrics.radiusSm,
                                                     .selected = sample.selected,
                                                     .elevated = sample.elevated,
                                                 }));
    CaptureDguiDiagnostic(state, sample.label,
                          dgui::DrawTextClipped(ctx, ToRect(pos, size), dgui::DguiTextRole::Primary,
                                                sample.label, dgui::DguiTextAlign::Center));
}

void DrawTypography(UiLabAppState& state, const dgui::DguiContext& ctx) {
    if (!ImGui::CollapsingHeader("Typography", ImGuiTreeNodeFlags_DefaultOpen)) {
        return;
    }

    constexpr std::array<TypographySample, 5> kSamples{{
        TypographySample{.label = "Title",
                         .font = imgui_theme::EditorFontRole::Title,
                         .text = dgui::DguiTextRole::Primary},
        TypographySample{.label = "Heading",
                         .font = imgui_theme::EditorFontRole::Heading,
                         .text = dgui::DguiTextRole::Accent},
        TypographySample{.label = "Ui",
                         .font = imgui_theme::EditorFontRole::Ui,
                         .text = dgui::DguiTextRole::Secondary},
        TypographySample{.label = "Small",
                         .font = imgui_theme::EditorFontRole::Small,
                         .text = dgui::DguiTextRole::Muted},
        TypographySample{.label = "Mono",
                         .font = imgui_theme::EditorFontRole::Mono,
                         .text = dgui::DguiTextRole::Success},
    }};

    for (const TypographySample& sample : kSamples) {
        ImFont* font = FontForRole(ctx, sample.font);
        if (font == nullptr) {
            if (state.diagnostics.dgui.empty()) {
                state.diagnostics.dgui =
                    std::string("Typography font unavailable: ") + sample.label;
            }
            ImGui::Text("Typography font unavailable: %s", sample.label);
            continue;
        }

        ImGui::PushFont(font);
        const ImVec2 pos = ImGui::GetCursorScreenPos();
        const ImVec2 size{ImGui::GetContentRegionAvail().x, ctx.style.metrics.rowHeight};
        ImGui::Dummy(size);
        CaptureDguiDiagnostic(state, sample.label,
                              dgui::DrawTextClipped(ctx, ToRect(pos, size), sample.text,
                                                    sample.label, dgui::DguiTextAlign::Left));
        ImGui::PopFont();
    }
}

void DrawSurfaces(UiLabAppState& state, const dgui::DguiContext& ctx) {
    if (!ImGui::CollapsingHeader("Surfaces", ImGuiTreeNodeFlags_DefaultOpen)) {
        return;
    }

    constexpr std::array<SurfaceSample, 6> kSamples{{
        SurfaceSample{.label = "AppBg", .role = dgui::DguiSurfaceRole::AppBg},
        SurfaceSample{.label = "Panel", .role = dgui::DguiSurfaceRole::Panel},
        SurfaceSample{.label = "Raised", .role = dgui::DguiSurfaceRole::PanelRaised},
        SurfaceSample{.label = "Card", .role = dgui::DguiSurfaceRole::Card},
        SurfaceSample{
            .label = "Selected", .role = dgui::DguiSurfaceRole::CardSelected, .selected = true},
        SurfaceSample{.label = "Overlay", .role = dgui::DguiSurfaceRole::Overlay, .elevated = true},
    }};

    for (std::size_t i = 0; i < kSamples.size(); ++i) {
        DrawSurfaceSwatch(state, ctx, kSamples[i]);
        if ((i % 3U) != 2U) {
            ImGui::SameLine();
        }
    }
}

void DrawControls(UiLabAppState& state, const dgui::DguiContext& ctx) {
    if (!ImGui::CollapsingHeader("Controls", ImGuiTreeNodeFlags_DefaultOpen)) {
        return;
    }

    CaptureDguiDiagnostic(state, "Primary",
                          dgui::Button(ctx, dgui::DguiButtonDesc{
                                                .label = "Primary",
                                                .variant = dgui::DguiButtonVariant::Primary,
                                            }));
    ImGui::SameLine();
    CaptureDguiDiagnostic(state, "Secondary",
                          dgui::Button(ctx, dgui::DguiButtonDesc{
                                                .label = "Secondary",
                                                .variant = dgui::DguiButtonVariant::Secondary,
                                            }));
    ImGui::SameLine();
    CaptureDguiDiagnostic(state, "Danger",
                          dgui::Button(ctx, dgui::DguiButtonDesc{
                                                .label = "Danger",
                                                .variant = dgui::DguiButtonVariant::Danger,
                                            }));
    ImGui::SameLine();
    CaptureDguiDiagnostic(state, "Ghost",
                          dgui::Button(ctx, dgui::DguiButtonDesc{
                                                .label = "Ghost",
                                                .variant = dgui::DguiButtonVariant::Ghost,
                                            }));

    CaptureDguiDiagnostic(state, "Normal",
                          dgui::Button(ctx, dgui::DguiButtonDesc{.label = "Normal"}));
    ImGui::SameLine();
    CaptureDguiDiagnostic(
        state, "Hover",
        dgui::Button(ctx, dgui::DguiButtonDesc{
                              .label = "Hover",
                              .forcedState = dgui::DguiButtonInteractionState::Hovered,
                          }));
    ImGui::SameLine();
    CaptureDguiDiagnostic(
        state, "Pressed",
        dgui::Button(ctx, dgui::DguiButtonDesc{
                              .label = "Pressed",
                              .forcedState = dgui::DguiButtonInteractionState::Pressed,
                          }));
    ImGui::SameLine();
    CaptureDguiDiagnostic(state, "Disabled",
                          dgui::Button(ctx, dgui::DguiButtonDesc{
                                                .label = "Disabled",
                                                .disabled = true,
                                            }));
    ImGui::SameLine();
    CaptureDguiDiagnostic(state, "Selected",
                          dgui::Button(ctx, dgui::DguiButtonDesc{
                                                .label = "Selected",
                                                .selected = true,
                                            }));

    CaptureDguiDiagnostic(
        state, "IconButton",
        dgui::IconButton(ctx, dgui::DguiButtonDesc{
                                  .label = "New file icon",
                                  .variant = dgui::DguiButtonVariant::Secondary,
                                  .iconRole = imgui_theme::EditorIconRole::DuctLogo,
                              }));
    ImGui::SameLine();
    CaptureDguiDiagnostic(state, "SearchBox",
                          dgui::SearchBox(ctx, dgui::DguiSearchBoxDesc{
                                                   .label = "##DguiFoundationSearch",
                                                   .buffer = state.dguiSearch.data(),
                                                   .bufferSize = state.dguiSearch.size(),
                                                   .placeholder = "Search",
                                                   .width = 180.0F,
                                               }));
}

void DrawBadges(UiLabAppState& state, const dgui::DguiContext& ctx) {
    if (!ImGui::CollapsingHeader("Badges", ImGuiTreeNodeFlags_DefaultOpen)) {
        return;
    }

    CaptureDguiDiagnostic(state, "Neutral",
                          dgui::StatusBadge(ctx, dgui::DguiStatusBadgeDesc{
                                                     .label = "Neutral",
                                                     .kind = dgui::DguiStatusKind::Neutral,
                                                 }));
    ImGui::SameLine();
    CaptureDguiDiagnostic(state, "Success",
                          dgui::StatusBadge(ctx, dgui::DguiStatusBadgeDesc{
                                                     .label = "Success",
                                                     .kind = dgui::DguiStatusKind::Success,
                                                 }));
    ImGui::SameLine();
    CaptureDguiDiagnostic(state, "Warning",
                          dgui::StatusBadge(ctx, dgui::DguiStatusBadgeDesc{
                                                     .label = "Warning",
                                                     .kind = dgui::DguiStatusKind::Warning,
                                                 }));
    ImGui::SameLine();
    CaptureDguiDiagnostic(state, "Error",
                          dgui::StatusBadge(ctx, dgui::DguiStatusBadgeDesc{
                                                     .label = "Error",
                                                     .kind = dgui::DguiStatusKind::Error,
                                                 }));
}

void DrawRows(UiLabAppState& state, const dgui::DguiContext& ctx) {
    if (!ImGui::CollapsingHeader("Rows", ImGuiTreeNodeFlags_DefaultOpen)) {
        return;
    }

    const float width = ImGui::GetContentRegionAvail().x;
    CaptureDguiDiagnostic(state, "Dense row",
                          dgui::DenseRow(ctx, dgui::DguiDenseRowDesc{
                                                  .label = "dense row",
                                                  .detail = "shared row",
                                                  .status = "ready",
                                                  .width = width,
                                              }));
    CaptureDguiDiagnostic(state, "Selected row",
                          dgui::DenseRow(ctx, dgui::DguiDenseRowDesc{
                                                  .label = "selected row",
                                                  .detail = "active item",
                                                  .status = "selected",
                                                  .selected = true,
                                                  .width = width,
                                              }));
    CaptureDguiDiagnostic(state, "Hover row",
                          dgui::DenseRow(ctx, dgui::DguiDenseRowDesc{
                                                  .label = "hover row",
                                                  .detail = "hover state",
                                                  .status = "hover",
                                                  .width = width,
                                              }));
    CaptureDguiDiagnostic(state, "Warning row",
                          dgui::DenseRow(ctx, dgui::DguiDenseRowDesc{
                                                  .label = "warning row",
                                                  .detail = "budget pressure",
                                                  .status = "warning",
                                                  .width = width,
                                              }));
    CaptureDguiDiagnostic(state, "Error row",
                          dgui::DenseRow(ctx, dgui::DguiDenseRowDesc{
                                                  .label = "error row",
                                                  .detail = "diagnostic visible",
                                                  .status = "error",
                                                  .width = width,
                                              }));

    CaptureDguiDiagnostic(state, "SidebarItem",
                          dgui::SidebarItem(ctx, dgui::DguiSidebarItemDesc{
                                                     .label = "DGUI Foundation",
                                                     .selected = true,
                                                     .width = width,
                                                 }));
    CaptureDguiDiagnostic(state, "Card",
                          dgui::Card(ctx, dgui::DguiCardDesc{
                                              .label = "Foundation card",
                                              .detail = "Shared visual foundation",
                                              .width = width,
                                          }));
}

void DrawTierSelector(UiLabAppState& state) {
    ImGui::TextUnformatted("Preview tier");
    int tier = static_cast<int>(state.dguiPreviewTier);
    ImGui::RadioButton("Basic", &tier, static_cast<int>(dgui::DguiVisualTier::Basic));
    ImGui::SameLine();
    ImGui::RadioButton("Refined", &tier, static_cast<int>(dgui::DguiVisualTier::Refined));
    ImGui::SameLine();
    ImGui::RadioButton("Product", &tier, static_cast<int>(dgui::DguiVisualTier::Product));
    ImGui::SameLine();
    ImGui::RadioButton("Cinematic", &tier, static_cast<int>(dgui::DguiVisualTier::Cinematic));
    state.dguiPreviewTier = static_cast<dgui::DguiVisualTier>(tier);
}

void DrawEffects(UiLabAppState& state, const dgui::DguiContext& ctx,
                 const dgui::DguiVisualBudget& budget, const dgui::DguiResolvedQuality& quality) {
    if (!ImGui::CollapsingHeader("Effects", ImGuiTreeNodeFlags_DefaultOpen)) {
        return;
    }

    dgui::DguiEffectsFrame effectsFrame;
    const auto effectsBegin = effectsFrame.Begin(dgui::DguiEffectsFrameDesc{
        .quality = quality,
        .maxOffscreenPasses = budget.maxOffscreenPasses,
    });
    CaptureDguiDiagnostic(state, "Effects frame", effectsBegin);

    DrawTierSelector(state);
    ImGui::Text("Active tier: %s", TierName(quality.activeTier));
    ImGui::Text("Downgrade: %s",
                quality.downgradeReason != nullptr ? quality.downgradeReason : "none");
    ImGui::Text("Cheap shadow: %s", quality.cheapShadow ? "available" : "disabled");
    ImGui::Text("Gradient: %s", quality.gradient ? "available" : "disabled");
    ImGui::Text("Texture shadow: %s",
                quality.textureShadow
                    ? EffectTextureStatus(ctx, ui_runtime::UiTextureRole::ShadowAtlas)
                    : "disabled");
    ImGui::Text("Noise overlay: %s",
                quality.noiseTexture
                    ? EffectTextureStatus(ctx, ui_runtime::UiTextureRole::NoiseAtlas)
                    : "disabled");

    const ImVec2 pos = ImGui::GetCursorScreenPos();
    const ImVec2 size{ImGui::GetContentRegionAvail().x, 84.0F};
    ImGui::Dummy(size);
    const dgui::DguiRect rect = ToRect(pos, size);
    const dgui::DguiBlurRequest blurRequest{
        .screenRect = rect,
        .radius = 8.0F,
        .opacity = 0.35F,
    };
    const char* blurStatus = quality.blur ? "not requested" : "disabled";
    if (effectsBegin.IsOk() && quality.blur) {
        auto blurResult = effectsFrame.RequestBlur(blurRequest);
        CaptureDguiDiagnostic(state, "Effects blur request", blurResult);
        if (blurResult.IsOk()) {
            const dgui::DguiBlurRequestResult request = blurResult.Unwrap();
            blurStatus = request.accepted ? "request accepted; render pass unavailable"
                                          : request.reason;
        }
    }
    const dgui::DguiEffectsFrameStats effectsStats = effectsFrame.Stats();
    ImGui::Text("Blur: %s", blurStatus != nullptr ? blurStatus : "unavailable");
    ImGui::Text("Effect offscreen requests: %d", effectsStats.offscreenPasses);

    CaptureDguiDiagnostic(
        state, "Effects texture shadow",
        dgui::DrawTextureShadow(ctx, quality,
                                dgui::DguiTextureShadowDesc{
                                    .screenRect = rect,
                                    .offset = dgui::DguiVec2{.x = 0.0F, .y = 6.0F},
                                    .spread = 16.0F,
                                    .opacity = 0.32F,
                                }));
    CaptureDguiDiagnostic(state, "Effects shadow",
                          dgui::DrawCheapShadow(ctx, quality,
                                                dgui::DguiCheapShadowDesc{
                                                    .screenRect = rect,
                                                    .offset = dgui::DguiVec2{.x = 0.0F, .y = 4.0F},
                                                    .radius = ctx.style.metrics.radiusMd,
                                                    .spread = 10.0F,
                                                    .opacity = 0.18F,
                                                    .layers = 3,
                                                }));
    if (quality.gradient) {
        CaptureDguiDiagnostic(
            state, "Effects gradient",
            dgui::DrawGradientSurface(ctx, quality,
                                      dgui::DguiGradientSurfaceDesc{
                                          .screenRect = rect,
                                          .top = dgui::DguiSurfaceRole::PanelRaised,
                                          .bottom = dgui::DguiSurfaceRole::Card,
                                      }));
        if (ctx.style.metrics.border > 0.0F) {
            CaptureDguiDiagnostic(state, "Effects border",
                                  dgui::DrawBorder(ctx, rect, dgui::DguiStrokeRole::Accent,
                                                   ctx.style.metrics.radiusMd,
                                                   ctx.style.metrics.border));
        }
        CaptureDguiDiagnostic(state, "Effects noise",
                              dgui::DrawNoiseOverlay(ctx, quality,
                                                     dgui::DguiNoiseOverlayDesc{
                                                         .screenRect = rect,
                                                         .opacity = 0.12F,
                                                     }));
    } else {
        CaptureDguiDiagnostic(state, "Effects fallback surface",
                              dgui::DrawSurface(ctx, dgui::DguiSurfaceDesc{
                                                         .rect = rect,
                                                         .surface = dgui::DguiSurfaceRole::Card,
                                                         .stroke = dgui::DguiStrokeRole::Accent,
                                                         .radius = ctx.style.metrics.radiusMd,
                                                     }));
    }
    CaptureDguiDiagnostic(state, "Effects label",
                          dgui::DrawTextClipped(ctx, rect, dgui::DguiTextRole::Primary,
                                                "Quality preview", dgui::DguiTextAlign::Center));
}

void DrawPerformance(const UiLabAppState& state, const dgui::DguiVisualBudget& budget,
                     const dgui::DguiResolvedQuality& quality) {
    if (!ImGui::CollapsingHeader("Performance", ImGuiTreeNodeFlags_DefaultOpen)) {
        return;
    }

    const std::array<StatRow, 5> rows{{
        StatRow{.label = "draw commands",
                .value = state.previousDguiFrameStats.drawCommands,
                .budget = budget.maxDrawCommands},
        StatRow{.label = "vertices",
                .value = state.previousDguiFrameStats.totalVertices,
                .budget = budget.maxVertices},
        StatRow{.label = "indices",
                .value = state.previousDguiFrameStats.totalIndices,
                .budget = budget.maxIndices},
        StatRow{.label = "texture switches",
                .value = state.previousDguiFrameStats.textureSwitches,
                .budget = budget.maxUiTextures},
        StatRow{.label = "offscreen passes",
                .value = state.previousDguiFrameStats.offscreenPasses,
                .budget = budget.maxOffscreenPasses},
    }};

    ImGui::Text("cmd lists: %d", state.previousDguiFrameStats.cmdLists);
    for (const StatRow& row : rows) {
        ImGui::Text("%s: %d / %d", row.label, row.value, row.budget);
    }
    ImGui::Separator();
    ImGui::Text("requested tier: %s", TierName(budget.requestedTier));
    ImGui::Text("active tier: %s", TierName(quality.activeTier));
    ImGui::Text("downgrade reason: %s",
                quality.downgradeReason != nullptr ? quality.downgradeReason : "none");
}

} // namespace

void DrawDguiFoundationWindow(UiLabAppState& state, const dgui::DguiContext* dgui) {
    if (!state.windows.dguiFoundation) {
        return;
    }

    ApplyWindowPlacement(state);
    if (!ImGui::Begin("DGUI Foundation", &state.windows.dguiFoundation)) {
        ImGui::End();
        return;
    }

    if (dgui == nullptr) {
        if (state.diagnostics.dgui.empty()) {
            state.diagnostics.dgui = "DGUI frame is unavailable";
        }
        ImGui::TextUnformatted(state.diagnostics.dgui.c_str());
        ImGui::End();
        return;
    }

    dgui::DguiVisualBudget budget = BuildBudget(state.dguiPreviewTier);
    const dgui::DguiResolvedQuality quality =
        dgui::ResolveDguiQuality(budget, state.previousDguiFrameStats);

    DrawTypography(state, *dgui);
    DrawSurfaces(state, *dgui);
    DrawControls(state, *dgui);
    DrawBadges(state, *dgui);
    DrawRows(state, *dgui);
    DrawEffects(state, *dgui, budget, quality);
    DrawPerformance(state, budget, quality);

    ImGui::End();
}

} // namespace duct::ui_lab
