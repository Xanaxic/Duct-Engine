#pragma once

#include "engine/core/error/result.h"

#include <cstdint>
#include <memory>

namespace duct::app {
struct EngineContext;
class StartupGateWriter;
} // namespace duct::app

namespace duct::dgui {
class DguiContext;
} // namespace duct::dgui

namespace duct::editor_framework {
class EditorCommandRegistry;
class EditorDocumentRegistry;
class EditorInputSystem;
class EditorLayoutManager;
class EditorMenuRegistry;
class EditorReflectionContext;
struct EditContext;
} // namespace duct::editor_framework

namespace duct::editor_widgets {
struct EditorViewportRect;
} // namespace duct::editor_widgets

namespace duct::platform {
class Input;
} // namespace duct::platform

namespace duct::scene {
class SceneWorld;
} // namespace duct::scene

namespace duct::editor {

class EditorCommandRouter;
class EditorDocumentController;
struct EditorProjectSession;
struct EditorSceneBinding;
class EditorToolManager;
struct EditorViewportCameraTuning;
class EditorViewportController;

// Product-domain owner for the live Editor session. The application still owns
// the SceneWorld lifetime; this session owns the active scene binding and every
// editor service that projects or mutates that world. It never draws UI.
class EditorDomainSession final {
  public:
    EditorDomainSession() noexcept;
    ~EditorDomainSession();

    EditorDomainSession(const EditorDomainSession&) = delete;
    auto operator=(const EditorDomainSession&) -> EditorDomainSession& = delete;
    EditorDomainSession(EditorDomainSession&&) noexcept;
    auto operator=(EditorDomainSession&&) noexcept -> EditorDomainSession&;

    [[nodiscard]] auto Initialize(app::EngineContext& engine,
                                  editor_framework::EditorLayoutManager& layout,
                                  app::StartupGateWriter* startupGates = nullptr) -> Result<void>;
    [[nodiscard]] auto Validate() const -> Result<void>;
    void Shutdown() noexcept;

    [[nodiscard]] auto BeginFrame(scene::SceneWorld& sceneWorld) -> Result<std::uint64_t>;
    [[nodiscard]] auto EndFrame() -> Result<void>;
    [[nodiscard]] auto AbortFrame() -> Result<void>;
    [[nodiscard]] auto FrameSerial() const noexcept -> std::uint64_t;
    [[nodiscard]] auto IsFrameActive() const noexcept -> bool;

    [[nodiscard]] auto TickViewportNavigation(const platform::Input& input, float deltaSeconds,
                                              bool viewportHovered, bool wantsTextInput)
        -> Result<void>;
    [[nodiscard]] auto TickViewportTools(const editor_widgets::EditorViewportRect& viewportRect,
                                         const dgui::DguiContext& dguiContext, float deltaSeconds)
        -> Result<void>;

    [[nodiscard]] auto Reflection() noexcept -> editor_framework::EditorReflectionContext*;
    [[nodiscard]] auto Reflection() const noexcept
        -> const editor_framework::EditorReflectionContext*;
    [[nodiscard]] auto EditContext() noexcept -> editor_framework::EditContext&;
    [[nodiscard]] auto EditContext() const noexcept -> const editor_framework::EditContext&;
    [[nodiscard]] auto Documents() noexcept -> editor_framework::EditorDocumentRegistry&;
    [[nodiscard]] auto Documents() const noexcept
        -> const editor_framework::EditorDocumentRegistry&;
    [[nodiscard]] auto DocumentController() noexcept -> EditorDocumentController&;
    [[nodiscard]] auto DocumentController() const noexcept -> const EditorDocumentController&;
    [[nodiscard]] auto ProjectSession() noexcept -> EditorProjectSession&;
    [[nodiscard]] auto ProjectSession() const noexcept -> const EditorProjectSession&;
    [[nodiscard]] auto SceneBinding() noexcept -> EditorSceneBinding&;
    [[nodiscard]] auto SceneBinding() const noexcept -> const EditorSceneBinding&;
    [[nodiscard]] auto Commands() noexcept -> editor_framework::EditorCommandRegistry&;
    [[nodiscard]] auto Menus() noexcept -> editor_framework::EditorMenuRegistry&;
    [[nodiscard]] auto CommandRouter() noexcept -> EditorCommandRouter&;
    [[nodiscard]] auto InputSystem() noexcept -> editor_framework::EditorInputSystem*;
    [[nodiscard]] auto Tools() noexcept -> EditorToolManager&;
    [[nodiscard]] auto Tools() const noexcept -> const EditorToolManager&;
    [[nodiscard]] auto Viewport() noexcept -> EditorViewportController&;
    [[nodiscard]] auto Viewport() const noexcept -> const EditorViewportController&;
    [[nodiscard]] auto CameraTuning() noexcept -> EditorViewportCameraTuning&;
    [[nodiscard]] auto CameraTuning() const noexcept -> const EditorViewportCameraTuning&;
    [[nodiscard]] auto SceneWorld() noexcept -> scene::SceneWorld*;
    [[nodiscard]] auto SceneWorld() const noexcept -> const scene::SceneWorld*;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace duct::editor
