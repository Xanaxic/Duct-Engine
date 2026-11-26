#pragma once

#include "engine/core/config/engine_config.h"
#include "engine/core/config/project_config.h"
#include "engine/ui/editor_surfaces/editor_settings_surface.h"

#include <functional>

namespace duct::editor {

class SettingsSession;
class SceneDocument;
struct ViewportCameraTuning;

inline constexpr std::string_view kProjectSettingsCommand = "duct.command.file.project_settings";
inline constexpr std::string_view kPreferencesCommand = "duct.command.edit.preferences";
inline constexpr std::string_view kOpenPreferencesAction = "duct.action.open_preferences";

[[nodiscard]] auto SettingsPageForCommand(std::string_view name) -> std::optional<settings::Page>;

// The RenderPath commits project rendering and owns the hot AA route. The actual startup
// presentation is immutable for this session, independent of subsequent manifest/config edits.
struct ProjectRenderingSettings {
    config::RenderingConfig current{};
    config::RenderingBackend runningBackend = config::RenderingBackend::Vulkan;
    std::string startupVSyncRequest = "mailbox";
    std::string runningVSync = "mailbox";
    std::function<Result<void>(const config::RenderingConfig&)> update;
};

class ProductSettings {
  public:
    ProductSettings() = default;
    ProductSettings(const config::Project* project, ProjectRenderingSettings rendering);

    void Open(std::optional<settings::Page> page = {});
    [[nodiscard]] auto Commit(settings::DrawResult result, SettingsSession& preferences,
                              ViewportCameraTuning& camera, SceneDocument* sceneDocument = nullptr)
        -> Result<void>;
    [[nodiscard]] auto ProjectFields(const SettingsSession& preferences,
                                     const ViewportCameraTuning& camera,
                                     SceneDocument* sceneDocument = nullptr) const
        -> std::vector<settings::FieldModel>;
    [[nodiscard]] auto Model(std::span<const settings::FieldModel> fields,
                             const SettingsSession& preferences,
                             const ViewportCameraTuning& camera) const -> settings::Model;
    [[nodiscard]] auto IsOpen() const -> bool { return open_; }
    [[nodiscard]] auto View() const -> const settings::ViewState& { return view_; }
    [[nodiscard]] auto ProjectName() const -> std::string_view;

  private:
    [[nodiscard]] auto Apply(const settings::Change& change, SettingsSession& preferences,
                             ViewportCameraTuning& camera, SceneDocument* sceneDocument)
        -> Result<void>;
    std::optional<config::Project> project_;
    ProjectRenderingSettings rendering_;
    settings::Page page_ = settings::Page::General;
    settings::ViewState view_;
    bool open_ = false;
};

} // namespace duct::editor
