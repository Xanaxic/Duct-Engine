#include "editor-app/app/product/diagnostics/editor_console_service.h"

#include "editor-app/app/product/editor_domain_session.h"
#include "editor-app/app/product/editor_product_frame_snapshot.h"
#include "editor-app/app/product/interaction/editor_scene_edit_coordinator.h"
#include "editor-app/app/product/projection/editor_entity_identity.h"
#include "editor-app/app/workbench/command/editor_command_router.h"
#include "editor-app/app/workbench/viewport/editor_viewport_controller.h"
#include "engine/core/error/error_code.h"
#include "engine/core/log/log.h"
#include "engine/core/math/angle.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/scene/scene_world.h"
#include "engine/ui/editor_framework/editor_viewport_camera_tuning.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cmath>
#include <ctime>
#include <format>
#include <numeric>
#include <tuple>
#include <unordered_set>
#include <utility>

namespace duct::editor {
namespace {

constexpr std::string_view kWhitespace = " \t\r\n\v\f";
constexpr std::size_t kTranscriptCapacity = 256;

auto Lower(char c) -> char {
    return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
}

auto Fold(std::string_view text) -> std::string {
    std::string value(text);
    std::ranges::transform(value, value.begin(), Lower);
    return value;
}

auto Trim(std::string_view text) -> std::string_view {
    const auto first = text.find_first_not_of(kWhitespace);
    return first == std::string_view::npos
               ? std::string_view{}
               : text.substr(first, text.find_last_not_of(kWhitespace) - first + 1);
}

struct ParsedLine {
    std::vector<ConsoleSegment> segments;
    bool unclosed = false;
};

auto Parse(std::string_view line) -> ParsedLine {
    ParsedLine result;
    ConsoleSegment segment;
    std::optional<ConsoleToken> token;
    const auto finishToken = [&](std::size_t end) {
        if (token) {
            token->end = end;
            segment.tokens.push_back(std::move(*token));
            token.reset();
        }
    };
    for (std::size_t i = 0; i < line.size(); ++i) {
        const char c = line[i];
        if (!result.unclosed && (c == ';' || kWhitespace.find(c) != std::string_view::npos)) {
            finishToken(i);
            if (c == ';') {
                segment.end = i;
                result.segments.push_back(std::move(segment));
                segment = {.start = i + 1};
            }
            continue;
        }
        if (!token)
            token.emplace(ConsoleToken{.start = i});
        if (c == '"') {
            result.unclosed = !result.unclosed;
        } else if (c == '\\' && result.unclosed && i + 1 < line.size() &&
                   (line[i + 1] == '\\' || line[i + 1] == '"')) {
            token->text.push_back(line[++i]);
        } else {
            token->text.push_back(c);
        }
    }
    finishToken(line.size());
    segment.end = line.size();
    result.segments.push_back(std::move(segment));
    return result;
}

auto LocalTime() -> std::string {
    const auto now = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
    std::tm time{};
#if defined(_WIN32)
    localtime_s(&time, &now);
#else
    localtime_r(&now, &time);
#endif
    return std::format("{:02}:{:02}:{:02}", time.tm_hour, time.tm_min, time.tm_sec);
}

auto QuotedArgument(std::string_view value) -> std::string {
    if (!value.empty() && value.find_first_of(" \t\r\n\v\f;\"\\") == std::string_view::npos)
        return std::string(value);
    std::string result{"\""};
    for (const char c : value) {
        if (c == '"' || c == '\\')
            result.push_back('\\');
        result.push_back(c);
    }
    result.push_back('"');
    return result;
}

template <std::size_t N>
auto Table(const std::array<std::string, N>& header,
           const std::vector<std::array<std::string, N>>& rows) -> std::string {
    std::array<std::size_t, N> widths{};
    for (std::size_t i = 0; i < N; ++i) {
        widths[i] = header[i].size();
        for (const auto& row : rows)
            widths[i] = std::max(widths[i], row[i].size());
    }
    std::string result;
    const auto append = [&](const auto& row) {
        if (!result.empty())
            result += '\n';
        for (std::size_t i = 0; i < N; ++i) {
            result += row[i];
            if (i + 1 < N) {
                result.append(widths[i] - row[i].size(), ' ');
                result += " | ";
            }
        }
    };
    append(header);
    for (const auto& row : rows)
        append(row);
    return result;
}

enum class Command {
    Help,
    Clear,
    Echo,
    CvarList,
    Reset,
    History,
    Undo,
    Redo,
    Save,
    SceneList,
    SceneStats,
    Layers,
    Sets,
    Select,
    Deselect,
    Frame,
    FrameAll,
    Hide,
    Show,
    ShowAll,
    Lock,
    Unlock,
    UnlockAll,
    ViewMode,
    RenderInfo,
};

struct CommandSpec {
    Command kind;
    std::string_view name;
    ConsoleScope scope;
    std::string_view signature;
    std::string_view description;
    std::size_t minimum = 0;
    std::size_t maximum = 0;
    std::string_view route{};
};

using Scope = ConsoleScope;
using Level = ConsoleEntryLevel;
constexpr std::array kCommands{
    CommandSpec{Command::Help, "help", Scope::Editor, "[name]", "Show command and CVar help", 0, 1},
    CommandSpec{Command::Clear, "clear", Scope::Editor, "", "Clear the transcript"},
    CommandSpec{Command::Echo, "echo", Scope::Editor, "<text...>", "Print text", 1,
                std::string_view::npos},
    CommandSpec{Command::CvarList, "cvar.list", Scope::Editor, "[prefix]", "List console variables",
                0, 1},
    CommandSpec{Command::Reset, "reset", Scope::Editor, "<cvar>", "Restore a variable's default", 1,
                1},
    CommandSpec{Command::History, "history", Scope::Editor, "", "List recent commands"},
    CommandSpec{Command::Undo, "editor.undo", Scope::Editor, "", "Undo scene edit", 0, 0,
                "duct.command.edit.undo"},
    CommandSpec{Command::Redo, "editor.redo", Scope::Editor, "", "Redo scene edit", 0, 0,
                "duct.command.edit.redo"},
    CommandSpec{Command::Save, "editor.save", Scope::Editor, "", "Save the active scene", 0, 0,
                "duct.command.file.save"},
    CommandSpec{Command::SceneList, "scene.list", Scope::Scene, "[filter]", "List scene entities",
                0, 1},
    CommandSpec{Command::SceneStats, "scene.stats", Scope::Scene, "", "Show scene totals"},
    CommandSpec{Command::Layers, "scene.layers", Scope::Scene, "", "List scene layers"},
    CommandSpec{Command::Sets, "scene.sets", Scope::Scene, "", "List selection sets"},
    CommandSpec{Command::Select, "scene.select", Scope::Scene, "<entity>", "Select an entity", 1,
                1},
    CommandSpec{Command::Deselect, "scene.deselect", Scope::Scene, "", "Clear the scene selection"},
    CommandSpec{Command::Frame, "scene.frame", Scope::Scene, "", "Frame selection", 0, 0,
                "duct.command.view.frame_selected"},
    CommandSpec{Command::FrameAll, "scene.frame_all", Scope::Scene, "", "Frame visible scene", 0, 0,
                "duct.command.view.frame_all"},
    CommandSpec{Command::Hide, "scene.hide", Scope::Scene, "<entity>", "Hide an entity", 1, 1},
    CommandSpec{Command::Show, "scene.show", Scope::Scene, "<entity>", "Show an entity", 1, 1},
    CommandSpec{Command::ShowAll, "scene.show_all", Scope::Scene, "",
                "Clear local visibility overrides"},
    CommandSpec{Command::Lock, "scene.lock", Scope::Scene, "<entity>", "Lock an entity", 1, 1},
    CommandSpec{Command::Unlock, "scene.unlock", Scope::Scene, "<entity>", "Unlock an entity", 1,
                1},
    CommandSpec{Command::UnlockAll, "scene.unlock_all", Scope::Scene, "", "Clear local locks"},
    CommandSpec{Command::ViewMode, "view.mode", Scope::Render, "<lit|wireframe>",
                "Set viewport shading", 1, 1},
    CommandSpec{Command::RenderInfo, "render.info", Scope::Render, "",
                "Show live renderer diagnostics"},
};

using GridGetter = bool (ViewportController::*)(std::size_t) const noexcept;
using GridSetter = void (ViewportController::*)(std::size_t, bool) noexcept;
enum class Cvar { Grid, Bounds, Icons, Probes, Irradiance, Stats, Fov, Speed, Boost, Log };

struct CvarSpec {
    Cvar kind;
    std::string_view name;
    ConsoleScope scope;
    std::string_view type;
    std::string_view defaultValue;
    std::string_view description;
    float minimum = 0;
    float maximum = 0;
    GridGetter get = nullptr;
    GridSetter set = nullptr;
};

constexpr std::array kCvars{
    CvarSpec{Cvar::Grid, "view.grid", Scope::Render, "bool", "true", "Ground grid", 0, 0,
             &ViewportController::GridVisible, &ViewportController::SetGridVisible},
    CvarSpec{Cvar::Bounds, "view.bounds", Scope::Render, "bool", "false", "Selection bounds", 0, 0,
             &ViewportController::BoundsVisible, &ViewportController::SetBoundsVisible},
    CvarSpec{Cvar::Icons, "view.icons", Scope::Render, "bool", "true", "Entity icons", 0, 0,
             &ViewportController::IconsVisible, &ViewportController::SetIconsVisible},
    CvarSpec{Cvar::Probes, "view.probes", Scope::Render, "bool", "false", "Reflection probes", 0, 0,
             &ViewportController::ReflectionProbesVisible,
             &ViewportController::SetReflectionProbesVisible},
    CvarSpec{Cvar::Irradiance, "view.irradiance", Scope::Render, "bool", "false",
             "Irradiance volumes", 0, 0, &ViewportController::IrradianceVolumesVisible,
             &ViewportController::SetIrradianceVolumesVisible},
    CvarSpec{Cvar::Stats, "view.stats", Scope::Render, "bool", "false", "Statistics overlay"},
    CvarSpec{Cvar::Fov, "cam.fov", Scope::Scene, "float", "90", "Horizontal field of view", 20,
             120},
    CvarSpec{Cvar::Speed, "cam.speed", Scope::Scene, "float", "5.0", "Camera movement speed", .05F,
             500},
    CvarSpec{Cvar::Boost, "cam.boost", Scope::Scene, "float", "4.0", "Camera boost multiplier", 1,
             20},
    CvarSpec{Cvar::Log, "log.level", Scope::Editor, "enum", "info", "Logging threshold"},
};

constexpr std::array<std::string_view, 6> kLogLevels{"verbose", "debug", "info",
                                                     "warn",    "error", "fatal"};
constexpr std::array<std::string_view, 2> kViewModes{"lit", "wireframe"};

struct Feedback {
    struct Correction {
        std::size_t start;
        std::size_t end;
        std::string_view name;
    };

    std::string output;
    ConsoleEntryLevel level = Level::Info;
    std::optional<Correction> correction;
};

auto Warning(std::string output) -> Feedback {
    return {.output = std::move(output), .level = Level::Warning};
}
auto Failure(std::string output) -> Feedback {
    return {.output = std::move(output), .level = Level::Error};
}
auto Outcome(Result<void> result, std::string message) -> Feedback {
    if (result.IsErr())
        return Failure(FormatErrorSummary(result.GetError()));
    return {.output = std::move(message), .level = Level::Success};
}

auto LiveDomain(const ConsoleExecutionContext& ctx) -> DomainSession* {
    return ctx.domain && ctx.domain->SceneWorld() ? ctx.domain : nullptr;
}

auto BoolText(bool value) -> std::string {
    return value ? "true" : "false";
}

auto CvarValue(const CvarSpec& spec, const ConsoleExecutionContext& ctx)
    -> std::optional<std::string> {
    if (spec.kind == Cvar::Log)
        return Fold(log::ToString(log::GetLevel()));
    if (spec.kind == Cvar::Stats)
        return ctx.statsOverlay ? std::optional{BoolText(*ctx.statsOverlay)} : std::nullopt;
    const auto* domain = LiveDomain(ctx);
    if (!domain)
        return std::nullopt;
    const auto& view = domain->Viewport();
    if (spec.get)
        return BoolText((view.*spec.get)(view.DisplayActiveSlot()));
    if (spec.kind == Cvar::Fov)
        return std::format("{:.6g}",
                           math::RadiansToDegrees(view.ActiveCamera().horizontalFovRadians));
    return std::format("{}", spec.kind == Cvar::Speed ? domain->CameraTuning().moveSpeed
                                                      : domain->CameraTuning().boostMultiplier);
}

auto CvarCompletionValue(const CvarSpec& spec, const ConsoleExecutionContext& ctx) -> std::string {
    return std::format("{} (default {})", CvarValue(spec, ctx).value_or("Unavailable"),
                       spec.defaultValue);
}

auto SetCvar(const CvarSpec& spec, std::string_view raw, const ConsoleExecutionContext& ctx)
    -> Feedback {
    const auto before = CvarValue(spec, ctx);
    if (!before)
        return Warning(std::string(spec.name) + " is unavailable.");
    const auto value = Fold(raw);
    if (spec.kind == Cvar::Log) {
        const auto found = std::ranges::find(kLogLevels, value);
        if (found == kLogLevels.end())
            return Failure("Expected verbose|debug|info|warn|error|fatal.");
        log::SetLevel(static_cast<log::Level>(found - kLogLevels.begin()));
    } else if (spec.type == "bool") {
        if (value != "true" && value != "false" && value != "1" && value != "0")
            return Failure("Expected true or false.");
        const bool enabled = value == "true" || value == "1";
        if (spec.kind == Cvar::Stats)
            *ctx.statsOverlay = enabled;
        else {
            auto& view = ctx.domain->Viewport();
            (view.*spec.set)(view.DisplayActiveSlot(), enabled);
        }
    } else {
        float number = 0;
        std::string_view input = value;
        if (input.starts_with('+'))
            input.remove_prefix(1);
        const auto parsed = std::from_chars(input.data(), input.data() + input.size(), number);
        if (parsed.ec != std::errc{} || parsed.ptr != input.data() + input.size() ||
            !std::isfinite(number))
            return Failure("Expected a finite number.");
        if (number < spec.minimum || number > spec.maximum)
            return Failure(
                std::format("{}: {} outside {}..{}.", spec.name, raw, spec.minimum, spec.maximum));
        auto& view = ctx.domain->Viewport();
        if (spec.kind == Cvar::Fov) {
            auto camera = view.ActiveCamera();
            camera.horizontalFovRadians = math::DegreesToRadians(number);
            if (auto changed = view.SetCamera(view.DisplayActiveSlot(), camera); changed.IsErr())
                return Failure(FormatErrorSummary(changed.GetError()));
        } else if (spec.kind == Cvar::Speed) {
            ctx.domain->CameraTuning().moveSpeed = number;
        } else {
            ctx.domain->CameraTuning().boostMultiplier = number;
        }
    }
    return {.output = std::format("{}: {} -> {}", spec.name, *before, *CvarValue(spec, ctx)),
            .level = Level::Success};
}

auto FindCommand(std::string_view name) -> const CommandSpec* {
    const auto it = std::ranges::find(kCommands, name, &CommandSpec::name);
    return it == kCommands.end() ? nullptr : &*it;
}

auto FindCvar(std::string_view name) -> const CvarSpec* {
    const auto it = std::ranges::find(kCvars, name, &CvarSpec::name);
    return it == kCvars.end() ? nullptr : &*it;
}

auto GuessScope(std::string_view name) -> ConsoleScope {
    const auto prefix = name.substr(0, name.find('.'));
    if (prefix == "scene" || prefix == "cam")
        return Scope::Scene;
    return prefix == "render" || prefix == "view" ? Scope::Render : Scope::Editor;
}

// Optimal-string-alignment Damerau-Levenshtein distance: insert, delete, replace or
// transpose adjacent characters. The lexicon is short; reject impossible lengths first.
auto Distance(std::string_view from, std::string_view to) -> std::size_t {
    std::vector<std::size_t> older(to.size() + 1), previous(to.size() + 1), row(to.size() + 1);
    std::iota(previous.begin(), previous.end(), std::size_t{0});
    for (std::size_t i = 1; i <= from.size(); ++i) {
        row[0] = i;
        for (std::size_t j = 1; j <= to.size(); ++j) {
            row[j] =
                std::min({previous[j] + 1, row[j - 1] + 1,
                          previous[j - 1] + static_cast<std::size_t>(from[i - 1] != to[j - 1])});
            if (i > 1 && j > 1 && from[i - 1] == to[j - 2] && from[i - 2] == to[j - 1])
                row[j] = std::min(row[j], older[j - 2] + 1);
        }
        older.swap(previous);
        previous.swap(row);
    }
    return previous.back();
}

auto Unknown(const ConsoleToken& token, bool cvarOnly = false) -> Feedback {
    const auto key = Fold(token.text);
    std::string_view nearest;
    auto best = (key.size() < 9 ? std::size_t{2} : std::size_t{3}) + 1;
    const auto consider = [&](std::string_view candidate) {
        if (std::max(candidate.size(), key.size()) - std::min(candidate.size(), key.size()) >= best)
            return;
        const auto distance = Distance(key, candidate);
        if (distance < best || (distance == best && !nearest.empty() && candidate < nearest)) {
            best = distance;
            nearest = candidate;
        }
    };
    if (!cvarOnly)
        for (const auto& cmd : kCommands)
            consider(cmd.name);
    for (const auto& cvar : kCvars)
        consider(cvar.name);
    auto result =
        Failure(std::string(cvarOnly ? "Unknown CVar: " : "Unknown command: ") + token.text);
    if (!nearest.empty())
        result.correction =
            Feedback::Correction{.start = token.start, .end = token.end, .name = nearest};
    return result;
}

auto SceneHandles(const scene::World& world) -> std::vector<ecs::EntityHandle> {
    auto pending = world.GetRootEntities();
    std::ranges::reverse(pending);
    std::vector<ecs::EntityHandle> ordered;
    while (!pending.empty()) {
        auto entity = pending.back();
        pending.pop_back();
        ordered.push_back(entity);
        const auto children = world.GetChildren(entity);
        pending.insert(pending.end(), children.rbegin(), children.rend());
    }
    return ordered;
}

auto EntityName(const scene::World& world, ecs::EntityHandle handle, core::SceneEntityId id)
    -> std::string {
    auto name = world.GetName(handle);
    return name.empty() ? FallbackEntityLabel(id) : std::move(name);
}

auto EntityType(const scene::World& world, ecs::EntityHandle handle) -> std::string {
    using Kind = hierarchy::RowKind;
    switch (EntityIdentityKind(world.GetWorld(), handle)) {
    case Kind::Geometry:
        return "Mesh";
    case Kind::Light:
        return "Directional Light";
    case Kind::PointLight:
        return "Point Light";
    case Kind::SpotLight:
        return "Spot Light";
    case Kind::RectangleLight:
        return "Rectangle Light";
    case Kind::ReflectionProbe:
        return "Reflection Probe";
    case Kind::IrradianceVolume:
        return "Irradiance Volume";
    case Kind::Camera:
        return "Camera";
    case Kind::Environment:
        return "Environment";
    case Kind::Ocean:
        return "Ocean";
    default:
        return "Entity";
    }
}

auto EntityState(bool hidden, bool locked) -> std::string {
    if (hidden)
        return locked ? "Hidden, Locked" : "Hidden";
    return locked ? "Locked" : "Visible";
}

auto Route(const CommandSpec& spec, const ConsoleExecutionContext& ctx) -> Feedback {
    const auto* domain = LiveDomain(ctx);
    if (!domain || !ctx.services || !domain->IsFrameActive())
        return Warning("Editor command services are unavailable.");
    auto id = domain->Commands().Find(spec.route);
    if (id.IsErr())
        return Failure(FormatErrorSummary(id.GetError()));
    auto availability = domain->Commands().CanExecute(id.Unwrap(), {.services = ctx.services});
    if (availability.IsErr())
        return Failure(FormatErrorSummary(availability.GetError()));
    if (!availability.Unwrap().executable)
        return Warning(availability.Unwrap().reason);
    return Outcome(ctx.domain->CommandRouter().ExecuteByName(spec.route, *ctx.services),
                   std::string(spec.description));
}

auto SceneCommand(Command command, std::string_view argument, DomainSession& domain) -> Feedback {
    const auto& world = *domain.SceneWorld();
    auto& edit = domain.SceneEdit();
    const auto& hidden = edit.EffectiveHiddenSceneIds();
    const auto filter = Fold(argument);
    if (command == Command::SceneList) {
        std::vector<std::array<std::string, 4>> rows;
        for (const auto handle : SceneHandles(world)) {
            if (const auto id = world.GetSceneId(handle)) {
                auto name = EntityName(world, handle, *id);
                if (Fold(name).find(filter) == std::string::npos)
                    continue;
                const auto* layer = world.FindLayer(world.GetEntityLayer(*id));
                rows.push_back(
                    {std::move(name), EntityType(world, handle), layer ? layer->name : "",
                     EntityState(hidden.contains(*id), edit.FindLockSource(*id).has_value())});
            }
        }
        return rows.empty()
                   ? Warning("0 entities")
                   : Feedback{.output = Table<4>({"ENTITY", "TYPE", "LAYER", "STATE"}, rows)};
    }
    if (command == Command::SceneStats) {
        std::size_t total = 0, visible = 0, locked = 0;
        for (const auto handle : SceneHandles(world)) {
            if (const auto id = world.GetSceneId(handle)) {
                ++total;
                visible += !hidden.contains(*id);
                locked += edit.FindLockSource(*id).has_value();
            }
        }
        return {.output = std::format("Entities: {}\nVisible: {}\nLocked: {}\nLayers: {}\nSets: {}",
                                      total, visible, locked, world.GetLayers().size(),
                                      world.GetSelectionSets().size())};
    }
    if (command == Command::Layers) {
        std::vector<std::array<std::string, 3>> rows;
        for (const auto& layer : world.GetLayers())
            rows.push_back({layer.name, "0", EntityState(layer.hidden, layer.locked)});
        std::vector<std::size_t> counts(rows.size());
        const auto layers = world.GetLayers();
        for (const auto handle : SceneHandles(world)) {
            if (const auto id = world.GetSceneId(handle)) {
                const auto layer =
                    std::ranges::find(layers, world.GetEntityLayer(*id), &scene::SceneLayer::id);
                if (layer != layers.end())
                    ++counts[static_cast<std::size_t>(layer - layers.begin())];
            }
        }
        for (std::size_t i = 0; i < rows.size(); ++i)
            rows[i][1] = std::to_string(counts[i]);
        return {.output = Table<3>({"LAYER", "MEMBERS", "STATE"}, rows)};
    }
    if (command == Command::Sets) {
        std::vector<std::array<std::string, 2>> rows;
        for (const auto& set : world.GetSelectionSets())
            rows.push_back({set.name, std::to_string(set.members.size())});
        return {.output = Table<2>({"SET", "MEMBERS"}, rows)};
    }
    const auto admitted = domain.CommandRouter().CanExecute();
    if (!admitted.executable)
        return Warning(admitted.reason);
    if (command == Command::Deselect)
        return Outcome(edit.DeselectAll(), "Selection cleared.");
    if (command == Command::ShowAll)
        return Outcome(edit.UnhideAll(), "Local visibility overrides cleared.");
    if (command == Command::UnlockAll) {
        edit.UnlockAll();
        return {.output = "Local locks cleared.", .level = Level::Success};
    }
    std::optional<core::SceneEntityId> target;
    std::string name;
    for (const auto handle : SceneHandles(world)) {
        if (const auto id = world.GetSceneId(handle)) {
            auto candidate = EntityName(world, handle, *id);
            if (Fold(candidate) != filter)
                continue;
            if (target)
                return Failure("Ambiguous entity name: " + std::string(argument));
            target = *id;
            name = std::move(candidate);
        }
    }
    if (!target)
        return Failure("Entity not found: " + std::string(argument));
    switch (command) {
    case Command::Select:
        return Outcome(
            edit.RequestSelection({.source = SelectionSource::Command, .targets = {*target}}),
            "Selected " + name);
    case Command::Hide:
        return Outcome(edit.SetEntityVisible(*target, false), "Hidden " + name);
    case Command::Show:
        return Outcome(edit.SetEntityVisible(*target, true), "Shown " + name);
    case Command::Lock:
        return Outcome(edit.SetEntityLocked(*target, true), "Locked " + name);
    case Command::Unlock:
        return Outcome(edit.SetEntityLocked(*target, false), "Unlocked " + name);
    default:
        return Failure("Invalid scene command.");
    }
}

auto RenderInfo(const ConsoleExecutionContext& ctx) -> Feedback {
    const auto backend =
        ctx.rhiDevice ? rhi::BackendName(ctx.rhiDevice->GetBackend()) : "Unavailable";
    const auto wireframe = ctx.rhiDevice
                               ? BoolText(ctx.rhiDevice->GetFeatureProfile().supportsWireframeFill)
                               : "Unavailable";
    const auto overlay = ctx.statsOverlay ? BoolText(*ctx.statsOverlay) : "Unavailable";
    std::string text = std::format("Backend: {}\nWireframe supported: {}\nview.stats: {}", backend,
                                   wireframe, overlay);
    if (const auto* domain = LiveDomain(ctx)) {
        const auto& view = domain->Viewport();
        const auto& cam = view.ActiveCamera();
        const auto mode =
            view.State().renderModes[view.DisplayActiveSlot()] == ViewportRenderMode::Wireframe
                ? "wireframe"
                : "lit";
        constexpr std::array<std::string_view, 3> playModes{"Edit", "Play", "Simulate"};
        text += std::format("\nViewport: {}\nCamera horizontal FOV: {:.6g} deg\nCamera position: "
                            "({}, {}, {})\nPlayMode: {}",
                            mode, math::RadiansToDegrees(cam.horizontalFovRadians), cam.position.x,
                            cam.position.y, cam.position.z,
                            playModes[static_cast<std::size_t>(domain->CurrentPlayMode())]);
    } else {
        text += "\nViewport: Unavailable\nCamera: Unavailable\nPlayMode: Unavailable";
    }
    return {.output = std::move(text),
            .level = ctx.rhiDevice && LiveDomain(ctx) && ctx.statsOverlay ? Level::Info
                                                                          : Level::Warning};
}

auto ViewMode(std::string_view raw, const ConsoleExecutionContext& ctx) -> Feedback {
    const auto value = Fold(raw);
    if (value != kViewModes[0] && value != kViewModes[1])
        return Failure("Expected lit or wireframe.");
    auto* domain = LiveDomain(ctx);
    if (!domain)
        return Warning("Viewport is unavailable.");
    const bool wireframe = value == kViewModes[1];
    if (wireframe && (!ctx.rhiDevice || !ctx.rhiDevice->GetFeatureProfile().supportsWireframeFill))
        return Failure("Wireframe is not supported by the active device.");
    auto& viewport = domain->Viewport();
    return Outcome(
        viewport.SetRenderMode(viewport.DisplayActiveSlot(),
                               wireframe ? ViewportRenderMode::Wireframe : ViewportRenderMode::Lit),
        "View mode: " + value);
}

auto Help(std::span<const ConsoleToken> args) -> Feedback {
    if (args.empty()) {
        std::vector<std::array<std::string, 3>> rows;
        for (const auto& cmd : kCommands)
            rows.push_back(
                {std::string(cmd.name), std::string(cmd.signature), std::string(cmd.description)});
        return {.output = Table<3>({"COMMAND", "ARGUMENTS", "DESCRIPTION"}, rows)};
    }
    const auto name = Fold(args.front().text);
    if (const auto* command = FindCommand(name)) {
        return {.output = std::format("{}{}{}\n{}", name, command->signature.empty() ? "" : " ",
                                      command->signature, command->description)};
    }
    if (const auto* cvar = FindCvar(name)) {
        std::string detail(cvar->type);
        if (cvar->type == "float")
            detail += std::format(" ({}..{})", cvar->minimum, cvar->maximum);
        else if (cvar->type == "enum")
            detail += " (verbose|debug|info|warn|error|fatal)";
        return {.output = std::format("{}: {}\nDefault: {}\n{}", name, detail, cvar->defaultValue,
                                      cvar->description)};
    }
    return Unknown(args.front());
}

auto CvarList(std::string_view prefix, const ConsoleExecutionContext& ctx) -> Feedback {
    std::vector<std::array<std::string, 4>> rows;
    bool unavailable = false;
    for (const auto& cvar : kCvars) {
        if (!cvar.name.starts_with(prefix))
            continue;
        auto value = CvarValue(cvar, ctx);
        unavailable |= !value;
        rows.push_back({std::string(cvar.name), value.value_or("Unavailable"),
                        std::string(cvar.defaultValue), std::string(cvar.type)});
    }
    if (rows.empty())
        return Warning("0 variables");
    return {.output = Table<4>({"CVAR", "VALUE", "DEFAULT", "TYPE"}, rows),
            .level = unavailable ? Level::Warning : Level::Info};
}

auto ExecuteCommand(const CommandSpec& spec, std::span<const ConsoleToken> args,
                    const ConsoleExecutionContext& ctx, ConsoleService& service)
    -> std::optional<Feedback> {
    if (args.size() < spec.minimum || args.size() > spec.maximum)
        return Failure(std::format("Usage: {}{}{}", spec.name, spec.signature.empty() ? "" : " ",
                                   spec.signature));
    if (!spec.route.empty())
        return Route(spec, ctx);
    const auto first = args.empty() ? std::string_view{} : std::string_view(args.front().text);
    switch (spec.kind) {
    case Command::Help:
        return Help(args);
    case Command::Clear:
        service.ClearTranscript();
        return std::nullopt;
    case Command::Echo: {
        std::string output;
        for (std::size_t i = 0; i < args.size(); ++i) {
            if (i)
                output += ' ';
            output += args[i].text;
        }
        for (std::size_t i = 0; (i = output.find("\\n", i)) != std::string::npos; ++i)
            output.replace(i, 2, 1, '\n');
        return Feedback{.output = std::move(output)};
    }
    case Command::CvarList:
        return CvarList(Fold(first), ctx);
    case Command::Reset:
        if (const auto* cvar = FindCvar(Fold(first)))
            return SetCvar(*cvar, cvar->defaultValue, ctx);
        return Unknown(args.front(), true);
    case Command::History: {
        if (service.History().empty())
            return Warning("No history");
        std::string output;
        std::size_t i = 0;
        for (const auto& item : service.History()) {
            if (i)
                output += '\n';
            output += std::format("{:>3}  {}", ++i, item);
        }
        return Feedback{.output = std::move(output)};
    }
    case Command::ViewMode:
        return ViewMode(first, ctx);
    case Command::RenderInfo:
        return RenderInfo(ctx);
    default:
        if (auto* domain = LiveDomain(ctx); domain && domain->IsFrameActive())
            return SceneCommand(spec.kind, first, *domain);
        return Warning("Scene is unavailable.");
    }
}

auto Contiguous(std::size_t start, std::size_t length) -> std::vector<std::size_t> {
    std::vector<std::size_t> indices(length);
    std::iota(indices.begin(), indices.end(), start);
    return indices;
}

struct TextMatch {
    int rank = 0;
    std::vector<std::size_t> indices;
};

auto Match(std::string_view name, std::string_view query) -> std::optional<TextMatch> {
    const auto key = Fold(name);
    if (query.empty())
        return TextMatch{.rank = 5};
    if (key.starts_with(query))
        return TextMatch{.rank = key == query ? 0 : 2, .indices = Contiguous(0, query.size())};
    if (query.find('.') != std::string_view::npos) {
        std::vector<std::size_t> indices;
        std::size_t segment = 0;
        auto rest = query;
        while (!rest.empty() && segment < key.size()) {
            const auto dot = rest.find('.');
            const auto stem = rest.substr(0, dot);
            if (stem.empty())
                break;
            bool found = false;
            while (segment < key.size()) {
                const auto end = key.find('.', segment);
                const auto chunk = std::string_view(key).substr(
                    segment, end == std::string::npos ? end : end - segment);
                const auto start = segment;
                segment = end == std::string::npos ? key.size() : end + 1;
                if (chunk.starts_with(stem)) {
                    for (std::size_t i = 0; i < stem.size(); ++i)
                        indices.push_back(start + i);
                    found = true;
                    break;
                }
            }
            if (!found)
                break;
            if (dot == std::string_view::npos)
                return TextMatch{.rank = 1, .indices = std::move(indices)};
            rest.remove_prefix(dot + 1);
        }
    }
    if (const auto pos = key.find(query); pos != std::string::npos)
        return TextMatch{.rank = 3, .indices = Contiguous(pos, query.size())};
    std::vector<std::size_t> indices;
    std::size_t next = 0;
    for (const char c : query) {
        const auto found = key.find(c, next);
        if (found == std::string::npos)
            return std::nullopt;
        indices.push_back(found);
        next = found + 1;
    }
    return TextMatch{.rank = 4, .indices = std::move(indices)};
}

auto EntityArgument(Command command) -> bool {
    return command == Command::Select || command == Command::Hide || command == Command::Show ||
           command == Command::Lock || command == Command::Unlock;
}

} // namespace

auto LexConsoleLine(std::string_view line) -> Result<std::vector<ConsoleSegment>> {
    auto parsed = Parse(line);
    if (parsed.unclosed) {
        return Result<std::vector<ConsoleSegment>>::Err(
            ErrorCode::InvalidData, "Unclosed double quote.", ErrorSubsystem::Editor);
    }
    return Result<std::vector<ConsoleSegment>>::Ok(std::move(parsed.segments));
}

auto ConsoleService::Execute(std::string_view line, const ConsoleExecutionContext& ctx)
    -> ConsoleEntryRange {
    // Input may refer to an entry or a history item now being replaced.
    const auto input = std::string(line);
    if (Trim(input).empty())
        return {};
    const auto firstId = nextId_;
    ResetHistoryWalk();
    const auto parsed = LexConsoleLine(input);
    if (parsed.IsErr()) {
        Append({.command = input,
                .time = LocalTime(),
                .output = std::string(parsed.GetError().Message()),
                .level = Level::Error});
    } else {
        for (const auto& segment : parsed.Unwrap()) {
            if (segment.tokens.empty())
                continue;
            const auto start = std::chrono::steady_clock::now();
            const auto& token = segment.tokens.front();
            const auto command = Fold(token.text);
            const auto args = std::span{segment.tokens}.subspan(1);
            ConsoleScope scope = GuessScope(command);
            std::optional<Feedback> feedback;
            if (const auto* spec = FindCommand(command)) {
                scope = spec->scope;
                feedback = ExecuteCommand(*spec, args, ctx, *this);
            } else if (const auto* cvar = FindCvar(command)) {
                scope = cvar->scope;
                if (args.empty()) {
                    if (auto value = CvarValue(*cvar, ctx))
                        feedback = Feedback{.output = std::format("{} = {} (default {})", command,
                                                                  *value, cvar->defaultValue)};
                    else
                        feedback = Warning(command + " is unavailable.");
                } else if (args.size() == 1) {
                    feedback = SetCvar(*cvar, args.front().text, ctx);
                } else {
                    feedback = Failure(std::format("Usage: {} [value]", command));
                }
            } else {
                feedback = Unknown(token);
            }
            if (feedback) {
                const auto text = Trim(
                    std::string_view(input).substr(segment.start, segment.end - segment.start));
                ConsoleTranscriptEntry entry{.command = std::string(text),
                                             .scope = scope,
                                             .time = LocalTime(),
                                             .durationMs =
                                                 std::chrono::duration<double, std::milli>(
                                                     std::chrono::steady_clock::now() - start)
                                                     .count(),
                                             .output = std::move(feedback->output),
                                             .level = feedback->level};
                if (const auto& correction = feedback->correction) {
                    // The token offsets refer to the full input, but retry only the failed row.
                    const auto rowStart = static_cast<std::size_t>(text.data() - input.data());
                    entry.suggestedCommand = correction->name;
                    entry.suggestedLine = entry.command;
                    entry.suggestedLine.replace(correction->start - rowStart,
                                                correction->end - correction->start,
                                                correction->name);
                }
                Append(std::move(entry));
            }
        }
    }
    if (history_.empty() || input != history_.back())
        history_.push_back(input);
    return entries_.empty() || entries_.back().id < firstId
               ? ConsoleEntryRange{}
               : ConsoleEntryRange{std::max(entries_.front().id, firstId), entries_.back().id};
}

void ConsoleService::Append(ConsoleTranscriptEntry entry) {
    entry.id = nextId_++;
    if (entries_.size() == kTranscriptCapacity)
        entries_.erase(entries_.begin());
    entries_.push_back(std::move(entry));
}

auto ConsoleService::Transcript() const noexcept -> std::span<const ConsoleTranscriptEntry> {
    return entries_;
}

void ConsoleService::ClearTranscript() noexcept {
    entries_.clear();
}

void ConsoleService::SetExpanded(std::uint64_t id, bool expanded) noexcept {
    const auto row = std::ranges::find(entries_, id, &ConsoleTranscriptEntry::id);
    if (row != entries_.end())
        row->expanded = expanded;
}

auto ConsoleService::RelaxFiltersForEntries(ConsoleEntryRange entries, ConsoleFilters filters) const
    -> ConsoleFilterConflicts {
    ConsoleFilterConflicts conflicts;
    const auto query = Fold(Trim(filters.search));
    for (const auto& row : entries_) {
        if (row.id < entries.first || row.id > entries.last)
            continue;
        conflicts.scope |= filters.scope != Scope::All && row.scope != filters.scope;
        conflicts.errorsOnly |= filters.errorsOnly && row.level != Level::Error;
        conflicts.search |= !query.empty() && Fold(row.command).find(query) == std::string::npos &&
                            Fold(row.output).find(query) == std::string::npos &&
                            Fold(row.suggestedCommand).find(query) == std::string::npos;
    }
    return conflicts;
}

auto ConsoleService::History() const noexcept -> std::span<const std::string> {
    return history_;
}

void ConsoleService::ResetHistoryWalk() noexcept {
    historyCursor_.reset();
    historyDraft_.clear();
}

auto ConsoleService::WalkHistory(int step, std::string_view currentDraft)
    -> std::optional<std::string> {
    if (history_.empty() || step == 0)
        return std::nullopt;
    if (!historyCursor_) {
        if (step > 0)
            return std::nullopt;
        historyDraft_ = currentDraft;
        historyCursor_ = history_.size();
    }
    if (step < 0) {
        const auto count = static_cast<std::size_t>(-static_cast<std::int64_t>(step));
        *historyCursor_ -= std::min(count, *historyCursor_);
    } else {
        *historyCursor_ +=
            std::min(static_cast<std::size_t>(step), history_.size() - *historyCursor_);
    }
    if (*historyCursor_ == history_.size()) {
        auto draft = std::move(historyDraft_);
        ResetHistoryWalk();
        return draft;
    }
    return history_[*historyCursor_];
}

auto ConsoleService::ReverseHistory(std::string_view query) const
    -> std::vector<ConsoleHistoryMatch> {
    const auto needle = Fold(query);
    std::unordered_set<std::string_view> seen;
    std::vector<ConsoleHistoryMatch> result;
    for (auto it = history_.rbegin(); it != history_.rend(); ++it) {
        if (!seen.insert(*it).second)
            continue;
        if (const auto start = Fold(*it).find(needle); start != std::string::npos)
            result.push_back({*it, Contiguous(start, needle.size())});
    }
    return result;
}

auto ConsoleService::Complete(std::string_view input, ConsoleScope preferred,
                              const ConsoleExecutionContext& ctx) const -> ConsoleCompletionResult {
    const auto parsed = Parse(input);
    const auto& tokens = parsed.segments.back().tokens;
    ConsoleCompletionResult result{
        .replaceStart = input.size(),
        .replaceEnd = input.size(),
        .isArgument = !tokens.empty() && (tokens.size() > 1 || tokens.front().end < input.size())};
    if (tokens.size() > 2 || (tokens.size() == 2 && tokens.back().end < input.size()))
        return result;
    std::string query;
    if (!tokens.empty() && (!result.isArgument || tokens.size() == 2)) {
        const auto& token = tokens.back();
        query = Fold(token.text);
        result.replaceStart = token.start;
        result.replaceEnd = token.end;
    }
    struct Ranked {
        ConsoleCompletionItem item;
        int rank;
    };
    std::vector<Ranked> ranked;
    const auto add = [&](ConsoleCompletionKind kind, std::string_view name, std::string signature,
                         std::string_view description, ConsoleScope scope) {
        if (auto match = Match(name, query))
            ranked.push_back({{kind, std::string(name), std::move(signature),
                               std::string(description), scope, std::move(match->indices)},
                              match->rank});
    };
    const auto addCommand = [&](const CommandSpec& command) {
        add(ConsoleCompletionKind::Command, command.name, std::string(command.signature),
            command.description, command.scope);
    };
    const auto addCvar = [&](const CvarSpec& cvar) {
        add(ConsoleCompletionKind::CVar, cvar.name, CvarCompletionValue(cvar, ctx),
            cvar.description, cvar.scope);
    };
    const auto head = tokens.empty() ? std::string{} : Fold(tokens.front().text);
    if (!result.isArgument || head == "help" || head == "reset") {
        if (head != "reset" || !result.isArgument)
            for (const auto& command : kCommands)
                addCommand(command);
        for (const auto& cvar : kCvars)
            addCvar(cvar);
    } else if (const auto* command = FindCommand(head)) {
        if (EntityArgument(command->kind)) {
            if (const auto* domain = LiveDomain(ctx)) {
                const auto& world = *domain->SceneWorld();
                std::unordered_set<std::string> names;
                for (auto handle : SceneHandles(world)) {
                    if (const auto id = world.GetSceneId(handle)) {
                        const auto name = EntityName(world, handle, *id);
                        if (names.insert(Fold(name)).second)
                            add(ConsoleCompletionKind::Argument, name, EntityType(world, handle),
                                {}, Scope::Scene);
                    }
                }
            }
        } else if (command->kind == Command::ViewMode) {
            for (auto mode : kViewModes)
                add(ConsoleCompletionKind::Argument, mode, {}, "Viewport mode", Scope::Render);
        }
    } else if (const auto* cvar = FindCvar(head)) {
        if (cvar->type == "bool") {
            for (auto value : {"true", "false"})
                add(ConsoleCompletionKind::Argument, value, {}, "Boolean", cvar->scope);
        } else if (cvar->kind == Cvar::Log) {
            for (auto value : kLogLevels)
                add(ConsoleCompletionKind::Argument, value, {}, "Log level", cvar->scope);
        }
    }
    std::ranges::sort(ranked, [preferred](const Ranked& a, const Ranked& b) {
        return std::tuple{a.rank != 0, preferred != Scope::All && preferred != a.item.scope, a.rank,
                          std::string_view{a.item.name}} <
               std::tuple{b.rank != 0, preferred != Scope::All && preferred != b.item.scope, b.rank,
                          std::string_view{b.item.name}};
    });
    result.items.reserve(ranked.size());
    for (auto& candidate : ranked) {
        result.hasCvarValues |= candidate.item.kind == ConsoleCompletionKind::CVar;
        result.items.push_back(std::move(candidate.item));
    }
    return result;
}

void ConsoleService::RefreshCompletionValues(ConsoleCompletionResult& result,
                                             const ConsoleExecutionContext& ctx) const {
    if (!result.hasCvarValues)
        return;
    for (auto& item : result.items) {
        if (item.kind == ConsoleCompletionKind::CVar) {
            if (const auto* cvar = FindCvar(item.name))
                item.signatureOrValue = CvarCompletionValue(*cvar, ctx);
        }
    }
}

auto ApplyCompletion(std::string_view input, const ConsoleCompletionResult& result,
                     std::size_t index) -> std::string {
    if (index >= result.items.size() || result.replaceStart > result.replaceEnd ||
        result.replaceEnd > input.size())
        return std::string(input);
    const auto& name = result.items[index].name;
    return std::string(input.substr(0, result.replaceStart)) +
           (result.isArgument ? QuotedArgument(name) : name) +
           std::string(input.substr(result.replaceEnd));
}

auto ComputeGhostSuffix(std::string_view input, const ConsoleCompletionResult& result,
                        std::size_t index) -> std::string {
    const auto completed = ApplyCompletion(input, result, index);
    return completed.size() > input.size() &&
                   Fold(std::string_view(completed).substr(0, input.size())) == Fold(input)
               ? completed.substr(input.size())
               : std::string{};
}

} // namespace duct::editor
