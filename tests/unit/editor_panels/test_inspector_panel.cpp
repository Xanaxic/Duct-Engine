#include "engine/ui/editor_panels/inspector_panel.h"

#include "engine/core/reflection/type_registry.h"
#include "engine/ecs/world.h"
#include "engine/scene/scene_world.h"
#include "engine/ui/editor_framework/edit_context.h"
#include "engine/ui/editor_framework/editor_reflection_context.h"

#include <imgui.h>

#include <cstdint>
#include <gtest/gtest.h>
#include <utility>

namespace {

class ImGuiFrameFixture {
  public:
    ImGuiFrameFixture() {
        context_ = ImGui::CreateContext();
        ImGui::SetCurrentContext(context_);

        ImGuiIO& io = ImGui::GetIO();
        io.DisplaySize = ImVec2(320.0F, 240.0F);
        io.DeltaTime = 1.0F / 60.0F;
        io.Fonts->AddFontDefault();

        unsigned char* pixels = nullptr;
        int width = 0;
        int height = 0;
        io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);

        ImGui::NewFrame();
        frameOpen_ = true;
    }

    ImGuiFrameFixture(const ImGuiFrameFixture&) = delete;
    auto operator=(const ImGuiFrameFixture&) -> ImGuiFrameFixture& = delete;

    ~ImGuiFrameFixture() {
        ImGui::SetCurrentContext(context_);
        if (frameOpen_) {
            ImGui::EndFrame();
        }
        ImGui::DestroyContext(context_);
    }

  private:
    ImGuiContext* context_ = nullptr;
    bool frameOpen_ = false;
};

[[nodiscard]] auto MakeMissingAccessorDesc() -> duct::core::ComponentTypeDesc {
    duct::core::ComponentTypeDesc desc;
    desc.typeHash = duct::core::StableTypeHash("tests::MissingAccessorComponent");
    desc.typeName = "tests::MissingAccessorComponent";
    desc.hasStableTypeName = true;
    desc.size = sizeof(std::uint32_t);
    desc.alignment = alignof(std::uint32_t);
    return desc;
}

TEST(InspectorPanel, ReturnsErrWhenReflectedComponentHasNoAccessor) {
    auto reflectionResult = duct::editor_framework::EditorReflectionContext::Create();
    ASSERT_TRUE(reflectionResult.IsOk()) << reflectionResult.GetMessage();
    auto reflection = std::move(reflectionResult).Unwrap();
    ASSERT_TRUE(reflection.Types().RegisterComponent(MakeMissingAccessorDesc()).IsOk());

    duct::ecs::World world;
    duct::scene::SceneWorld sceneWorld(world);
    auto entity = sceneWorld.CreateEntity();
    ASSERT_TRUE(entity.IsOk()) << entity.GetMessage();

    duct::editor_framework::EditContext editContext;
    editContext.sceneWorld = &sceneWorld;
    editContext.selection.SelectSingle(entity.Unwrap());
    duct::editor::InspectorPanel panel;
    ImGuiFrameFixture imgui;
    (void)imgui;

    auto result = panel.Draw(editContext, reflection);
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::ComponentTypeNotFound);
}

TEST(InspectorPanel, ClearsStaleSelectedEntity) {
    auto reflectionResult = duct::editor_framework::EditorReflectionContext::Create();
    ASSERT_TRUE(reflectionResult.IsOk()) << reflectionResult.GetMessage();
    auto reflection = std::move(reflectionResult).Unwrap();

    duct::ecs::World world;
    duct::scene::SceneWorld sceneWorld(world);
    auto entity = sceneWorld.CreateEntity();
    ASSERT_TRUE(entity.IsOk()) << entity.GetMessage();
    ASSERT_TRUE(sceneWorld.DestroyEntity(entity.Unwrap()).IsOk());

    duct::editor_framework::EditContext editContext;
    editContext.sceneWorld = &sceneWorld;
    editContext.selection.SelectSingle(entity.Unwrap());
    duct::editor::InspectorPanel panel;
    ImGuiFrameFixture imgui;
    (void)imgui;

    auto result = panel.Draw(editContext, reflection);
    ASSERT_TRUE(result.IsOk()) << result.GetMessage();
    EXPECT_FALSE(editContext.selection.HasSelection());
    EXPECT_TRUE(editContext.selection.selected.empty());
}

} // namespace
