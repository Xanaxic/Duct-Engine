#include "engine/ui/editor_panels/inspector_panel.h"

#include "engine/core/reflection/type_registry.h"
#include "engine/ecs/world.h"
#include "engine/scene/scene_world.h"
#include "engine/ui/editor_framework/edit_context.h"
#include "engine/ui/editor_framework/editor_reflection_context.h"
#include "engine/ui/editor_panels/property_writeback.h"

#include <imgui.h>

#include <array>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <gtest/gtest.h>
#include <iterator>
#include <string>
#include <utility>
#include <vector>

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
    editContext.selection.selected = entity.Unwrap();
    duct::editor::InspectorPanel panel;
    ImGuiFrameFixture imgui;
    (void)imgui;

    auto result = panel.Draw(editContext, reflection);
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::ComponentTypeNotFound);
}

TEST(InspectorPanel, ReturnsErrForStaleSelectedEntity) {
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
    editContext.selection.selected = entity.Unwrap();
    duct::editor::InspectorPanel panel;
    ImGuiFrameFixture imgui;
    (void)imgui;

    auto result = panel.Draw(editContext, reflection);
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::EntityNotFound);
}

TEST(EditorWriteBinaryFile, CreatesParentDirsAndRoundTripsBytes) {
    namespace fs = std::filesystem;

    const fs::path dir = fs::temp_directory_path() / "duct_wbf_test" / "nested";
    const fs::path file = dir / "scene.bin";
    std::error_code ec;
    fs::remove_all(dir.parent_path(), ec);

    const std::array<std::byte, 4> payload{std::byte{0xDE}, std::byte{0xAD}, std::byte{0xBE},
                                           std::byte{0xEF}};
    auto wrote = duct::editor::WriteBinaryFile(file, payload);
    ASSERT_TRUE(wrote.IsOk()) << wrote.GetMessage();
    ASSERT_TRUE(fs::exists(file));

    std::ifstream in(file, std::ios::binary);
    std::vector<char> readBack((std::istreambuf_iterator<char>(in)),
                               std::istreambuf_iterator<char>());
    ASSERT_EQ(readBack.size(), payload.size());
    EXPECT_EQ(static_cast<unsigned char>(readBack[0]), 0xDEu);
    EXPECT_EQ(static_cast<unsigned char>(readBack[3]), 0xEFu);

    fs::remove_all(dir.parent_path(), ec);
}

TEST(EditorWriteBinaryFile, OverwritingExistingDirIsNotAnError) {
    namespace fs = std::filesystem;

    const fs::path file = fs::temp_directory_path() / "duct_wbf_existing.bin";
    const std::array<std::byte, 1> payload{std::byte{0x01}};
    auto wrote = duct::editor::WriteBinaryFile(file, payload);
    EXPECT_TRUE(wrote.IsOk()) << wrote.GetMessage();

    std::error_code ec;
    fs::remove(file, ec);
}

TEST(EditorWriteBinaryFile, UnopenablePathReturnsInvalidPath) {
    namespace fs = std::filesystem;

    const fs::path blocker = fs::temp_directory_path() / "duct_wbf_blocker.bin";
    {
        std::ofstream(blocker, std::ios::binary).put('x');
    }
    const fs::path bad = blocker / "child.bin";
    const std::array<std::byte, 1> payload{std::byte{0x02}};
    auto wrote = duct::editor::WriteBinaryFile(bad, payload);
    ASSERT_TRUE(wrote.IsErr());
    EXPECT_EQ(wrote.GetError(), duct::ErrorCode::InvalidPath);

    std::error_code ec;
    fs::remove(blocker, ec);
}

} // namespace
