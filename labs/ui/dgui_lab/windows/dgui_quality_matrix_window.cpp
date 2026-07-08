#include "labs/ui/dgui_lab/windows/dgui_quality_matrix_window.h"

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_effects.h"
#include "engine/ui/dgui/dgui_visual_budget.h"
#include "engine/ui/ui_runtime/ui_texture_policy.h"

#include <imgui.h>

#include <array>
#include <string>
#include <string_view>

namespace duct::dgui_lab {

namespace {

struct QualityRow {
    dgui::DguiVisualTier tier = dgui::DguiVisualTier::Basic;
    int offscreenPasses = 0;
};

struct BlurProbeResult {
    std::string status;
    std::string diagnostic;
};

void ApplyWindowPlacement(const DguiLabAppState& state) {
    if (state.resetWindowLayout) {
        ImGui::SetNextWindowPos(ImVec2{1730.0F, 444.0F}, ImGuiCond_Always);
        ImGui::SetNextWindowSize(ImVec2{520.0F, 340.0F}, ImGuiCond_Always);
        return;
    }
    ImGui::SetNextWindowSize(ImVec2{520.0F, 340.0F}, ImGuiCond_FirstUseEver);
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

[[nodiscard]] auto YesNo(bool value) noexcept -> const char* {
    return value ? "yes" : "no";
}

[[nodiscard]] auto EffectStatus(const dgui::DguiContext& dguiContext,
                                ui_runtime::UiTextureRole role) -> const char* {
    if (dguiContext.ui == nullptr || dguiContext.ui->effectTextures == nullptr) {
        return "catalog missing";
    }
    if (!dguiContext.ui->effectTextures->HasTexture(role)) {
        return "missing";
    }
    return "available";
}

[[nodiscard]] auto BuildBudget(dgui::DguiVisualTier tier, int offscreenPasses) noexcept
    -> dgui::DguiVisualBudget {
    dgui::DguiVisualBudget budget = dgui::kDguiFoundationGalleryBudget;
    budget.requestedTier = tier;
    budget.maxOffscreenPasses = offscreenPasses;
    return budget;
}

[[nodiscard]] auto BlurStatus(const dgui::DguiResolvedQuality& quality, int offscreenPasses)
    -> BlurProbeResult {
    dgui::DguiEffectsFrame effectsFrame;
    auto beginResult = effectsFrame.Begin(dgui::DguiEffectsFrameDesc{
        .quality = quality,
        .maxOffscreenPasses = offscreenPasses,
    });
    if (beginResult.IsErr()) {
        const std::string message =
            "DGUI quality blur begin: " + std::string(beginResult.GetMessage());
        return BlurProbeResult{.status = message, .diagnostic = message};
    }

    const dgui::DguiBlurRequest request{
        .screenRect =
            dgui::DguiRect{
                .min = dgui::DguiVec2{.x = 0.0F, .y = 0.0F},
                .max = dgui::DguiVec2{.x = 128.0F, .y = 72.0F},
            },
        .radius = 8.0F,
        .opacity = 0.35F,
    };
    auto blurResult = effectsFrame.RequestBlur(request);
    if (blurResult.IsErr()) {
        const std::string message =
            "DGUI quality blur request: " + std::string(blurResult.GetMessage());
        return BlurProbeResult{.status = message, .diagnostic = message};
    }

    const dgui::DguiBlurRequestResult result = blurResult.Unwrap();
    if (result.accepted) {
        return BlurProbeResult{.status = "accepted request; no render pass"};
    }
    return BlurProbeResult{.status = result.reason != nullptr ? result.reason : "rejected"};
}

} // namespace

void DrawDguiQualityMatrixWindow(DguiLabAppState& state, const dgui::DguiContext* dgui) {
    if (!state.windows.dguiQualityMatrix) {
        return;
    }

    ApplyWindowPlacement(state);
    if (!ImGui::Begin("DGUI Quality Matrix", &state.windows.dguiQualityMatrix)) {
        ImGui::End();
        return;
    }

    state.diagnostics.dguiQuality.clear();
    if (dgui == nullptr) {
        state.diagnostics.dguiQuality = "DGUI frame unavailable for DGUI Quality Matrix";
        SetDguiLabCertification(state, DguiLabCertificationMatrix::DguiQuality,
                                DguiLabCertificationState::Error, state.diagnostics.dguiQuality);
        ImGui::TextUnformatted(state.diagnostics.dguiQuality.c_str());
        ImGui::End();
        return;
    }

    constexpr std::array<QualityRow, 4> kRows{{
        QualityRow{.tier = dgui::DguiVisualTier::Basic, .offscreenPasses = 0},
        QualityRow{.tier = dgui::DguiVisualTier::Refined, .offscreenPasses = 0},
        QualityRow{.tier = dgui::DguiVisualTier::Product, .offscreenPasses = 0},
        QualityRow{.tier = dgui::DguiVisualTier::Cinematic, .offscreenPasses = 1},
    }};

    if (ImGui::BeginTable("dgui_quality_matrix", 7,
                          ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_RowBg)) {
        ImGui::TableSetupColumn("Requested");
        ImGui::TableSetupColumn("Active");
        ImGui::TableSetupColumn("Shadow");
        ImGui::TableSetupColumn("Noise");
        ImGui::TableSetupColumn("Blur");
        ImGui::TableSetupColumn("Downgrade");
        ImGui::TableSetupColumn("Prev stats");
        ImGui::TableHeadersRow();

        for (const QualityRow& row : kRows) {
            const dgui::DguiVisualBudget budget = BuildBudget(row.tier, row.offscreenPasses);
            const dgui::DguiResolvedQuality quality =
                dgui::ResolveDguiQuality(budget, state.previousDguiFrameStats);
            const BlurProbeResult blurStatus = BlurStatus(quality, row.offscreenPasses);
            if (!blurStatus.diagnostic.empty() && state.diagnostics.dguiQuality.empty()) {
                state.diagnostics.dguiQuality = blurStatus.diagnostic;
            }

            const std::string_view shadowStatus =
                EffectStatus(*dgui, ui_runtime::UiTextureRole::ShadowAtlas);
            const std::string_view noiseStatus =
                EffectStatus(*dgui, ui_runtime::UiTextureRole::NoiseAtlas);
            if (row.tier >= dgui::DguiVisualTier::Product &&
                (shadowStatus != "available" || noiseStatus != "available") &&
                state.diagnostics.dguiQuality.empty()) {
                state.diagnostics.dguiQuality =
                    "Product-tier effect textures unavailable: shadow=" +
                    std::string(shadowStatus) + ", noise=" + std::string(noiseStatus);
            }

            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(TierName(row.tier));
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(TierName(quality.activeTier));
            ImGui::TableNextColumn();
            ImGui::Text("%s (%s)", YesNo(quality.textureShadow), shadowStatus.data());
            ImGui::TableNextColumn();
            ImGui::Text("%s (%s)", YesNo(quality.noiseTexture), noiseStatus.data());
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(blurStatus.status.c_str());
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(quality.downgradeReason != nullptr ? quality.downgradeReason
                                                                      : "none");
            ImGui::TableNextColumn();
            ImGui::Text("%d cmds / %d verts", state.previousDguiFrameStats.drawCommands,
                        state.previousDguiFrameStats.totalVertices);
        }
        ImGui::EndTable();
    }

    ImGui::TextWrapped(
        "Manual gate: Product texture shadow/noise should be visible only when effect "
        "textures exist; Cinematic blur is a request gate, not a rendered pass.");
    DguiLabCertificationRecord& record =
        state.certifications[CertificationIndex(DguiLabCertificationMatrix::DguiQuality)];
    ImGui::InputTextMultiline("Inspection notes", record.manualNotes.data(),
                              record.manualNotes.size(), ImVec2{-1.0F, 48.0F});

    if (state.diagnostics.dguiQuality.empty()) {
        SetDguiLabCertification(state, DguiLabCertificationMatrix::DguiQuality,
                                DguiLabCertificationState::Warn,
                                "Manual quality/effect inspection required");
    } else {
        SetDguiLabCertification(state, DguiLabCertificationMatrix::DguiQuality,
                                DguiLabCertificationState::Error, state.diagnostics.dguiQuality);
    }

    ImGui::End();
}

} // namespace duct::dgui_lab
