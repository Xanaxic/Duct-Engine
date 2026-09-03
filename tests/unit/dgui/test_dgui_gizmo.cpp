#include "tests/unit/dgui/dgui_test_frame.h"

#include "engine/core/math/angle.h"
#include "engine/core/math/mat4.h"
#include "engine/core/math/vec3.h"
#include "engine/core/math/vec4.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/dgui/dgui_gizmo.h"
#include "engine/ui/ui_runtime/generated/editor_icon_manifest.generated.h"
#include "engine/ui/ui_runtime/ui_icon_registry.h"
#include "engine/ui/ui_runtime/ui_texture_policy.h"

#include <gtest/gtest.h>
#include <imgui.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <string_view>
#include <utility>

namespace {

class ImGuiContextGuard {
  public:
    ImGuiContextGuard() {
        IMGUI_CHECKVERSION();
        context_ = ImGui::CreateContext();
        ImGui::SetCurrentContext(context_);
        duct::dgui::test::AddLogicalTestFont();
        unsigned char* pixels = nullptr;
        int width = 0;
        int height = 0;
        ImGui::GetIO().Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);
        ImGui::GetIO().Fonts->SetTexID(static_cast<ImTextureID>(1));
        ImGui::GetIO().DisplaySize = ImVec2{320.0F, 240.0F};
    }

    ~ImGuiContextGuard() {
        if (context_ != nullptr) {
            ImGui::DestroyContext(context_);
        }
    }

    ImGuiContextGuard(const ImGuiContextGuard&) = delete;
    auto operator=(const ImGuiContextGuard&) -> ImGuiContextGuard& = delete;

  private:
    ImGuiContext* context_ = nullptr;
};

class StubFontResolver final : public duct::ui_theme::IUiFontResolver {
  public:
    auto ResolveFont(const duct::ui_theme::UiFontSpec& spec)
        -> duct::Result<duct::ui_theme::UiFontBinding> override {
        if (spec.family.empty() || spec.style.empty() || spec.sizePx <= 0.0F) {
            return duct::Result<duct::ui_theme::UiFontBinding>::Err(
                duct::ErrorCode::InvalidData, "StubFontResolver: invalid font spec",
                duct::ErrorSubsystem::Editor);
        }
        return duct::Result<duct::ui_theme::UiFontBinding>::Ok(duct::ui_theme::UiFontBinding{
            .handle = duct::ui_theme::UiFontHandle{.slot = 1, .generation = 1},
            .sizePx = spec.sizePx,
        });
    }
};

struct DguiFrameFixture {
    duct::ui_theme::UiThemeRuntimeStore theme{};
    duct::ui_runtime::UiIconRegistry icons{};
    duct::ui_runtime::UiTexturePolicy texturePolicy{};
    duct::ui_runtime::UiDrawContext ui{};

    DguiFrameFixture() {
        StubFontResolver fonts;
        auto source = duct::ui_theme::MakeThemeSource(duct::ui_theme::UiThemeId::EditorGraphite);
        EXPECT_TRUE(source.IsOk()) << source.GetError().Message();
        auto tokens = duct::ui_theme::ResolveThemeTokens(source.Unwrap(), fonts, 1.0F, 1.0F);
        EXPECT_TRUE(tokens.IsOk()) << tokens.GetError().Message();
        auto appliedTheme = theme.Apply(tokens.Unwrap());
        EXPECT_TRUE(appliedTheme.IsOk()) << appliedTheme.GetError().Message();

        std::array<duct::ui_runtime::UiIconAtlasDesc,
                   duct::ui_runtime::kGeneratedEditorIconAtlasLayouts.size()>
            atlases{};
        for (std::size_t i = 0; i < atlases.size(); ++i) {
            const auto& layout = duct::ui_runtime::kGeneratedEditorIconAtlasLayouts[i];
            atlases[i] = duct::ui_runtime::UiIconAtlasDesc{
                .texture = duct::ui_runtime::UiTextureHandle::Unpack(0x0000000200000001ULL + i),
                .width = layout.width,
                .height = layout.height,
            };
        }
        auto appliedIcons =
            icons.ApplyAtlases(atlases, duct::ui_runtime::GeneratedEditorIconManifest());
        EXPECT_TRUE(appliedIcons.IsOk()) << appliedIcons.GetError().Message();

        const duct::ui_runtime::UiTextureRoleAvailabilityDesc availability{
            .role = duct::ui_runtime::UiTextureRole::IconAtlas,
            .availableSlots = 1,
        };
        duct::ui_runtime::UiTexturePolicyDesc policyDesc{};
        policyDesc.availability = &availability;
        policyDesc.availabilityCount = 1;
        auto initializedPolicy = texturePolicy.Initialize(policyDesc);
        EXPECT_TRUE(initializedPolicy.IsOk()) << initializedPolicy.GetError().Message();

        ui = duct::ui_runtime::UiDrawContext{
            .theme = &theme,
            .icons = &icons,
            .texturePolicy = &texturePolicy,
        };
    }
};

[[nodiscard]] auto ValidGizmoDesc() -> duct::dgui::DguiGizmoDesc {
    return duct::dgui::DguiGizmoDesc{
        .view = duct::math::float4x4::Identity(),
        .projection = duct::math::float4x4::Identity(),
        .objectMatrix = duct::math::float4x4::Identity(),
        .viewportRect =
            duct::dgui::DguiRect{
                .min = {.x = 0.0F, .y = 0.0F},
                .max = {.x = 320.0F, .y = 240.0F},
            },
    };
}

void ToNativeMatrix(const duct::math::float4x4& matrix, float out[16]) {
    for (int column = 0; column < 4; ++column) {
        for (int row = 0; row < 4; ++row) {
            out[column * 4 + row] = matrix.m[column][row];
        }
    }
}

// Matches ImGuizmo worldToPos(view * projection) so click targets and draw-list
// checks use the same screen anchor Manipulate draws.
[[nodiscard]] auto ProjectObjectOrigin(const duct::dgui::DguiGizmoDesc& desc) -> ImVec2 {
    float view[16]{};
    float projection[16]{};
    float viewProjection[16]{};
    ToNativeMatrix(desc.view, view);
    ToNativeMatrix(desc.projection, projection);
    for (int column = 0; column < 4; ++column) {
        projection[column * 4 + 1] = -projection[column * 4 + 1];
    }
    for (int i = 0; i < 4; ++i) {
        for (int j = 0; j < 4; ++j) {
            viewProjection[i * 4 + j] = view[i * 4 + 0] * projection[0 * 4 + j] +
                                        view[i * 4 + 1] * projection[1 * 4 + j] +
                                        view[i * 4 + 2] * projection[2 * 4 + j] +
                                        view[i * 4 + 3] * projection[3 * 4 + j];
        }
    }
    const float x = desc.objectMatrix.m[3][0];
    const float y = desc.objectMatrix.m[3][1];
    const float z = desc.objectMatrix.m[3][2];
    const float clipX = x * viewProjection[0] + y * viewProjection[4] + z * viewProjection[8] +
                        viewProjection[12];
    const float clipY = x * viewProjection[1] + y * viewProjection[5] + z * viewProjection[9] +
                        viewProjection[13];
    const float clipW = x * viewProjection[3] + y * viewProjection[7] + z * viewProjection[11] +
                        viewProjection[15];
    duct::math::float4 trans{clipX, clipY, 0.0F, clipW};
    trans = trans * (0.5F / trans.w);
    trans.x += 0.5F;
    trans.y += 0.5F;
    trans.y = 1.0F - trans.y;
    return ImVec2{desc.viewportRect.min.x + trans.x * desc.viewportRect.Width(),
                  desc.viewportRect.min.y + trans.y * desc.viewportRect.Height()};
}

[[nodiscard]] auto CountVerticesNear(const ImDrawList& drawList, int firstVertex, ImVec2 target,
                                     float radius) -> int {
    int count = 0;
    const float radiusSq = radius * radius;
    for (int index = firstVertex; index < drawList.VtxBuffer.Size; ++index) {
        const ImDrawVert& vertex = drawList.VtxBuffer[index];
        const float dx = vertex.pos.x - target.x;
        const float dy = vertex.pos.y - target.y;
        if ((dx * dx) + (dy * dy) <= radiusSq) {
            ++count;
        }
    }
    return count;
}

} // namespace

TEST(DguiGizmo, InvalidOperationIsRejectedBeforeNativeContext) {
    auto desc = ValidGizmoDesc();
    desc.operation = static_cast<duct::dgui::DguiGizmoOperation>(255);
    duct::dgui::DguiCanvas canvas;

    auto result = duct::dgui::DrawGizmo(canvas, duct::dgui::DguiFrame{}.Context(), desc);

    ASSERT_TRUE(result.IsErr());
    EXPECT_NE(result.GetError().Message().find("operation"), std::string_view::npos);
}

TEST(DguiGizmo, MissingContextIsExplicitError) {
    duct::dgui::DguiCanvas canvas;
    auto result =
        duct::dgui::DrawGizmo(canvas, duct::dgui::DguiFrame{}.Context(), ValidGizmoDesc());

    ASSERT_TRUE(result.IsErr());
    EXPECT_NE(result.GetError().Message().find("DguiContext"), std::string_view::npos);
}

TEST(DguiGizmo, InvalidViewWidgetSizeIsRejected) {
    duct::dgui::DguiViewGizmoDesc desc{};
    desc.view = duct::math::float4x4::Identity();
    desc.viewportRect = ValidGizmoDesc().viewportRect;
    desc.widgetSize = 0.0F;
    duct::dgui::DguiCanvas canvas;

    auto result = duct::dgui::DrawViewGizmo(canvas, duct::dgui::DguiFrame{}.Context(), desc);

    ASSERT_TRUE(result.IsErr());
    EXPECT_NE(result.GetError().Message().find("widget size"), std::string_view::npos);
}

TEST(DguiGizmo, ValidGizmoUsesTheBoundCanvasDrawList) {
    ImGuiContextGuard guard;
    DguiFrameFixture fixture;
    duct::dgui::DguiRuntime runtime;
    auto frameResult = duct::dgui::test::BeginFrame(runtime, fixture.ui);
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();

    ImGui::NewFrame();
    ImGui::SetNextWindowPos(ImVec2{0.0F, 0.0F});
    ImGui::SetNextWindowSize(ImVec2{320.0F, 240.0F});
    ImGui::Begin("DGUI gizmo");
    auto canvasResult = duct::dgui::DguiCanvas::Create(frame);
    ASSERT_TRUE(canvasResult.IsOk()) << canvasResult.GetError().Message();
    auto canvas = std::move(canvasResult).Unwrap();
    auto result = duct::dgui::DrawGizmo(canvas, frame.Context(), ValidGizmoDesc());
    ImGui::End();
    auto ended = frame.End();
    EXPECT_TRUE(ended.IsOk()) << ended.GetError().Message();
    ImGui::Render();

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_FALSE(result.Unwrap().changed);
}

TEST(DguiGizmo, VulkanProjectionPlacesTheGizmoAtTheRenderedScreenAnchor) {
    ImGuiContextGuard guard;
    DguiFrameFixture fixture;
    duct::dgui::DguiRuntime runtime;
    auto frameResult = duct::dgui::test::BeginFrame(runtime, fixture.ui);
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();

    ImGui::NewFrame();
    ImGui::SetNextWindowPos(ImVec2{0.0F, 0.0F});
    ImGui::SetNextWindowSize(ImVec2{320.0F, 240.0F});
    ImGui::Begin("DGUI gizmo projection");
    auto canvasResult = duct::dgui::DguiCanvas::Create(frame);
    ASSERT_TRUE(canvasResult.IsOk()) << canvasResult.GetError().Message();
    auto canvas = std::move(canvasResult).Unwrap();

    auto desc = ValidGizmoDesc();
    desc.objectMatrix.m[3][1] = 0.5F;
    desc.objectMatrix.m[3][2] = 0.5F;

    ImDrawList* drawList = ImGui::GetWindowDrawList();
    const int firstGizmoVertex = drawList->VtxBuffer.Size;
    auto result = duct::dgui::DrawGizmo(canvas, frame.Context(), desc);

    float minimumWhiteY = std::numeric_limits<float>::max();
    float maximumWhiteY = std::numeric_limits<float>::lowest();
    int whiteVertexCount = 0;
    for (int index = firstGizmoVertex; index < drawList->VtxBuffer.Size; ++index) {
        const ImDrawVert& vertex = drawList->VtxBuffer[index];
        if (vertex.col != IM_COL32_WHITE) {
            continue;
        }
        minimumWhiteY = std::min(minimumWhiteY, vertex.pos.y);
        maximumWhiteY = std::max(maximumWhiteY, vertex.pos.y);
        ++whiteVertexCount;
    }

    ImGui::End();
    auto ended = frame.End();
    EXPECT_TRUE(ended.IsOk()) << ended.GetError().Message();
    ImGui::Render();

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    ASSERT_GT(whiteVertexCount, 0);
    constexpr float kExpectedRenderedScreenY = 180.0F;
    EXPECT_NEAR((minimumWhiteY + maximumWhiteY) * 0.5F, kExpectedRenderedScreenY, 0.5F);
}

TEST(DguiGizmo, TranslateDragDrawsAtTheOutputMatrix) {
    ImGuiContextGuard guard;
    DguiFrameFixture fixture;
    duct::dgui::DguiRuntime runtime;
    auto frameResult = duct::dgui::test::BeginFrame(runtime, fixture.ui);
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();

    auto desc = ValidGizmoDesc();
    desc.view = duct::math::float4x4::LookAt(duct::math::float3{0.0F, 0.0F, 4.0F},
                                            duct::math::float3{0.0F, 0.0F, 0.0F},
                                            duct::math::float3{0.0F, 1.0F, 0.0F});
    desc.projection = duct::math::float4x4::Perspective(duct::math::DegreesToRadians(60.0F),
                                                       320.0F / 240.0F, 0.1F, 100.0F);
    desc.activationAllowed = true;
    const auto inputDesc = desc;
    const ImVec2 origin = ProjectObjectOrigin(desc);
    ImGuiIO& io = ImGui::GetIO();
    io.MousePos = origin;
    io.MouseDown[0] = true;

    ImGui::NewFrame();
    ImGui::SetNextWindowPos(ImVec2{0.0F, 0.0F});
    ImGui::SetNextWindowSize(ImVec2{320.0F, 240.0F});
    ImGui::Begin("DGUI gizmo translate drag");
    auto canvasResult = duct::dgui::DguiCanvas::Create(frame);
    ASSERT_TRUE(canvasResult.IsOk()) << canvasResult.GetError().Message();
    auto canvas = std::move(canvasResult).Unwrap();

    auto pressed = duct::dgui::DrawGizmo(canvas, frame.Context(), desc);
    ASSERT_TRUE(pressed.IsOk()) << pressed.GetError().Message();

    io.MousePos = ImVec2{origin.x + 48.0F, origin.y};
    ImDrawList* drawList = ImGui::GetWindowDrawList();
    const int firstGizmoVertex = drawList->VtxBuffer.Size;
    auto dragged = duct::dgui::DrawGizmo(canvas, frame.Context(), desc);

    ImGui::End();
    auto ended = frame.End();
    EXPECT_TRUE(ended.IsOk()) << ended.GetError().Message();
    ImGui::Render();

    ASSERT_TRUE(dragged.IsOk()) << dragged.GetError().Message();
    ASSERT_TRUE(dragged.Unwrap().changed);
    ASSERT_TRUE(dragged.Unwrap().active);
    ASSERT_GT(drawList->VtxBuffer.Size, firstGizmoVertex);

    auto outputDesc = inputDesc;
    outputDesc.objectMatrix = dragged.Unwrap().objectMatrix;
    const ImVec2 outputOrigin = ProjectObjectOrigin(outputDesc);
    const ImVec2 inputOrigin = ProjectObjectOrigin(inputDesc);
    constexpr float kOriginRadius = 12.0F;
    const int atOutput = CountVerticesNear(*drawList, firstGizmoVertex, outputOrigin, kOriginRadius);
    const int atInput = CountVerticesNear(*drawList, firstGizmoVertex, inputOrigin, kOriginRadius);
    EXPECT_GT(std::abs(outputDesc.objectMatrix.m[3][0] - inputDesc.objectMatrix.m[3][0]), 0.01F);
    EXPECT_GT(std::abs(outputOrigin.x - inputOrigin.x), 1.0F);
    EXPECT_GT(atOutput, 16);
    EXPECT_GT(atOutput, atInput);
}

TEST(DguiGizmo, ActivationRequiresExplicitPermission) {
    ImGuiContextGuard guard;
    DguiFrameFixture fixture;
    duct::dgui::DguiRuntime runtime;
    auto frameResult = duct::dgui::test::BeginFrame(runtime, fixture.ui);
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();

    auto desc = ValidGizmoDesc();
    desc.view = duct::math::float4x4::LookAt(duct::math::float3{0.0F, 0.0F, 4.0F},
                                            duct::math::float3{0.0F, 0.0F, 0.0F},
                                            duct::math::float3{0.0F, 1.0F, 0.0F});
    desc.projection = duct::math::float4x4::Perspective(duct::math::DegreesToRadians(60.0F),
                                                       320.0F / 240.0F, 0.1F, 100.0F);
    desc.activationAllowed = false;
    const ImVec2 origin = ProjectObjectOrigin(desc);
    ImGuiIO& io = ImGui::GetIO();
    io.MousePos = origin;
    io.MouseDown[0] = true;

    ImGui::NewFrame();
    ImGui::SetNextWindowPos(ImVec2{0.0F, 0.0F});
    ImGui::SetNextWindowSize(ImVec2{320.0F, 240.0F});
    ImGui::Begin("DGUI gizmo activation denied");
    auto canvasResult = duct::dgui::DguiCanvas::Create(frame);
    ASSERT_TRUE(canvasResult.IsOk()) << canvasResult.GetError().Message();
    auto canvas = std::move(canvasResult).Unwrap();

    auto denied = duct::dgui::DrawGizmo(canvas, frame.Context(), desc);
    ImGui::End();
    auto ended = frame.End();
    EXPECT_TRUE(ended.IsOk()) << ended.GetError().Message();
    ImGui::Render();

    ASSERT_TRUE(denied.IsOk()) << denied.GetError().Message();
    EXPECT_FALSE(denied.Unwrap().active);
    EXPECT_FALSE(denied.Unwrap().changed);
}

TEST(DguiGizmo, PriorFrameHoverDoesNotBlockExplicitActivation) {
    ImGuiContextGuard guard;
    DguiFrameFixture fixture;
    duct::dgui::DguiRuntime runtime;
    ImGuiIO& io = ImGui::GetIO();
    auto desc = ValidGizmoDesc();
    desc.view = duct::math::float4x4::LookAt(duct::math::float3{0.0F, 0.0F, 4.0F},
                                            duct::math::float3{0.0F, 0.0F, 0.0F},
                                            duct::math::float3{0.0F, 1.0F, 0.0F});
    desc.projection = duct::math::float4x4::Perspective(duct::math::DegreesToRadians(60.0F),
                                                       320.0F / 240.0F, 0.1F, 100.0F);
    desc.activationAllowed = true;
    const ImVec2 origin = ProjectObjectOrigin(desc);

    // Frame 1: the pointer rests on a full-window button (the retired background hit-target shape)
    // in the viewport window, exactly where the gizmo will sit. A fresh ImGui context does not
    // register hover until its second frame, so repeat the same window once to establish it.
    for (int frame = 0; frame < 2; ++frame) {
        io.AddMousePosEvent(origin.x, origin.y);
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
        ImGui::NewFrame();
        ImGui::SetNextWindowPos(ImVec2{0.0F, 0.0F});
        ImGui::SetNextWindowSize(ImVec2{320.0F, 240.0F});
        ImGui::Begin("DGUI gizmo viewport");
        ImGui::InvisibleButton("##background.hover", ImVec2{320.0F, 240.0F});
        ImGui::End();
        ImGui::Render();
    }

    // Frame 2: slide-click on the gizmo handle in the same window in the same frame. The old
    // hovered-item guess would reject this via HoveredIdPreviousFrame; explicit permission must
    // not. The background button is not submitted this frame, so no item becomes active.
    auto frameResult = duct::dgui::test::BeginFrame(runtime, fixture.ui);
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();
    io.AddMousePosEvent(origin.x, origin.y);
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
    ImGui::NewFrame();
    EXPECT_TRUE(ImGui::IsAnyItemHovered());
    EXPECT_FALSE(ImGui::IsAnyItemActive());
    ImGui::SetNextWindowPos(ImVec2{0.0F, 0.0F});
    ImGui::SetNextWindowSize(ImVec2{320.0F, 240.0F});
    ImGui::Begin("DGUI gizmo viewport");
    auto canvasResult = duct::dgui::DguiCanvas::Create(frame);
    ASSERT_TRUE(canvasResult.IsOk()) << canvasResult.GetError().Message();
    auto canvas = std::move(canvasResult).Unwrap();

    auto clicked = duct::dgui::DrawGizmo(canvas, frame.Context(), desc);
    ImGui::End();
    auto ended = frame.End();
    EXPECT_TRUE(ended.IsOk()) << ended.GetError().Message();
    ImGui::Render();

    ASSERT_TRUE(clicked.IsOk()) << clicked.GetError().Message();
    EXPECT_TRUE(clicked.Unwrap().active);
}

TEST(DguiGizmo, HoverAcrossFramesKeepsActivationAlive) {
    // The vendor hotspot latch must reset every Manipulate call: a hover-only frame followed by a
    // click frame in the same process must still activate. ctest isolates cases per process, so
    // this needs two frames inside one case to observe the latch at all.
    ImGuiContextGuard guard;
    DguiFrameFixture fixture;
    duct::dgui::DguiRuntime runtime;
    ImGuiIO& io = ImGui::GetIO();
    auto desc = ValidGizmoDesc();
    desc.view = duct::math::float4x4::LookAt(duct::math::float3{0.0F, 0.0F, 4.0F},
                                            duct::math::float3{0.0F, 0.0F, 0.0F},
                                            duct::math::float3{0.0F, 1.0F, 0.0F});
    desc.projection = duct::math::float4x4::Perspective(duct::math::DegreesToRadians(60.0F),
                                                       320.0F / 240.0F, 0.1F, 100.0F);
    desc.activationAllowed = true;
    const ImVec2 origin = ProjectObjectOrigin(desc);

    // Frame A: hover the handle without pressing. This engages the vendor hotspot latch; without
    // a per-call reset every later frame would be blind.
    auto hoverFrameResult = duct::dgui::test::BeginFrame(runtime, fixture.ui);
    ASSERT_TRUE(hoverFrameResult.IsOk()) << hoverFrameResult.GetError().Message();
    auto hoverFrame = std::move(hoverFrameResult).Unwrap();
    io.AddMousePosEvent(origin.x, origin.y);
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
    ImGui::NewFrame();
    ImGui::SetNextWindowPos(ImVec2{0.0F, 0.0F});
    ImGui::SetNextWindowSize(ImVec2{320.0F, 240.0F});
    ImGui::Begin("DGUI gizmo latch");
    auto hoverCanvasResult = duct::dgui::DguiCanvas::Create(hoverFrame);
    ASSERT_TRUE(hoverCanvasResult.IsOk()) << hoverCanvasResult.GetError().Message();
    auto hoverCanvas = std::move(hoverCanvasResult).Unwrap();
    auto hovered = duct::dgui::DrawGizmo(hoverCanvas, hoverFrame.Context(), desc);
    ImGui::End();
    EXPECT_TRUE(hoverFrame.End().IsOk());
    ImGui::Render();
    ASSERT_TRUE(hovered.IsOk()) << hovered.GetError().Message();
    EXPECT_TRUE(hovered.Unwrap().hovered);

    // Frame B: click the same handle. Must activate despite frame A's hover.
    auto clickFrameResult = duct::dgui::test::BeginFrame(runtime, fixture.ui);
    ASSERT_TRUE(clickFrameResult.IsOk()) << clickFrameResult.GetError().Message();
    auto clickFrame = std::move(clickFrameResult).Unwrap();
    io.AddMousePosEvent(origin.x, origin.y);
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
    ImGui::NewFrame();
    ImGui::SetNextWindowPos(ImVec2{0.0F, 0.0F});
    ImGui::SetNextWindowSize(ImVec2{320.0F, 240.0F});
    ImGui::Begin("DGUI gizmo latch");
    auto clickCanvasResult = duct::dgui::DguiCanvas::Create(clickFrame);
    ASSERT_TRUE(clickCanvasResult.IsOk()) << clickCanvasResult.GetError().Message();
    auto clickCanvas = std::move(clickCanvasResult).Unwrap();
    auto clicked = duct::dgui::DrawGizmo(clickCanvas, clickFrame.Context(), desc);
    ImGui::End();
    EXPECT_TRUE(clickFrame.End().IsOk());
    ImGui::Render();

    ASSERT_TRUE(clicked.IsOk()) << clicked.GetError().Message();
    EXPECT_TRUE(clicked.Unwrap().active);
}

TEST(DguiGizmo, DrawRejectsACanvasBoundToAnotherWindow) {
    ImGuiContextGuard guard;
    DguiFrameFixture fixture;
    duct::dgui::DguiRuntime runtime;
    auto frameResult = duct::dgui::test::BeginFrame(runtime, fixture.ui);
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();

    ImGui::NewFrame();
    ImGui::SetNextWindowPos(ImVec2{0.0F, 0.0F});
    ImGui::SetNextWindowSize(ImVec2{160.0F, 120.0F});
    ImGui::Begin("DGUI gizmo host");
    auto canvasResult = duct::dgui::DguiCanvas::Create(frame);
    ASSERT_TRUE(canvasResult.IsOk()) << canvasResult.GetError().Message();
    auto canvas = std::move(canvasResult).Unwrap();
    ImGui::End();

    ImGui::SetNextWindowPos(ImVec2{160.0F, 0.0F});
    ImGui::SetNextWindowSize(ImVec2{160.0F, 120.0F});
    ImGui::Begin("DGUI gizmo other");
    auto result = duct::dgui::DrawGizmo(canvas, frame.Context(), ValidGizmoDesc());
    ImGui::End();
    auto ended = frame.End();
    EXPECT_TRUE(ended.IsOk()) << ended.GetError().Message();
    ImGui::Render();

    ASSERT_TRUE(result.IsErr());
    EXPECT_NE(result.GetError().Message().find("bound native window"), std::string_view::npos);
}
