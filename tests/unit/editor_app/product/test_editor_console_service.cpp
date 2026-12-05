#include "editor-app/app/product/diagnostics/editor_console_service.h"
#include "editor-app/app/product/diagnostics/editor_console_session.h"
#include "editor-app/app/product/editor_domain_session.h"
#include "editor-app/app/product/interaction/editor_scene_edit_coordinator.h"
#include "editor-app/app/workbench/document/editor_scene_document_controller.h"
#include "editor-app/app/workbench/document/editor_scene_file_io.h"
#include "editor-app/app/workbench/viewport/editor_viewport_controller.h"
#include "engine/core/config/project_config.h"
#include "engine/core/error/error.h"
#include "engine/core/log/log.h"
#include "engine/core/log/recent_log.h"
#include "engine/core/math/angle.h"
#include "engine/core/reflection/type_registry.h"
#include "engine/ecs/world.h"
#include "engine/jobs/job_system.h"
#include "engine/scene/scene_serializer.h"
#include "engine/scene/scene_world.h"
#include "engine/ui/editor_framework/edit_context.h"
#include "engine/ui/editor_framework/editor_services.h"
#include "engine/ui/editor_framework/editor_viewport_camera_tuning.h"
#include "tests/shared/rendering/mock_rhi_device.h"
#include "tests/shared/temp_dir.h"
#include "tests/unit/editor_app/assets/editor_box_resource_test_support.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace duct::editor {
namespace {

using Level = ConsoleEntryLevel;
using Scope = ConsoleScope;

TEST(EditorConsoleService, LexesQuotedArgumentsAndPreservesByteRanges) {
    constexpr std::string_view line = R"( scene.select "Arch; \"Bay\" \\ 01"; ; echo "")";
    const auto parsed = LexConsoleLine(line);
    ASSERT_TRUE(parsed.IsOk());
    const auto& parts = parsed.Unwrap();
    ASSERT_EQ(parts.size(), 3U);
    ASSERT_EQ(parts[0].tokens.size(), 2U);
    const auto& entity = parts[0].tokens[1];
    EXPECT_EQ(entity.text, "Arch; \"Bay\" \\ 01");
    EXPECT_EQ(line.substr(entity.start, entity.end - entity.start), R"("Arch; \"Bay\" \\ 01")");
    EXPECT_EQ(parts[0].start, 0U);
    EXPECT_EQ(parts[0].end, entity.end);
    EXPECT_TRUE(parts[1].tokens.empty());
    ASSERT_EQ(parts[2].tokens.size(), 2U);
    EXPECT_TRUE(parts[2].tokens[1].text.empty());
    EXPECT_EQ(parts[2].end, line.size());

    const auto incomplete = LexConsoleLine(R"(echo a; echo "b)");
    ASSERT_TRUE(incomplete.IsErr());
    EXPECT_EQ(incomplete.GetError().Message(), "Unclosed double quote.");
    ConsoleService service;
    bool overlay = false;
    const auto rejected =
        service.Execute(R"(view.stats true; echo "unfinished)", {.statsOverlay = &overlay});
    EXPECT_FALSE(overlay);
    ASSERT_EQ(rejected.first, rejected.last);
    ASSERT_EQ(service.Transcript().size(), 1U);
    EXPECT_EQ(service.Transcript().front().level, Level::Error);
}

TEST(EditorConsoleService, TranscriptRangeSurvivesClearAndEvictionAndRelaxesOnlyConflicts) {
    ConsoleService service;
    const auto first = service.Execute("echo one", {}).first;
    const auto fresh = service.Execute("echo discarded; clear; echo result; view.stats", {});
    ASSERT_NE(fresh.first, 0U);
    EXPECT_GT(fresh.first, first);
    ASSERT_EQ(service.Transcript().size(), 2U);
    EXPECT_EQ(fresh.first, service.Transcript().front().id);
    EXPECT_EQ(fresh.last, service.Transcript().back().id);
    EXPECT_EQ(service.Transcript().front().output, "result");
    const auto conflicts = service.RelaxFiltersForEntries(
        fresh, {.scope = Scope::Render, .errorsOnly = true, .search = "result"});
    EXPECT_TRUE(conflicts.scope);
    EXPECT_TRUE(conflicts.errorsOnly);
    EXPECT_TRUE(conflicts.search);
    const auto matching = service.RelaxFiltersForEntries(
        {fresh.first, fresh.first}, {.scope = Scope::Editor, .search = "RESULT"});
    EXPECT_FALSE(matching.scope || matching.search || matching.errorsOnly);
    for (int i = 0; i < 260; ++i)
        (void)service.Execute("echo new", {});
    ASSERT_EQ(service.Transcript().size(), 256U);
    EXPECT_EQ(service.Transcript().front().id + 255, service.Transcript().back().id);
    EXPECT_EQ(service.Transcript().back().time.size(), 8U);
    EXPECT_GE(service.Transcript().back().durationMs, 0);
    service.SetExpanded(service.Transcript().back().id, true);
    EXPECT_TRUE(service.Transcript().back().expanded);
}

TEST(EditorConsoleService, HistoryDeduplicatesConsecutiveLinesAndRestoresExactDraft) {
    ConsoleService service;
    (void)service.Execute("history", {});
    ASSERT_EQ(service.Transcript().back().output, "No history");
    EXPECT_EQ(service.Transcript().back().level, Level::Warning);
    (void)service.Execute("echo a\\nb", {});
    EXPECT_EQ(service.Transcript().back().output, "a\nb");
    (void)service.Execute("echo a\\nb", {});
    (void)service.Execute(" \t ", {});
    ASSERT_EQ(service.History().size(), 2U);
    (void)service.Execute("echo b", {});
    (void)service.Execute("echo a\\nb", {});
    const auto matches = service.ReverseHistory("ECHO");
    ASSERT_EQ(matches.size(), 2U);
    EXPECT_EQ(matches[0].line, "echo a\\nb");
    EXPECT_EQ(matches[0].matchIndices, (std::vector<std::size_t>{0, 1, 2, 3}));
    service.ClearTranscript();
    EXPECT_EQ(service.History().size(), 4U);
    EXPECT_EQ(service.WalkHistory(-1, "  partial  "), "echo a\\nb");
    EXPECT_EQ(service.WalkHistory(-1, "ignored"), "echo b");
    EXPECT_EQ(service.WalkHistory(2, "ignored"), "  partial  ");
    EXPECT_FALSE(service.WalkHistory(1, "  partial  "));
    (void)service.Execute("clear", {});
    EXPECT_EQ(service.History().back(), "clear");
    EXPECT_TRUE(service.Transcript().empty());
    (void)service.Execute("history", {});
    EXPECT_NE(service.Transcript().back().output.find("  5  clear"), std::string::npos);
}

TEST(EditorConsoleService, CompletionAndSpellingKeepUntouchedBytes) {
    ConsoleService service;
    const auto found = service.Complete("echo ok; c.f", Scope::All, {});
    ASSERT_FALSE(found.items.empty());
    EXPECT_EQ(found.items.front().name, "cam.fov");
    EXPECT_EQ(found.items.front().kind, ConsoleCompletionKind::CVar);
    EXPECT_EQ(found.items.front().matchIndices, (std::vector<std::size_t>{0, 4}));
    EXPECT_EQ(ApplyCompletion("echo ok; c.f", found, 0), "echo ok; cam.fov");
    EXPECT_TRUE(ComputeGhostSuffix("echo ok; c.f", found).empty());
    const auto prefix = service.Complete("cam.bo", Scope::All, {});
    EXPECT_EQ(ComputeGhostSuffix("cam.bo", prefix), "ost");
    const auto list = service.Complete("", Scope::Render, {});
    ASSERT_FALSE(list.items.empty());
    EXPECT_EQ(list.items.front().scope, Scope::Render);
    const auto view = service.Complete("v.m", Scope::All, {});
    ASSERT_FALSE(view.items.empty());
    EXPECT_EQ(view.items.front().name, "view.mode");
    const auto modes = service.Complete("view.mode ", Scope::All, {});
    ASSERT_EQ(modes.items.size(), 2U);
    EXPECT_TRUE(modes.isArgument);
    const auto boolean = service.Complete("view.grid f", Scope::All, {});
    ASSERT_EQ(boolean.items.size(), 1U);
    EXPECT_EQ(boolean.items.front().name, "false");
    EXPECT_EQ(service.Complete("log.level ", Scope::All, {}).items.size(), 6U);
    const auto reset = service.Complete("reset view.", Scope::All, {});
    EXPECT_EQ(reset.items.size(), 6U);
    const auto help = service.Complete("help scene.st", Scope::All, {});
    ASSERT_FALSE(help.items.empty());
    EXPECT_EQ(help.items.front().name, "scene.stats");

    const auto range = service.Execute("echo ok; cam.fo  75 ; echo done", {});
    ASSERT_EQ(range.last - range.first, 2U);
    const auto& typo = service.Transcript()[1];
    EXPECT_EQ(typo.suggestedCommand, "cam.fov");
    EXPECT_EQ(typo.suggestedLine, "cam.fov  75");
    (void)service.Execute("reset cam.bosot", {});
    EXPECT_EQ(service.Transcript().back().suggestedLine, "reset cam.boost");
    (void)service.Execute(R"(echo ok;  help "echp"  ; echo done)", {});
    ASSERT_EQ(service.Transcript().size(), 7U);
    EXPECT_EQ(service.Transcript()[5].suggestedLine, "help echo");
}

TEST(EditorConsoleService, LogCvarReadsAndUpdatesTheGlobalLoggerThreshold) {
    struct RestoreLogLevel {
        log::Level level;
        ~RestoreLogLevel() { log::SetLevel(level); }
    };
    const RestoreLogLevel restore{log::GetLevel()};
    ConsoleService service;
    const auto run = [&](std::string_view input) -> const ConsoleTranscriptEntry& {
        (void)service.Execute(input, {});
        return service.Transcript().back();
    };
    ASSERT_TRUE(log::Init({.enableConsoleSink = false, .enableFileSink = false}).IsOk());
    log::SetLevel(log::Level::Debug);
    EXPECT_EQ(run("log.level").output, "log.level = debug (default info)");
    log::SetLevel(log::Level::Warn);
    EXPECT_EQ(run("log.level").output, "log.level = warn (default info)");
    EXPECT_EQ(run("log.level error").level, Level::Success);
    EXPECT_EQ(log::GetLevel(), log::Level::Error);
    EXPECT_EQ(run("log.level").output, "log.level = error (default info)");
    const auto before = log::SnapshotRecentEntries().nextSequence;
    log::Write(log::Level::Info, {"ConsoleTest"}, "suppressed");
    EXPECT_EQ(log::SnapshotRecentEntries().nextSequence, before);
    EXPECT_EQ(run("reset log.level").level, Level::Success);
    EXPECT_EQ(log::GetLevel(), log::Level::Info);
    log::Write(log::Level::Info, {"ConsoleTest"}, "visible");
    EXPECT_GT(log::SnapshotRecentEntries().nextSequence, before);
    EXPECT_TRUE(log::Shutdown().IsOk());
}

class RealConsole : public ::testing::Test {
  protected:
    void SetUp() override {
        auto path = tests::TempDir::Create("editor-console");
        ASSERT_TRUE(path.IsOk());
        directory_.emplace(std::move(path).Unwrap());
        const auto& root = directory_->Path();
        project_ = {.id = {0xb017, 0x9944},
                    .name = "Console",
                    .projectPath = root / "Console.ductproj",
                    .projectRoot = root,
                    .contentRoot = root / "Content",
                    .defaultScene = "Main.ductscene"};
        ASSERT_TRUE(std::filesystem::create_directory(project_.contentRoot));
        ASSERT_TRUE(jobs_.Initialize({.singleThread = true}).IsOk());
        ASSERT_TRUE(resources_.Initialize().IsOk());
        ASSERT_TRUE(resources_.vfs.Mount({"/project", project_.contentRoot}).IsOk());
        engine_ = {
            .project = &project_, .world = &ecs_, .sceneWorld = &world_, .jobSystem = &jobs_};
        resources_.Bind(engine_);
        const auto initialized = domain_.Initialize(engine_);
        ASSERT_TRUE(initialized.IsOk()) << FormatError(initialized.GetError());
        const auto frame = domain_.BeginFrame(engine_);
        ASSERT_TRUE(frame.IsOk()) << FormatError(frame.GetError());
    }

    void TearDown() override {
        if (domain_.IsFrameActive())
            EXPECT_TRUE(domain_.EndFrame().IsOk());
        domain_.Shutdown();
        EXPECT_TRUE(jobs_.Shutdown().IsOk());
    }

    auto Run(std::string_view input) -> const ConsoleTranscriptEntry& {
        (void)console_.Execute(input, Context());
        return console_.Transcript().back();
    }

    auto Context() -> ConsoleExecutionContext {
        return {.domain = &domain_,
                .rhiDevice = &device_,
                .services = &services_,
                .statsOverlay = &overlay_};
    }

    void RetrySuggestion(std::uint64_t id) {
        ConsoleUiState ui;
        const std::array<ConsoleIntent, 2> intents{
            ConsoleEntryActionIntent{.id = id, .action = ConsoleRowAction::Suggest},
            ConsoleKeyIntent{ConsoleKey::Enter}};
        ApplyConsoleIntents(ui, console_, Context(), nullptr, intents);
    }

    auto Create(std::string name) -> ecs::EntityHandle {
        auto result = world_.CreateEntity();
        EXPECT_TRUE(result.IsOk());
        const auto entity = result.Unwrap();
        EXPECT_TRUE(world_.SetName(entity, std::move(name)).IsOk());
        return entity;
    }

    std::optional<tests::TempDir> directory_;
    config::Project project_;
    jobs::JobSystem jobs_;
    ecs::World ecs_;
    scene::World world_{ecs_};
    test_support::BoxResourceHarness resources_;
    tests::rendering::MockDevice device_;
    app::EngineContext engine_;
    DomainSession domain_;
    editor_framework::Services services_;
    bool overlay_ = false;
    ConsoleService console_;
};

TEST_F(RealConsole, ScenePopupReusesTheDrawnCandidatesAndRefreshesAfterSceneEdits) {
    const auto alpha = Create("Alpha");
    const auto bravo = Create("Bravo");
    ConsoleUiState ui;
    ConsolePaneProjection projection;
    const auto apply = [&](ConsoleIntent intent) {
        ApplyConsoleIntents(ui, console_, Context(), nullptr, std::span{&intent, 1});
    };
    const auto build = [&] { return projection.Build(ui, console_, Context()); };
    apply(SetConsoleDraftIntent{"scene.select "});
    ASSERT_EQ(build().candidates.size(), 2U);
    ASSERT_EQ(ui.popupCandidates.refreshCount, 1U);
    for (int frame = 0; frame < 5; ++frame) {
        EXPECT_EQ(build().candidates.size(), 2U);
        apply(ConsoleKeyIntent{ConsoleKey::Down});
        EXPECT_EQ(build().popupActive, 1U);
        apply(ConsoleKeyIntent{ConsoleKey::Up});
        EXPECT_EQ(build().popupActive, 0U);
    }
    apply(ConsoleKeyIntent{ConsoleKey::Down});
    ASSERT_EQ(build().candidates[1].name, "Bravo");
    ASSERT_TRUE(world_.SetName(bravo, "Zulu").IsOk());
    apply(SelectConsoleCandidateIntent{1});
    EXPECT_EQ(ui.draft, "scene.select Bravo");
    EXPECT_EQ(ui.popupCandidates.refreshCount, 1U);

    apply(SetConsoleDraftIntent{"scene.select Z"});
    ASSERT_EQ(build().candidates.size(), 1U);
    EXPECT_EQ(build().candidates[0].name, "Zulu");
    EXPECT_EQ(ui.popupCandidates.refreshCount, 2U);
    apply(SetConsoleDraftIntent{"scene.select "});
    ASSERT_EQ(build().candidates.size(), 2U);
    ASSERT_TRUE(world_.SetName(alpha, "Charlie").IsOk());
    EXPECT_EQ(build().candidates[0].name, "Charlie");
    EXPECT_EQ(ui.popupCandidates.refreshCount, 4U);

    const auto added = Create("Delta");
    ASSERT_EQ(build().candidates.size(), 3U);
    EXPECT_EQ(build().candidates[1].name, "Delta");
    EXPECT_EQ(ui.popupCandidates.refreshCount, 5U);
    ASSERT_TRUE(world_.DestroyEntity(added).IsOk());
    EXPECT_EQ(build().candidates.size(), 2U);
    EXPECT_EQ(ui.popupCandidates.refreshCount, 6U);

    ecs::World otherStorage;
    scene::World other(otherStorage);
    const auto entity = other.CreateEntity().Unwrap();
    ASSERT_TRUE(other.SetName(entity, "Other Scene").IsOk());
    core::TypeRegistry types;
    scene::Serializer serializer(types);
    const auto path = project_.contentRoot / "Other.ductscene";
    const auto bytes = serializer.Save(other);
    ASSERT_TRUE(bytes.IsOk()) << bytes.GetError().Message();
    ASSERT_TRUE(WriteBinaryFileAtomic(path, bytes.Unwrap()).IsOk());
    SceneDocumentController controller({.documents = &domain_.Documents(),
                                        .sceneWorld = &world_,
                                        .serializer = &serializer,
                                        .commandStack = &domain_.EditContext().commandStack,
                                        .sceneEdit = &domain_.SceneEdit(),
                                        .binding = &domain_.SceneBinding(),
                                        .projectSession = &domain_.ProjectSession(),
                                        .projectAssets = &domain_.ProjectAssets()});
    const auto opened = controller.OpenScene(path, OpenSceneDirtyPolicy::ReplaceDirty);
    ASSERT_TRUE(opened.IsOk()) << opened.GetError().Message();
    ASSERT_EQ(opened.Unwrap().status, OpenSceneDocumentStatus::Opened);
    ASSERT_EQ(build().candidates.size(), 1U);
    EXPECT_EQ(build().candidates[0].name, "Other Scene");
    EXPECT_EQ(ui.popupCandidates.refreshCount, 7U);
}

TEST(EditorConsoleService, PopupTracksHistoryAndKeepsCvarValuesLiveWithoutRebuilding) {
    bool overlay = false;
    ConsoleExecutionContext context{.statsOverlay = &overlay};
    ConsoleService service;
    ConsoleUiState ui;
    ConsolePaneProjection projection;
    const auto apply = [&](ConsoleIntent intent) {
        ApplyConsoleIntents(ui, service, context, nullptr, std::span{&intent, 1});
    };
    const auto build = [&] { return projection.Build(ui, service, context); };
    (void)service.Execute("echo first", context);
    apply(ConsoleKeyIntent{ConsoleKey::Reverse});
    ASSERT_EQ(build().candidates.size(), 1U);
    EXPECT_EQ(build().candidates[0].name, "echo first");
    EXPECT_EQ(ui.popupCandidates.refreshCount, 1U);
    (void)service.Execute("echo second", context);
    ASSERT_EQ(build().candidates.size(), 2U);
    EXPECT_EQ(build().candidates[0].name, "echo second");
    EXPECT_EQ(ui.popupCandidates.refreshCount, 2U);
    apply(ConsoleKeyIntent{ConsoleKey::Down});
    apply(ConsoleKeyIntent{ConsoleKey::Right});
    EXPECT_EQ(ui.draft, "echo first");
    EXPECT_EQ(ui.popupCandidates.refreshCount, 2U);

    apply(SetConsoleDraftIntent{"view.stats"});
    ASSERT_FALSE(build().candidates.empty());
    EXPECT_EQ(build().candidates[0].signature, "false (default false)");
    overlay = true;
    EXPECT_EQ(build().candidates[0].signature, "true (default false)");
    EXPECT_EQ(ui.popupCandidates.refreshCount, 3U);
}

TEST_F(RealConsole, SceneQueriesAndEntityCommandsUseAuthoredOrderAndEffectiveState) {
    const auto root = Create("Z Arch");
    const auto child = Create(R"(Arch Bay "01"; West)");
    const auto other = Create("A Props");
    ASSERT_TRUE(world_.SetParent(child, root).IsOk());
    const auto id = *world_.GetSceneId(child);
    const auto layer = world_.CreateLayer("Architecture", {20, 30, 40});
    ASSERT_TRUE(layer.IsOk());
    ASSERT_TRUE(world_.SetEntityLayer(id, layer.Unwrap()).IsOk());
    ASSERT_TRUE(
        world_.CreateSelectionSet("Hero", std::array{id, *world_.GetSceneId(other)}).IsOk());

    const auto listing = Run("scene.list").output;
    EXPECT_LT(listing.find("Z Arch"), listing.find("Arch Bay"));
    EXPECT_LT(listing.find("Arch Bay"), listing.find("A Props"));
    EXPECT_NE(listing.find("Architecture"), std::string::npos);
    EXPECT_EQ(Run("scene.list nonexistent").level, Level::Warning);
    EXPECT_NE(Run("scene.layers").output.find("Architecture | 1"), std::string::npos);
    EXPECT_NE(Run("scene.sets").output.find("Hero | 2"), std::string::npos);

    const auto completion =
        console_.Complete("scene.select Arch", Scope::Scene, {.domain = &domain_});
    ASSERT_FALSE(completion.items.empty());
    EXPECT_EQ(completion.items.front().name, R"(Arch Bay "01"; West)");
    EXPECT_EQ(Run(ApplyCompletion("scene.select Arch", completion, 0)).level, Level::Success);
    EXPECT_EQ(domain_.SceneEdit().PrimarySceneEntity(), id);
    EXPECT_EQ(Run(R"(scene.select "arch bay \"01\"; west")").level, Level::Success);
    EXPECT_EQ(Run("scene.deselect").level, Level::Success);
    EXPECT_FALSE(domain_.SceneEdit().PrimarySceneEntity());

    EXPECT_EQ(Run(R"(scene.hide "Z Arch")").level, Level::Success);
    EXPECT_TRUE(domain_.SceneEdit().EffectiveHiddenSceneIds().contains(id));
    EXPECT_EQ(Run(R"(scene.show "Z Arch")").level, Level::Success);
    EXPECT_FALSE(domain_.SceneEdit().EffectiveHiddenSceneIds().contains(id));
    EXPECT_EQ(Run(R"(scene.hide "Z Arch")").level, Level::Success);
    EXPECT_EQ(Run(R"(scene.lock "Z Arch")").level, Level::Success);
    EXPECT_TRUE(domain_.SceneEdit().FindLockSource(id));
    EXPECT_NE(
        Run("scene.stats").output.find("Entities: 3\nVisible: 1\nLocked: 2\nLayers: 2\nSets: 1"),
        std::string::npos);
    EXPECT_EQ(Run(R"(scene.unlock "Z Arch")").level, Level::Success);
    EXPECT_FALSE(domain_.SceneEdit().FindLockSource(id));
    EXPECT_EQ(Run(R"(scene.lock "Z Arch")").level, Level::Success);
    EXPECT_EQ(Run("scene.show_all").level, Level::Success);
    EXPECT_EQ(Run("scene.unlock_all").level, Level::Success);
    EXPECT_TRUE(domain_.SceneEdit().EffectiveHiddenSceneIds().empty());
    EXPECT_FALSE(domain_.SceneEdit().FindLockSource(id));
}

TEST_F(RealConsole, CvarsReadAndWriteLiveViewportAndCamera) {
    auto& view = domain_.Viewport();
    const auto slot = view.DisplayActiveSlot();
    using Getter = bool (ViewportController::*)(std::size_t) const noexcept;
    struct Flag {
        std::string_view key;
        Getter get;
        bool def;
    };
    constexpr std::array flags{
        Flag{"view.grid", &ViewportController::GridVisible, true},
        Flag{"view.bounds", &ViewportController::BoundsVisible, false},
        Flag{"view.icons", &ViewportController::IconsVisible, true},
        Flag{"view.probes", &ViewportController::ReflectionProbesVisible, false},
        Flag{"view.irradiance", &ViewportController::IrradianceVolumesVisible, false},
    };
    for (const auto& flag : flags) {
        SCOPED_TRACE(flag.key);
        const auto name = std::string(flag.key);
        EXPECT_EQ(Run(name + (flag.def ? " false" : " true")).level, Level::Success);
        EXPECT_EQ((view.*flag.get)(slot), !flag.def);
        EXPECT_NE(Run(name).output.find(flag.def ? "= false" : "= true"), std::string::npos);
        EXPECT_EQ(Run("reset " + name).level, Level::Success);
        EXPECT_EQ((view.*flag.get)(slot), flag.def);
    }
    EXPECT_EQ(Run("view.stats true").level, Level::Success);
    EXPECT_TRUE(overlay_);
    EXPECT_EQ(Run("view.stats maybe").level, Level::Error);
    EXPECT_TRUE(overlay_);
    EXPECT_EQ(Run("reset view.stats").level, Level::Success);
    EXPECT_FALSE(overlay_);
    EXPECT_EQ(Run("cam.fov 82.5").level, Level::Success);
    EXPECT_NEAR(math::RadiansToDegrees(view.ActiveCamera().horizontalFovRadians), 82.5F, .001F);
    EXPECT_EQ(Run("cam.fov 121").level, Level::Error);
    EXPECT_EQ(Run("cam.fov nan").level, Level::Error);
    EXPECT_EQ(Run("cam.speed +12").level, Level::Success);
    EXPECT_EQ(domain_.CameraTuning().moveSpeed, 12);
    EXPECT_EQ(Run("cam.speed .001").level, Level::Error);
    EXPECT_EQ(Run("cam.boost 7").level, Level::Success);
    EXPECT_EQ(domain_.CameraTuning().boostMultiplier, 7);
    EXPECT_EQ(Run("cam.boost 20.1").level, Level::Error);
    (void)Run("reset cam.fov; reset cam.speed; reset cam.boost");
    EXPECT_NEAR(math::RadiansToDegrees(view.ActiveCamera().horizontalFovRadians), 90.0F, .001F);
    EXPECT_EQ(domain_.CameraTuning().moveSpeed, 5);
    EXPECT_EQ(domain_.CameraTuning().boostMultiplier, 4);
    EXPECT_NE(Run("help cam.fov").output.find("20..120"), std::string::npos);
    EXPECT_NE(Run("cvar.list cam.").output.find("cam.boost"), std::string::npos);
}

TEST_F(RealConsole, RouterCommandsUseAvailabilityAndRealDocumentHistory) {
    EXPECT_EQ(Run("editor.undo").output, "Nothing to undo");
    EXPECT_EQ(console_.Transcript().back().level, Level::Warning);
    EXPECT_EQ(Run("editor.redo").output, "Nothing to redo");
    EXPECT_EQ(Run("scene.frame").level, Level::Warning);
    ASSERT_TRUE(domain_.SceneEdit().CreateEmpty().IsOk());
    EXPECT_EQ(world_.EntityCount(), 1U);
    ASSERT_TRUE(domain_.Viewport().RenderSize(0, 1280, 720).IsOk());
    EXPECT_EQ(Run("scene.frame").level, Level::Success);
    EXPECT_EQ(Run("scene.frame_all").level, Level::Success);
    EXPECT_EQ(Run("editor.undo").level, Level::Success);
    EXPECT_EQ(world_.EntityCount(), 0U);
    EXPECT_EQ(Run("editor.redo").level, Level::Success);
    EXPECT_EQ(world_.EntityCount(), 1U);
    EXPECT_EQ(Run("editor.save").level, Level::Success);
    EXPECT_TRUE(std::filesystem::is_regular_file(project_.contentRoot / project_.defaultScene));
    EXPECT_EQ(Run("editor.save").output, "No unsaved changes");
}

TEST_F(RealConsole, RetryingAnUnknownCommandDoesNotRepeatNeighboringCommands) {
    ASSERT_TRUE(domain_.SceneEdit().CreateEmpty().IsOk());
    ASSERT_TRUE(domain_.SceneEdit().CreateEmpty().IsOk());
    ASSERT_EQ(world_.EntityCount(), 2U);

    constexpr auto input = R"(editor.undo;   echp  "hello; world"  ; echo done)";
    EXPECT_EQ(Run(input).output, "done");
    ASSERT_EQ(world_.EntityCount(), 1U);
    ASSERT_EQ(console_.Transcript().size(), 3U);
    EXPECT_EQ(console_.History().back(), input);
    const auto& failed = console_.Transcript()[1];
    ASSERT_EQ(failed.level, Level::Error);
    RetrySuggestion(failed.id);

    EXPECT_EQ(world_.EntityCount(), 1U);
    ASSERT_EQ(console_.Transcript().size(), 4U);
    EXPECT_EQ(console_.Transcript().back().output, "hello; world");
}

TEST_F(RealConsole, RetryingResetWithACorrectedCvarDoesNotRepeatUndo) {
    ASSERT_TRUE(domain_.SceneEdit().CreateEmpty().IsOk());
    ASSERT_TRUE(domain_.SceneEdit().CreateEmpty().IsOk());
    ASSERT_EQ(world_.EntityCount(), 2U);
    ASSERT_EQ(Run("cam.fov 82.5").level, Level::Success);

    constexpr auto input = "editor.undo; \t reset   cam.fvo  ";
    const auto& failed = Run(input);
    ASSERT_EQ(failed.level, Level::Error);
    ASSERT_EQ(world_.EntityCount(), 1U);
    EXPECT_EQ(console_.History().back(), input);
    RetrySuggestion(failed.id);

    EXPECT_EQ(world_.EntityCount(), 1U);
    EXPECT_EQ(console_.Transcript().back().level, Level::Success);
    EXPECT_NEAR(math::RadiansToDegrees(domain_.Viewport().ActiveCamera().horizontalFovRadians),
                90.0F, .001F);
}

TEST_F(RealConsole, RendererReportsDeviceAndChecksWireframeCapability) {
    auto& view = domain_.Viewport();
    const auto slot = view.DisplayActiveSlot();
    ASSERT_TRUE(view.SetRenderMode(slot, ViewportRenderMode::Wireframe).IsOk());
    EXPECT_EQ(Run("view.mode lit").level, Level::Success);
    EXPECT_EQ(view.State().renderModes[slot], ViewportRenderMode::Lit);
    EXPECT_EQ(Run("view.mode wireframe").level, Level::Error);
    EXPECT_EQ(view.State().renderModes[slot], ViewportRenderMode::Lit);
    const auto info = Run("render.info").output;
    EXPECT_NE(info.find("Backend: Vulkan"), std::string::npos);
    EXPECT_NE(info.find("Viewport: lit"), std::string::npos);
    EXPECT_NE(info.find("PlayMode: Edit"), std::string::npos);
    EXPECT_NE(info.find("view.stats: false"), std::string::npos);
    (void)console_.Execute("render.info", {});
    EXPECT_NE(console_.Transcript().back().output.find("Backend: Unavailable"), std::string::npos);
    EXPECT_EQ(console_.Transcript().back().level, Level::Warning);
}

} // namespace
} // namespace duct::editor
