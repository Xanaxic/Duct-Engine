#pragma once

#include "engine/application/render_path.h"
#include "engine/core/error/result.h"
#include "engine/ui/editor_framework/edit_context.h"
#include "engine/ui/editor_framework/editor_texture_id.h"
#include "engine/ui/imgui_theme/imgui_theme.h"

#include <cstdint>
#include <memory>

namespace duct::app {
struct EngineContext;
class ScenePreviewRenderPath;
} // namespace duct::app

namespace duct::platform {
struct Event;
} // namespace duct::platform

namespace duct::editor_framework {
class EditorReflectionContext;
class EditorLayoutManager;
} // namespace duct::editor_framework

namespace duct::editor {

class EditorProjectSession;
class EditorDocumentRegistry;
class EditorPanelRegistry;
class EditorMenuRegistry;
class EditorCommandRegistry;
class EditorInputSystem;
class EditorToolManager;

struct EditorServices {
    EditorProjectSession* projectSession = nullptr;
    EditorDocumentRegistry* documents = nullptr;
    EditorPanelRegistry* panels = nullptr;
    EditorMenuRegistry* menus = nullptr;
    EditorCommandRegistry* commands = nullptr;
    editor_framework::EditorLayoutManager* layout = nullptr;
    EditorInputSystem* input = nullptr;
    EditorToolManager* tools = nullptr;
    imgui_theme::EditorThemeRuntimeStore* theme = nullptr;
    editor_framework::EditorReflectionContext* reflection = nullptr;
    editor_framework::EditContext* editContext = nullptr;
};

struct EditorHostDesc {
    imgui_theme::EditorThemeId themeId = imgui_theme::EditorThemeId::DuctIndustrialGraphite;
    float dpiScale = 1.0F;
};

struct EditorFrameDesc {
    app::ScenePreviewRenderPath* scenePreview = nullptr;
    imgui_theme::IEditorFontResolver* fontResolver = nullptr;
    float dpiScale = 1.0F;
};

struct EditorDrawContext {
    app::ScenePreviewRenderPath* scenePreview = nullptr;
    editor_framework::EditorTextureId viewportTexture{};
    bool viewportTextureAvailable = false;
};

struct EditorInputCaptureState {
    bool imguiInitialized = false;
    bool wantCaptureMouse = false;
    bool wantCaptureKeyboard = false;
};

class EditorHost {
  public:
    EditorHost() noexcept;
    ~EditorHost();

    EditorHost(const EditorHost&) = delete;
    auto operator=(const EditorHost&) -> EditorHost& = delete;
    EditorHost(EditorHost&&) noexcept;
    auto operator=(EditorHost&&) noexcept -> EditorHost&;

    [[nodiscard]] auto Initialize(app::EngineContext& engine, const EditorHostDesc& desc)
        -> Result<void>;

    [[nodiscard]] auto BeginEditorFrame(app::EngineContext& engine, const EditorFrameDesc& frame)
        -> Result<void>;

    [[nodiscard]] auto Draw(app::EngineContext& engine, EditorDrawContext& drawContext)
        -> Result<void>;

    [[nodiscard]] auto EndEditorFrame(app::EngineContext& engine) -> Result<void>;

    [[nodiscard]] auto HandleEvent(app::EngineContext& engine, const platform::Event& event)
        -> Result<app::EventRouteResult>;

    void Shutdown(app::EngineContext& engine) noexcept;

    void SetInputCaptureState(EditorInputCaptureState state) noexcept;

    [[nodiscard]] auto Services() noexcept -> EditorServices;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace duct::editor
