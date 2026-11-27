#include "editor_product_settings.h"

#include "editor-app/app/bootstrap/editor_settings_session.h"
#include "editor-app/app/workbench/document/editor_scene_document.h"
#include "engine/core/error/assert.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/io/path_codec.h"
#include "engine/scene/scene_world.h"
#include "engine/ui/editor_framework/editor_command.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <utility>

namespace duct::editor {
namespace {

using namespace settings;
using Option = editor_widgets::SelectOptionDesc;
using Backend = config::RenderingBackend;
using Aa = config::AntiAliasingMode;
using Scale = ui_runtime::UserScale;

constexpr std::array kAaOptions{Option{{"settings.aa.off"}, "Off"},
                                Option{{"settings.aa.taa"}, "TAA"}};
constexpr std::array kVsyncOptions{Option{{"off"}, "Off"}, Option{{"on"}, "On"},
                                   Option{{"mailbox"}, "Mailbox"},
                                   Option{{"adaptive"}, "Adaptive"}};
#if defined(_WIN32)
constexpr bool kD3D12Available = true;
#else
constexpr bool kD3D12Available = false;
#endif
constexpr std::array kBackendOptions{
    Option{{"vulkan"}, "Vulkan"},
    Option{.id = {"d3d12"}, .label = "D3D12", .disabled = !kD3D12Available}};
constexpr std::array kScaleOptions{Option{{"100"}, "100%"}, Option{{"125"}, "125%"},
                                   Option{{"150"}, "150%"}};
constexpr std::array kLightmapQualities{Option{{"preview"}, "Preview"}, Option{{"final"}, "Final"}};
const config::RenderingConfig kRenderingDefaults{};
constexpr ViewportCameraTuning kCameraDefaults{};
constexpr auto kScaleDefault = Scale::Percent100;
constexpr scene::LightmapBakeSettings kLightmapDefaults{};

auto SceneWorld(editor_framework::ICommandContext& context) -> scene::World& {
    return static_cast<editor_documents::SceneCommandContext&>(context).World();
}

class SetLightmapBakeSettings final : public editor_framework::ICommand {
  public:
    SetLightmapBakeSettings(scene::LightmapBakeSettings before, scene::LightmapBakeSettings after)
        : before_(before), after_(after) {}
    auto Apply(editor_framework::ICommandContext& context) -> Result<void> override {
        return SceneWorld(context).SetLightmapBakeSettings(after_);
    }
    auto Revert(editor_framework::ICommandContext& context) -> Result<void> override {
        return SceneWorld(context).SetLightmapBakeSettings(before_);
    }
    auto Label() const -> std::string_view override { return "Lightmap Bake Settings"; }

  private:
    scene::LightmapBakeSettings before_;
    scene::LightmapBakeSettings after_;
};

struct CameraField {
    Field field;
    std::string_view label;
    float ViewportCameraTuning::* member;
    float step;
    int precision;
    std::string_view suffix;
};
constexpr std::array kCameraFields{
    CameraField{Field::MoveSpeed, "Move Speed", &ViewportCameraTuning::moveSpeed, 0.1F, 2, " m/s"},
    CameraField{Field::BoostMultiplier, "Boost Multiplier", &ViewportCameraTuning::boostMultiplier,
                0.1F, 2, " ×"},
    CameraField{Field::MouseSensitivity, "Mouse Sensitivity",
                &ViewportCameraTuning::mouseSensitivity, 0.0001F, 4, " rad/px"},
    CameraField{Field::WheelMultiplier, "Wheel Multiplier",
                &ViewportCameraTuning::speedAdjustFactor, 0.01F, 2, " ×"},
    CameraField{Field::MinMoveSpeed, "Min Move Speed", &ViewportCameraTuning::minMoveSpeed, 0.01F,
                2, " m/s"},
    CameraField{Field::MaxMoveSpeed, "Max Move Speed", &ViewportCameraTuning::maxMoveSpeed, 1.0F, 2,
                " m/s"},
};

auto ToPathLabel(const std::filesystem::path& path) -> std::string {
    auto text = io::PathToGenericUtf8(path);
    return text.IsOk() ? std::move(text).Unwrap() : std::string{};
}

auto VSyncIndex(std::string_view value) -> std::size_t {
    const auto it = std::ranges::find_if(
        kVsyncOptions, [&](const Option& option) { return option.id.value == value; });
    return it == kVsyncOptions.end() ? 2 : static_cast<std::size_t>(it - kVsyncOptions.begin());
}

auto RenderingChanged(const config::RenderingConfig& value) -> bool {
    return value.antiAliasing != kRenderingDefaults.antiAliasing ||
           value.taaSharpness != kRenderingDefaults.taaSharpness ||
           value.textureMipBias != kRenderingDefaults.textureMipBias ||
           value.vsync != kRenderingDefaults.vsync || value.backend != kRenderingDefaults.backend;
}

auto CameraBounds(Field field, const ViewportCameraTuning& tuning)
    -> std::pair<float, std::optional<float>> {
    const float positive = std::numeric_limits<float>::min();
    switch (field) {
    case Field::MoveSpeed:
        return {tuning.minMoveSpeed, tuning.maxMoveSpeed};
    case Field::BoostMultiplier:
        return {1.0F, std::nullopt};
    case Field::WheelMultiplier:
        return {std::nextafter(1.0F, 2.0F), std::nullopt};
    case Field::MinMoveSpeed:
        return {positive, std::nextafter(tuning.maxMoveSpeed, 0.0F)};
    case Field::MaxMoveSpeed:
        return {std::nextafter(tuning.minMoveSpeed, std::numeric_limits<float>::infinity()),
                std::nullopt};
    default:
        return {positive, std::nullopt};
    }
}

auto PageFor(Field field) -> Page {
    if (field <= Field::Backend)
        return Page::Rendering;
    if (field <= Field::EngineConfig || field >= Field::LightmapDensity)
        return Page::Project;
    if (field == Field::UiScale)
        return Page::General;
    return Page::Viewport;
}

auto InvalidSetting(std::string_view message) -> Result<void> {
    return Result<void>::Err(ErrorCode::InvalidData, std::string(message), ErrorSubsystem::Editor);
}

} // namespace

auto SettingsPageForCommand(std::string_view name) -> std::optional<Page> {
    if (name == kProjectSettingsCommand)
        return Page::Rendering;
    if (name == kPreferencesCommand)
        return Page::General;
    return {};
}

ProductSettings::ProductSettings(const config::Project* project, ProjectRenderingSettings rendering)
    : project_(project ? std::optional{*project} : std::nullopt), rendering_(std::move(rendering)) {
}

void ProductSettings::Open(std::optional<Page> page) {
    if (open_)
        return;
    open_ = true;
    page_ = page.value_or(page_);
    view_ = {};
}

auto ProductSettings::ProjectName() const -> std::string_view {
    return project_ ? std::string_view{project_->name} : std::string_view{};
}

auto ProductSettings::ProjectFields(const SettingsSession& preferences,
                                    const ViewportCameraTuning& camera,
                                    SceneDocument* sceneDocument) const -> std::vector<FieldModel> {
    const auto& rendering = rendering_.current;
    std::vector<FieldModel> rows{
        {Field::AntiAliasing, Page::Rendering, "Anti-Aliasing", "Anti-Aliasing",
         Choice{kAaOptions, static_cast<std::size_t>(rendering.antiAliasing), true},
         rendering.antiAliasing != kRenderingDefaults.antiAliasing},
    };
    if (rendering.antiAliasing == Aa::TAA) {
        rows.push_back({Field::TaaSharpness, Page::Rendering, "TAA Sharpness", "Anti-Aliasing",
                        Number{rendering.taaSharpness, 0.05F, 0.0F, 1.0F},
                        rendering.taaSharpness != kRenderingDefaults.taaSharpness});
        rows.push_back({Field::TextureMipBias, Page::Rendering, "Texture Mip Bias", "Anti-Aliasing",
                        Number{rendering.textureMipBias, 0.05F, -1.0F, 0.0F},
                        rendering.textureMipBias != kRenderingDefaults.textureMipBias});
    }
    constexpr std::array<std::string_view, kVsyncOptions.size()> kVsyncTooltips{
        "Running: Off (Immediate). Changes apply at startup.",
        "Running: On (FIFO). Changes apply at startup.",
        "Running: Mailbox. Changes apply at startup.",
        "Running: Adaptive. Changes apply at startup.",
    };
    rows.push_back({Field::VSync, Page::Rendering, "VSync", "Display",
                    Choice{kVsyncOptions, VSyncIndex(rendering.vsync)},
                    rendering.vsync != kRenderingDefaults.vsync,
                    project_.has_value() && rendering.vsync != rendering_.startupVSyncRequest,
                    kVsyncTooltips[VSyncIndex(rendering_.runningVSync)]});
    rows.push_back({Field::Backend, Page::Rendering, "Graphics Backend", "Display",
                    Choice{kBackendOptions, static_cast<std::size_t>(rendering.backend)},
                    rendering.backend != kRenderingDefaults.backend,
                    project_.has_value() && rendering.backend != rendering_.runningBackend,
                    "Applied when the editor starts."});
    rows.push_back({Field::ProjectName, Page::Project, "Project Name", "Identity",
                    Text{project_ ? project_->name : std::string{}, true}});
    rows.push_back({Field::DefaultScene, Page::Project, "Default Scene", "Paths",
                    Text{project_ ? ToPathLabel(project_->defaultScene) : std::string{}}});
    rows.push_back({Field::ContentRoot, Page::Project, "Content Root", "Paths",
                    Text{project_ ? ToPathLabel(project_->contentRoot.lexically_relative(
                                        project_->projectRoot))
                                  : std::string{}}});
    rows.push_back({Field::EngineConfig, Page::Project, "Engine Config", "Paths",
                    Text{project_ ? ToPathLabel(project_->engineConfigPath.lexically_relative(
                                        project_->projectRoot))
                                  : std::string{}}});
    if (sceneDocument) {
        const auto& world = SceneWorld(sceneDocument->CommandContext());
        const auto bake = world.GetLightmapBakeSettings();
        rows.push_back(
            {Field::LightmapDensity, Page::Project, "Texel Density", "Lighting Bake",
             Number{
                 bake.texelsPerMeter, 1.F, std::numeric_limits<float>::min(), {}, 2, " texels/m"},
             bake.texelsPerMeter != kLightmapDefaults.texelsPerMeter});
        rows.push_back({Field::LightmapPageEdge, Page::Project, "Page Size", "Lighting Bake",
                        Number{static_cast<float>(bake.preferredPageEdge), 64.F, 3.F, {}, 0, " px"},
                        bake.preferredPageEdge != kLightmapDefaults.preferredPageEdge});
        rows.push_back({Field::LightmapQuality, Page::Project, "Quality", "Lighting Bake",
                        Choice{kLightmapQualities, static_cast<std::size_t>(bake.quality)},
                        bake.quality != kLightmapDefaults.quality, false,
                        "Preview uses 64 pairs. Final adapts sampling to each texel."});
        if (const auto* mounted = world.GetLightmaps(); mounted && mounted->bakeSettings != bake)
            rows.push_back({Field::LightmapLayoutStatus, Page::Project, "Lightmap", "Lighting Bake",
                            Text{"Rebake to apply these settings."}});
    }
    const auto scale = preferences.Settings().uiScale;
    rows.push_back({Field::UiScale, Page::General, "UI Scale", "Interface",
                    Choice{kScaleOptions, static_cast<std::size_t>(scale)},
                    scale != kScaleDefault});
    for (const auto& field : kCameraFields) {
        const auto [minimum, maximum] = CameraBounds(field.field, camera);
        rows.push_back({field.field, Page::Viewport, field.label,
                        field.field < Field::MinMoveSpeed ? "Navigation" : "Speed Limits",
                        Number{camera.*field.member, field.step, minimum, maximum, field.precision,
                               field.suffix},
                        camera.*field.member != kCameraDefaults.*field.member});
    }
    return rows;
}

auto ProductSettings::Model(std::span<const FieldModel> fields, const SettingsSession& preferences,
                            const ViewportCameraTuning& camera) const -> settings::Model {
    bool reset = false;
    switch (page_) {
    case Page::Rendering:
        reset = project_ && RenderingChanged(rendering_.current);
        break;
    case Page::Project:
        reset = project_ && std::ranges::any_of(fields, [](const FieldModel& field) {
                    return field.page == Page::Project && field.canReset;
                });
        break;
    case Page::General:
        reset = preferences.Settings().uiScale != kScaleDefault;
        break;
    case Page::Viewport:
        reset = std::ranges::any_of(kCameraFields, [&](const auto& field) {
            return camera.*field.member != kCameraDefaults.*field.member;
        });
        break;
    }
    return {.page = page_,
            .fields = fields,
            .canResetPage = reset,
            .projectOpen = project_.has_value()};
}

auto ProductSettings::Commit(DrawResult result, SettingsSession& preferences,
                             ViewportCameraTuning& camera, SceneDocument* sceneDocument)
    -> Result<void> {
    view_ = std::move(result.view);
    if (result.selectedPage) {
        page_ = *result.selectedPage;
        view_ = {};
    }
    if (result.close)
        open_ = false;
    return result.change ? Apply(*result.change, preferences, camera, sceneDocument)
                         : Result<void>::Ok();
}

auto ProductSettings::Apply(const Change& change, SettingsSession& preferences,
                            ViewportCameraTuning& camera, SceneDocument* sceneDocument)
    -> Result<void> {
    const auto applyLightmap = [&](const Edit* edit, const ResetField* reset) -> Result<void> {
        if (!sceneDocument)
            return Result<void>::Ok();
        auto& context = sceneDocument->CommandContext();
        const auto previous = SceneWorld(context).GetLightmapBakeSettings();
        auto candidate = previous;
        if (edit && edit->field == Field::LightmapDensity) {
            candidate.texelsPerMeter = std::get<float>(edit->value);
        } else if (edit && edit->field == Field::LightmapPageEdge) {
            const auto edge = static_cast<double>(std::get<float>(edit->value));
            if (!std::isfinite(edge) || edge < 3 || std::floor(edge) != edge ||
                edge > std::numeric_limits<std::uint32_t>::max())
                return InvalidSetting("Lightmap page size must be a whole number of pixels.");
            candidate.preferredPageEdge = static_cast<std::uint32_t>(edge);
        } else if (edit && edit->field == Field::LightmapQuality) {
            candidate.quality =
                static_cast<scene::LightmapQuality>(std::get<std::size_t>(edit->value));
        } else if (!edit) {
            if (!reset || reset->field == Field::LightmapDensity)
                candidate.texelsPerMeter = kLightmapDefaults.texelsPerMeter;
            if (!reset || reset->field == Field::LightmapPageEdge)
                candidate.preferredPageEdge = kLightmapDefaults.preferredPageEdge;
            if (!reset || reset->field == Field::LightmapQuality)
                candidate.quality = kLightmapDefaults.quality;
        }
        if (candidate == previous)
            return Result<void>::Ok();
        DUCT_TRY(scene::ValidateLightmapBakeSettings(candidate));
        return sceneDocument->CommandStack().Execute(
            std::make_unique<SetLightmapBakeSettings>(previous, candidate), context);
    };
    const auto applyRendering = [&](config::RenderingConfig candidate) -> Result<void> {
        if (!project_ || !rendering_.update)
            return InvalidSetting("No project engine configuration is available.");
        DUCT_TRY(rendering_.update(candidate));
        rendering_.current = std::move(candidate);
        return Result<void>::Ok();
    };
    const auto applyCamera = [&](ViewportCameraTuning candidate) -> Result<void> {
        DUCT_TRY(preferences.PersistPreferences(preferences.Settings().uiScale, candidate));
        camera = candidate;
        return Result<void>::Ok();
    };
    const auto applyCameraField = [&](const CameraField& field, float value) -> Result<void> {
        if (!std::isfinite(value))
            return InvalidSetting("Camera preference must be finite.");
        auto candidate = camera;
        const auto [minimum, maximum] = CameraBounds(field.field, candidate);
        candidate.*field.member =
            std::clamp(value, minimum, maximum.value_or(std::numeric_limits<float>::max()));
        ClampCameraTuning(candidate);
        return applyCamera(candidate);
    };
    const auto renameProject = [&](const Edit& edit) -> Result<void> {
        if (!project_)
            return InvalidSetting("No project is open.");
        const auto& name = std::get<std::string>(edit.value);
        const auto first = name.find_first_not_of(" \t\r\n\f\v");
        if (first == std::string::npos)
            return InvalidSetting("Project Name cannot be empty.");
        auto candidate = *project_;
        candidate.name = name.substr(first, name.find_last_not_of(" \t\r\n\f\v") - first + 1);
        if (candidate.name == project_->name)
            return Result<void>::Ok();
        DUCT_TRY(config::WriteProjectManifestAtomic(candidate, candidate.projectPath));
        project_->name = std::move(candidate.name);
        return Result<void>::Ok();
    };

    if (const auto* edit = std::get_if<Edit>(&change)) {
        switch (PageFor(edit->field)) {
        case Page::Project:
            return edit->field == Field::ProjectName ? renameProject(*edit)
                                                     : applyLightmap(edit, nullptr);
        case Page::Rendering: {
            auto candidate = rendering_.current;
            switch (edit->field) {
            case Field::AntiAliasing:
                candidate.antiAliasing = static_cast<Aa>(std::get<std::size_t>(edit->value));
                break;
            case Field::TaaSharpness:
                candidate.taaSharpness = std::get<float>(edit->value);
                break;
            case Field::TextureMipBias:
                candidate.textureMipBias = std::get<float>(edit->value);
                break;
            case Field::VSync:
                candidate.vsync = kVsyncOptions.at(std::get<std::size_t>(edit->value)).id.value;
                break;
            case Field::Backend:
                candidate.backend = static_cast<Backend>(std::get<std::size_t>(edit->value));
                break;
            default:
                Fatal("Editor", "Unexpected Rendering settings field");
            }
            return applyRendering(std::move(candidate));
        }
        case Page::General:
            return preferences.PersistPreferences(
                static_cast<Scale>(std::get<std::size_t>(edit->value)), camera);
        case Page::Viewport: {
            const auto item = std::ranges::find(kCameraFields, edit->field, &CameraField::field);
            if (item == kCameraFields.end())
                return InvalidSetting("Unknown viewport preference.");
            return applyCameraField(*item, std::get<float>(edit->value));
        }
        }
    }

    const auto* reset = std::get_if<ResetField>(&change);
    switch (reset ? PageFor(reset->field) : page_) {
    case Page::Project:
        return applyLightmap(nullptr, reset);
    case Page::Rendering: {
        auto candidate = rendering_.current;
        if (!reset || reset->field == Field::AntiAliasing)
            candidate.antiAliasing = kRenderingDefaults.antiAliasing;
        if (!reset || reset->field == Field::TaaSharpness)
            candidate.taaSharpness = kRenderingDefaults.taaSharpness;
        if (!reset || reset->field == Field::TextureMipBias)
            candidate.textureMipBias = kRenderingDefaults.textureMipBias;
        if (!reset || reset->field == Field::VSync)
            candidate.vsync = kRenderingDefaults.vsync;
        if (!reset || reset->field == Field::Backend)
            candidate.backend = kRenderingDefaults.backend;
        return applyRendering(std::move(candidate));
    }
    case Page::General:
        return preferences.PersistPreferences(kScaleDefault, camera);
    case Page::Viewport: {
        if (!reset)
            return applyCamera(kCameraDefaults);
        const auto item = std::ranges::find(kCameraFields, reset->field, &CameraField::field);
        if (item == kCameraFields.end())
            return InvalidSetting("Unknown viewport preference.");
        return applyCameraField(*item, kCameraDefaults.*item->member);
    }
    }
    Fatal("Editor", "Unexpected settings page");
}

} // namespace duct::editor
