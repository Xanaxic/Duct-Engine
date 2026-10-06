#include "tests/shared/ui_draw_test_support.h"
#include "tests/unit/dgui/dgui_test_frame.h"

#include "engine/core/math/angle.h"
#include "engine/core/math/mat4.h"
#include "engine/core/math/vec3.h"
#include "engine/core/math/vec4.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/dgui/dgui_gizmo.h"

#include <gtest/gtest.h>
#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <optional>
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

[[nodiscard]] auto ValidGizmoDesc() -> duct::dgui::GizmoDesc {
    return duct::dgui::GizmoDesc{
        .view = duct::math::float4x4::Identity(),
        .projection = duct::math::float4x4::Identity(),
        .objectMatrix = duct::math::float4x4::Identity(),
        .viewportRect =
            duct::dgui::Rect{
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
[[nodiscard]] auto ProjectObjectOrigin(const duct::dgui::GizmoDesc& desc) -> ImVec2 {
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
            viewProjection[i * 4 + j] =
                view[i * 4 + 0] * projection[0 * 4 + j] + view[i * 4 + 1] * projection[1 * 4 + j] +
                view[i * 4 + 2] * projection[2 * 4 + j] + view[i * 4 + 3] * projection[3 * 4 + j];
        }
    }
    const float x = desc.objectMatrix.m[3][0];
    const float y = desc.objectMatrix.m[3][1];
    const float z = desc.objectMatrix.m[3][2];
    const float clipX =
        x * viewProjection[0] + y * viewProjection[4] + z * viewProjection[8] + viewProjection[12];
    const float clipY =
        x * viewProjection[1] + y * viewProjection[5] + z * viewProjection[9] + viewProjection[13];
    const float clipW =
        x * viewProjection[3] + y * viewProjection[7] + z * viewProjection[11] + viewProjection[15];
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
    desc.operation = static_cast<duct::dgui::GizmoOperation>(255);
    duct::dgui::Canvas canvas;

    auto result = duct::dgui::DrawGizmo(canvas, duct::dgui::Frame{}.Context(), desc);

    ASSERT_TRUE(result.IsErr());
    EXPECT_NE(result.GetError().Message().find("operation"), std::string_view::npos);
}

TEST(DguiGizmo, MissingContextIsExplicitError) {
    duct::dgui::Canvas canvas;
    auto result = duct::dgui::DrawGizmo(canvas, duct::dgui::Frame{}.Context(), ValidGizmoDesc());

    ASSERT_TRUE(result.IsErr());
    EXPECT_NE(result.GetError().Message().find("Context"), std::string_view::npos);
}

TEST(DguiGizmo, InvalidViewWidgetSizeIsRejected) {
    duct::dgui::ViewGizmoDesc desc{};
    desc.view = duct::math::float4x4::Identity();
    desc.viewportRect = ValidGizmoDesc().viewportRect;
    desc.widgetSize = 0.0F;
    duct::dgui::Canvas canvas;

    auto result = duct::dgui::DrawViewGizmo(canvas, duct::dgui::Frame{}.Context(), desc);

    ASSERT_TRUE(result.IsErr());
    EXPECT_NE(result.GetError().Message().find("widget size"), std::string_view::npos);
}

TEST(DguiGizmo, ValidGizmoUsesTheBoundCanvasDrawList) {
    ImGuiContextGuard guard;
    duct::tests::ui_draw::Context fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    duct::dgui::Runtime runtime;
    auto frameResult = duct::dgui::test::BeginFrame(runtime, fixture.ui);
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();

    ImGui::NewFrame();
    ImGui::SetNextWindowPos(ImVec2{0.0F, 0.0F});
    ImGui::SetNextWindowSize(ImVec2{320.0F, 240.0F});
    ImGui::Begin("DGUI gizmo");
    auto canvasResult = duct::dgui::Canvas::Create(frame);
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

TEST(DguiGizmo, CulledGizmoPreservesViewportAndFollowingChromeClips) {
    ImGuiContextGuard guard;
    duct::tests::ui_draw::Context fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    duct::dgui::Runtime runtime;
    auto frameResult = duct::dgui::test::BeginFrame(runtime, fixture.ui);
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();

    ImGui::NewFrame();
    ImGui::SetNextWindowPos(ImVec2{0.0F, 0.0F});
    ImGui::SetNextWindowSize(ImVec2{320.0F, 240.0F});
    ImGui::Begin("DGUI gizmo clips", nullptr, ImGuiWindowFlags_NoTitleBar);
    auto canvasResult = duct::dgui::Canvas::Create(frame);
    ASSERT_TRUE(canvasResult.IsOk()) << canvasResult.GetError().Message();
    auto canvas = std::move(canvasResult).Unwrap();
    ImDrawList* drawList = ImGui::GetWindowDrawList();
    const auto clipCoordinates = [](const ImVec4& rect) {
        return std::array{rect.x, rect.y, rect.z, rect.w};
    };
    const int originalClipDepth = drawList->_ClipRectStack.Size;
    const auto originalClip = clipCoordinates(drawList->_CmdHeader.ClipRect);

    auto desc = ValidGizmoDesc();
    desc.projection = duct::math::float4x4::TryPerspective(duct::math::DegreesToRadians(60.0F),
                                                           4.0F / 3.0F, 0.1F, 100.0F)
                          .Unwrap();
    // The identity view looks down -Z, so +Z places the selected object behind the camera.
    desc.objectMatrix.m[3][2] = 4.0F;
    desc.viewportRect = {.min = {.x = 20.0F, .y = 20.0F}, .max = {.x = 300.0F, .y = 180.0F}};
    auto clipResult =
        canvas.BeginClipScope({.min = desc.viewportRect.min, .max = desc.viewportRect.max});
    ASSERT_TRUE(clipResult.IsOk()) << clipResult.GetError().Message();
    auto clip = std::move(clipResult).Unwrap();
    const auto viewportClip = clipCoordinates(drawList->_CmdHeader.ClipRect);
    const int firstGizmoVertex = drawList->VtxBuffer.Size;

    auto result = duct::dgui::DrawGizmo(canvas, frame.Context(), desc);
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_FALSE(result.Unwrap().changed);
    EXPECT_FALSE(result.Unwrap().active);
    EXPECT_EQ(drawList->VtxBuffer.Size, firstGizmoVertex);
    EXPECT_EQ(drawList->_ClipRectStack.Size, originalClipDepth + 1);
    EXPECT_EQ(clipCoordinates(drawList->_CmdHeader.ClipRect), viewportClip);

    auto clipEnded = clip.End();
    EXPECT_TRUE(clipEnded.IsOk()) << clipEnded.GetError().Message();
    EXPECT_EQ(drawList->_ClipRectStack.Size, originalClipDepth);
    EXPECT_EQ(clipCoordinates(drawList->_CmdHeader.ClipRect), originalClip);

    // Chrome below the viewport must use the restored window clip, like the product status bar.
    auto chromeDrawn =
        canvas.AddRectFilled({.x = 20.0F, .y = 200.0F}, {.x = 300.0F, .y = 220.0F}, 0xFFFFFFFFU);
    EXPECT_TRUE(chromeDrawn.IsOk()) << chromeDrawn.GetError().Message();
    EXPECT_GT(drawList->CmdBuffer.back().ElemCount, 0U);
    EXPECT_EQ(clipCoordinates(drawList->CmdBuffer.back().ClipRect), originalClip);

    ImGui::End();
    auto ended = frame.End();
    EXPECT_TRUE(ended.IsOk()) << ended.GetError().Message();
    ImGui::Render();
}

TEST(DguiGizmo, VulkanProjectionPlacesTheGizmoAtTheRenderedScreenAnchor) {
    ImGuiContextGuard guard;
    duct::tests::ui_draw::Context fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    duct::dgui::Runtime runtime;
    auto frameResult = duct::dgui::test::BeginFrame(runtime, fixture.ui);
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();

    ImGui::NewFrame();
    ImGui::SetNextWindowPos(ImVec2{0.0F, 0.0F});
    ImGui::SetNextWindowSize(ImVec2{320.0F, 240.0F});
    ImGui::Begin("DGUI gizmo projection");
    auto canvasResult = duct::dgui::Canvas::Create(frame);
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
    duct::tests::ui_draw::Context fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    duct::dgui::Runtime runtime;
    auto frameResult = duct::dgui::test::BeginFrame(runtime, fixture.ui);
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();

    auto desc = ValidGizmoDesc();
    desc.view = duct::math::float4x4::TryLookAt(duct::math::float3{0.0F, 0.0F, 4.0F},
                                                duct::math::float3{0.0F, 0.0F, 0.0F},
                                                duct::math::float3{0.0F, 1.0F, 0.0F})
                    .Unwrap();
    desc.projection = duct::math::float4x4::TryPerspective(duct::math::DegreesToRadians(60.0F),
                                                           320.0F / 240.0F, 0.1F, 100.0F)
                          .Unwrap();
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
    auto canvasResult = duct::dgui::Canvas::Create(frame);
    ASSERT_TRUE(canvasResult.IsOk()) << canvasResult.GetError().Message();
    auto canvas = std::move(canvasResult).Unwrap();

    auto pressed = duct::dgui::DrawGizmo(canvas, frame.Context(), desc);
    ASSERT_TRUE(pressed.IsOk()) << pressed.GetError().Message();

    io.MousePos = ImVec2{origin.x + 48.0F, origin.y};
    ImDrawList* drawList = ImGui::GetWindowDrawList();
    const int firstGizmoVertex = drawList->VtxBuffer.Size;
    auto body = frame.Context().ResolveFont(duct::ui_theme::FontRole::Body);
    auto textColor = frame.Context().ResolveColor(duct::ui_theme::ColorRole::TextSecondary);
    ASSERT_TRUE(body.IsOk());
    ASSERT_TRUE(textColor.IsOk());
    ImGui::PushFont(ImGui::GetFont(), 48.0F);
    auto dragged = duct::dgui::DrawGizmo(canvas, frame.Context(), desc);
    EXPECT_FLOAT_EQ(ImGui::GetFontSize(), 48.0F);
    ImGui::PopFont();
    float textTop = std::numeric_limits<float>::max();
    float textBottom = std::numeric_limits<float>::lowest();
    for (int index = firstGizmoVertex; index < drawList->VtxBuffer.Size; ++index) {
        const auto& vertex = drawList->VtxBuffer[index];
        if (vertex.col == textColor.Unwrap()) {
            textTop = std::min(textTop, vertex.pos.y);
            textBottom = std::max(textBottom, vertex.pos.y);
        }
    }
    EXPECT_GT(textBottom, textTop);
    EXPECT_LE(textBottom - textTop, body.Unwrap().sizePx + 1.0F);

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
    const int atOutput =
        CountVerticesNear(*drawList, firstGizmoVertex, outputOrigin, kOriginRadius);
    const int atInput = CountVerticesNear(*drawList, firstGizmoVertex, inputOrigin, kOriginRadius);
    EXPECT_GT(std::abs(outputDesc.objectMatrix.m[3][0] - inputDesc.objectMatrix.m[3][0]), 0.01F);
    EXPECT_GT(std::abs(outputOrigin.x - inputOrigin.x), 1.0F);
    EXPECT_GT(atOutput, 16);
    EXPECT_GT(atOutput, atInput);
}

TEST(DguiGizmo, TransformOperationsRemainInteractiveWithoutRequestingGlobalMouseCapture) {
    constexpr std::array operations{
        duct::dgui::GizmoOperation::Translate,
        duct::dgui::GizmoOperation::Rotate,
        duct::dgui::GizmoOperation::Scale,
    };
    constexpr std::array dragOffsets{
        ImVec2{32.0F, 0.0F},
        ImVec2{0.0F, 32.0F},
        ImVec2{24.0F, 24.0F},
        ImVec2{-32.0F, 16.0F},
    };
    constexpr std::array hotspotDirections{
        ImVec2{1.0F, 0.0F},  ImVec2{0.707F, 0.707F},   ImVec2{0.0F, 1.0F},  ImVec2{-0.707F, 0.707F},
        ImVec2{-1.0F, 0.0F}, ImVec2{-0.707F, -0.707F}, ImVec2{0.0F, -1.0F}, ImVec2{0.707F, -0.707F},
    };

    for (const auto operation : operations) {
        SCOPED_TRACE(static_cast<int>(operation));
        ImGuiContextGuard guard;
        duct::tests::ui_draw::Context fixture;
        auto fixtureInitialized = fixture.Initialize();
        ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
        duct::dgui::Runtime runtime;
        ImGuiIO& io = ImGui::GetIO();
        auto desc = ValidGizmoDesc();
        desc.view = duct::math::float4x4::TryLookAt(duct::math::float3{0.0F, 0.0F, 4.0F},
                                                    duct::math::float3{0.0F, 0.0F, 0.0F},
                                                    duct::math::float3{0.0F, 1.0F, 0.0F})
                        .Unwrap();
        desc.projection = duct::math::float4x4::TryPerspective(duct::math::DegreesToRadians(60.0F),
                                                               320.0F / 240.0F, 0.1F, 100.0F)
                              .Unwrap();
        desc.operation = operation;
        desc.activationAllowed = true;
        const ImVec2 origin = ProjectObjectOrigin(desc);

        auto hoverFrameResult = duct::dgui::test::BeginFrame(runtime, fixture.ui);
        ASSERT_TRUE(hoverFrameResult.IsOk()) << hoverFrameResult.GetError().Message();
        auto hoverFrame = std::move(hoverFrameResult).Unwrap();
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
        ImGui::NewFrame();
        ImGui::SetNextWindowPos(ImVec2{0.0F, 0.0F});
        ImGui::SetNextWindowSize(ImVec2{320.0F, 240.0F});
        ImGui::Begin("DGUI gizmo ownership hover", nullptr,
                     ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs |
                         ImGuiWindowFlags_NoSavedSettings);
        auto hoverCanvasResult = duct::dgui::Canvas::Create(hoverFrame);
        ASSERT_TRUE(hoverCanvasResult.IsOk()) << hoverCanvasResult.GetError().Message();
        auto hoverCanvas = std::move(hoverCanvasResult).Unwrap();
        const int captureRequestBeforeHover = GImGui->WantCaptureMouseNextFrame;
        std::optional<ImVec2> hotspot;
        const float firstRadius = operation == duct::dgui::GizmoOperation::Rotate ? 16.0F : 0.0F;
        for (float radius = firstRadius; radius <= 96.0F && !hotspot.has_value(); radius += 8.0F) {
            for (const auto direction : hotspotDirections) {
                io.MousePos =
                    ImVec2{origin.x + direction.x * radius, origin.y + direction.y * radius};
                auto hovered = duct::dgui::DrawGizmo(hoverCanvas, hoverFrame.Context(), desc);
                ASSERT_TRUE(hovered.IsOk()) << hovered.GetError().Message();
                if (hovered.Unwrap().hovered) {
                    hotspot = io.MousePos;
                    break;
                }
                if (radius == 0.0F) {
                    break;
                }
            }
        }
        ASSERT_TRUE(hotspot.has_value());
        SCOPED_TRACE(::testing::Message() << "hotspot=" << hotspot->x << "," << hotspot->y
                                          << " origin=" << origin.x << "," << origin.y);
        EXPECT_EQ(GImGui->WantCaptureMouseNextFrame, captureRequestBeforeHover);
        ImGui::End();
        EXPECT_TRUE(hoverFrame.End().IsOk());
        ImGui::Render();

        auto activeFrameResult = duct::dgui::test::BeginFrame(runtime, fixture.ui);
        ASSERT_TRUE(activeFrameResult.IsOk()) << activeFrameResult.GetError().Message();
        auto activeFrame = std::move(activeFrameResult).Unwrap();
        io.AddMousePosEvent(hotspot->x, hotspot->y);
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
        ImGui::NewFrame();
        ImGui::SetNextWindowPos(ImVec2{0.0F, 0.0F});
        ImGui::SetNextWindowSize(ImVec2{320.0F, 240.0F});
        ImGui::Begin("DGUI gizmo ownership active", nullptr,
                     ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs |
                         ImGuiWindowFlags_NoSavedSettings);
        auto activeCanvasResult = duct::dgui::Canvas::Create(activeFrame);
        ASSERT_TRUE(activeCanvasResult.IsOk()) << activeCanvasResult.GetError().Message();
        auto activeCanvas = std::move(activeCanvasResult).Unwrap();
        const int captureRequestBeforeActivation = GImGui->WantCaptureMouseNextFrame;
        auto activated = duct::dgui::DrawGizmo(activeCanvas, activeFrame.Context(), desc);
        ASSERT_TRUE(activated.IsOk()) << activated.GetError().Message();
        EXPECT_TRUE(activated.Unwrap().active);
        EXPECT_EQ(GImGui->WantCaptureMouseNextFrame, captureRequestBeforeActivation);
        ImGui::End();
        EXPECT_TRUE(activeFrame.End().IsOk());
        ImGui::Render();

        bool changed = false;
        for (const auto offset : dragOffsets) {
            auto dragFrameResult = duct::dgui::test::BeginFrame(runtime, fixture.ui);
            ASSERT_TRUE(dragFrameResult.IsOk()) << dragFrameResult.GetError().Message();
            auto dragFrame = std::move(dragFrameResult).Unwrap();
            io.AddMousePosEvent(hotspot->x + offset.x, hotspot->y + offset.y);
            ImGui::NewFrame();
            ImGui::SetNextWindowPos(ImVec2{0.0F, 0.0F});
            ImGui::SetNextWindowSize(ImVec2{320.0F, 240.0F});
            ImGui::Begin("DGUI gizmo ownership active", nullptr,
                         ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs |
                             ImGuiWindowFlags_NoSavedSettings);
            auto dragCanvasResult = duct::dgui::Canvas::Create(dragFrame);
            ASSERT_TRUE(dragCanvasResult.IsOk()) << dragCanvasResult.GetError().Message();
            auto dragCanvas = std::move(dragCanvasResult).Unwrap();
            const int captureRequestBeforeDrag = GImGui->WantCaptureMouseNextFrame;
            auto dragged = duct::dgui::DrawGizmo(dragCanvas, dragFrame.Context(), desc);
            ASSERT_TRUE(dragged.IsOk()) << dragged.GetError().Message();
            EXPECT_TRUE(dragged.Unwrap().active);
            EXPECT_EQ(GImGui->WantCaptureMouseNextFrame, captureRequestBeforeDrag);
            if (dragged.Unwrap().changed) {
                changed = true;
                desc.objectMatrix = dragged.Unwrap().objectMatrix;
            }
            ImGui::End();
            EXPECT_TRUE(dragFrame.End().IsOk());
            ImGui::Render();
        }
        EXPECT_TRUE(changed);

        auto releaseFrameResult = duct::dgui::test::BeginFrame(runtime, fixture.ui);
        ASSERT_TRUE(releaseFrameResult.IsOk()) << releaseFrameResult.GetError().Message();
        auto releaseFrame = std::move(releaseFrameResult).Unwrap();
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
        ImGui::NewFrame();
        ImGui::SetNextWindowPos(ImVec2{0.0F, 0.0F});
        ImGui::SetNextWindowSize(ImVec2{320.0F, 240.0F});
        ImGui::Begin("DGUI gizmo ownership active", nullptr,
                     ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs |
                         ImGuiWindowFlags_NoSavedSettings);
        auto releaseCanvasResult = duct::dgui::Canvas::Create(releaseFrame);
        ASSERT_TRUE(releaseCanvasResult.IsOk()) << releaseCanvasResult.GetError().Message();
        auto releaseCanvas = std::move(releaseCanvasResult).Unwrap();
        auto released = duct::dgui::DrawGizmo(releaseCanvas, releaseFrame.Context(), desc);
        ASSERT_TRUE(released.IsOk()) << released.GetError().Message();
        EXPECT_FALSE(released.Unwrap().active);
        ImGui::End();
        EXPECT_TRUE(releaseFrame.End().IsOk());
        ImGui::Render();
    }
}

TEST(DguiGizmo, ActivationRequiresExplicitPermission) {
    ImGuiContextGuard guard;
    duct::tests::ui_draw::Context fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    duct::dgui::Runtime runtime;
    auto frameResult = duct::dgui::test::BeginFrame(runtime, fixture.ui);
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();

    auto desc = ValidGizmoDesc();
    desc.view = duct::math::float4x4::TryLookAt(duct::math::float3{0.0F, 0.0F, 4.0F},
                                                duct::math::float3{0.0F, 0.0F, 0.0F},
                                                duct::math::float3{0.0F, 1.0F, 0.0F})
                    .Unwrap();
    desc.projection = duct::math::float4x4::TryPerspective(duct::math::DegreesToRadians(60.0F),
                                                           320.0F / 240.0F, 0.1F, 100.0F)
                          .Unwrap();
    desc.activationAllowed = false;
    const ImVec2 origin = ProjectObjectOrigin(desc);
    ImGuiIO& io = ImGui::GetIO();
    io.MousePos = origin;
    io.MouseDown[0] = true;

    ImGui::NewFrame();
    ImGui::SetNextWindowPos(ImVec2{0.0F, 0.0F});
    ImGui::SetNextWindowSize(ImVec2{320.0F, 240.0F});
    ImGui::Begin("DGUI gizmo activation denied");
    auto canvasResult = duct::dgui::Canvas::Create(frame);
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

TEST(DguiGizmo, ExplicitActivationIgnoresPriorItemHover) {
    ImGuiContextGuard guard;
    duct::tests::ui_draw::Context fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    duct::dgui::Runtime runtime;
    ImGuiIO& io = ImGui::GetIO();
    auto desc = ValidGizmoDesc();
    desc.view = duct::math::float4x4::TryLookAt(duct::math::float3{0.0F, 0.0F, 4.0F},
                                                duct::math::float3{0.0F, 0.0F, 0.0F},
                                                duct::math::float3{0.0F, 1.0F, 0.0F})
                    .Unwrap();
    desc.projection = duct::math::float4x4::TryPerspective(duct::math::DegreesToRadians(60.0F),
                                                           320.0F / 240.0F, 0.1F, 100.0F)
                          .Unwrap();
    desc.activationAllowed = true;
    const ImVec2 origin = ProjectObjectOrigin(desc);

    // Frame 1: the pointer rests on a full-window button in the viewport window, exactly where the
    // gizmo will sit. A fresh ImGui context does not register hover until its second frame, so
    // repeat the same window once to establish it.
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

    // Frame 2: slide-click on the gizmo handle in the same window in the same frame. Prior item
    // hover must not override explicit activation permission. The background button is not
    // submitted this frame, so no item becomes active.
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
    auto canvasResult = duct::dgui::Canvas::Create(frame);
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
    duct::tests::ui_draw::Context fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    duct::dgui::Runtime runtime;
    ImGuiIO& io = ImGui::GetIO();
    auto desc = ValidGizmoDesc();
    desc.view = duct::math::float4x4::TryLookAt(duct::math::float3{0.0F, 0.0F, 4.0F},
                                                duct::math::float3{0.0F, 0.0F, 0.0F},
                                                duct::math::float3{0.0F, 1.0F, 0.0F})
                    .Unwrap();
    desc.projection = duct::math::float4x4::TryPerspective(duct::math::DegreesToRadians(60.0F),
                                                           320.0F / 240.0F, 0.1F, 100.0F)
                          .Unwrap();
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
    auto hoverCanvasResult = duct::dgui::Canvas::Create(hoverFrame);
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
    auto clickCanvasResult = duct::dgui::Canvas::Create(clickFrame);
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
    duct::tests::ui_draw::Context fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    duct::dgui::Runtime runtime;
    auto frameResult = duct::dgui::test::BeginFrame(runtime, fixture.ui);
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();

    ImGui::NewFrame();
    ImGui::SetNextWindowPos(ImVec2{0.0F, 0.0F});
    ImGui::SetNextWindowSize(ImVec2{160.0F, 120.0F});
    ImGui::Begin("DGUI gizmo host");
    auto canvasResult = duct::dgui::Canvas::Create(frame);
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
