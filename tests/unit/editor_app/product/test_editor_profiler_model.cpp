#include "editor-app/app/product/editor_profiler_model.h"

#include <gtest/gtest.h>

#include <algorithm>

#if defined(_MSC_VER) && defined(_DEBUG)
#include <crtdbg.h>
#endif

namespace {
using namespace duct;
using editor::ProfilerModel;
using profiler::Owner;

auto Cpu(std::uint64_t serial) -> app::FrameTiming {
    return {.frameSerial = serial,
            .startNs = serial * 20'000'000,
            .intervalNs = 20'000'000,
            .waits = std::array{app::CpuWaitSpan{1'000'000, 2'000'000},
                                app::CpuWaitSpan{18'000'000, 1'000'000}}};
}
auto Gpu(std::uint64_t serial, bool thumbnail = false) -> app::GpuFrameTiming {
    app::GpuFrameTiming result{
        .status = app::GpuTimingStatus::Ready,
        .frameSerial = serial,
        .frameGpuNs = 10'000'000,
        .passes = {{"scene_color/editor.viewport.0", 4'000'000, 1'000'000, Owner::Scene},
                   {"editor_selection_outline/editor.viewport.0", 1'000'000, 5'000'000,
                    Owner::Editor}},
        .unattributedGpuNs = 5'000'000,
        .gpuStartCpuNs = serial * 20'000'000 + 500'000};
    if (thumbnail) {
        result.passes.push_back({"editor_thumbnail_render", 3'000'000, 6'000'000, Owner::Editor});
        result.unattributedGpuNs -= 3'000'000;
    }
    for (auto& pass : result.passes)
        pass.displayName = pass.name;
    return result;
}
void Add(ProfilerModel& model, std::uint64_t serial, bool thumbnail = false) {
    model.Observe(Cpu(serial), Gpu(serial, thumbnail), "Edit");
}
auto View(const ProfilerModel& model, editor::profiler::State state = {.cpuTab = true})
    -> editor::profiler::Model {
    return model.Project(state, "Vulkan");
}
} // namespace

TEST(EditorProfilerModel, DiscardsFirstIntervalAfterInitialization) {
    ProfilerModel model;
    Add(model, 1);
    EXPECT_TRUE(model.Frames().empty());
    Add(model, 2);
    ASSERT_EQ(model.Frames().size(), 1U);
    EXPECT_EQ(model.Frames().front()->serial, 2U);
    EXPECT_DOUBLE_EQ(*model.Frames().front()->workMs, 17);
    EXPECT_DOUBLE_EQ(model.Frames().front()->waits[1].startMs, 18);
}
TEST(EditorProfilerModel, KeepsExactlyOneThousandFramesAndDoesNotResurrectEvictedGpuData) {
    ProfilerModel model;
    for (std::uint64_t serial = 1; serial <= 1002; ++serial)
        model.Observe(Cpu(serial), {}, "Edit");
    ASSERT_EQ(model.Frames().size(), 1000U);
    EXPECT_EQ(model.Frames().front()->serial, 3U);
    EXPECT_EQ(model.Frames().back()->serial, 1002U);
    model.Observe(Cpu(1002), Gpu(2), "Edit");
    EXPECT_EQ(model.Frames().size(), 1000U);
    EXPECT_FALSE(model.Frames().front()->gpu);
}
TEST(EditorProfilerModel, MergesLateGpuOnlyIntoItsMatchingSerial) {
    ProfilerModel model;
    model.Observe(Cpu(1), {}, "Edit");
    model.Observe(Cpu(2), {}, "Edit");
    model.Observe(Cpu(3), {}, "Edit");
    ASSERT_FALSE(model.Frames()[0]->gpu);
    model.Observe(Cpu(3), Gpu(2), "Edit");
    ASSERT_EQ(model.Frames().size(), 2U);
    ASSERT_TRUE(model.Frames()[0]->gpu);
    EXPECT_FALSE(model.Frames()[1]->gpu);
    EXPECT_DOUBLE_EQ(model.Frames()[0]->gpu->startMs, .5);
    EXPECT_EQ(model.Frames()[0]->gpu->passes[1].owner, Owner::Editor);
}

TEST(EditorProfilerModel, ReportsQueueFactsWithoutAddingCopyTimeToGraphics) {
    ProfilerModel model;
    model.Observe(Cpu(1), {}, "Edit");
    auto frame = Gpu(2);
    frame.queues[0] = {.batchCount = 1,
                       .passCount = 2,
                       .timelineWaitCount = 1,
                       .signalCount = 1,
                       .measuredPassNs = 5'000'000};
    frame.queues[2] = {.batchCount = 1,
                       .passCount = 1,
                       .signalCount = 1,
                       .fallbackReason = "queue timestamp queries unavailable"};
    model.Observe(Cpu(2), frame, "Edit");
    ASSERT_EQ(model.Frames().size(), 1U);
    ASSERT_TRUE(model.Frames().front()->gpu);
    const auto& gpu = *model.Frames().front()->gpu;
    EXPECT_DOUBLE_EQ(gpu.durationMs, 10);
    EXPECT_DOUBLE_EQ(gpu.unattributedMs, 5);
    EXPECT_EQ(gpu.passes.size(), 2U);
    EXPECT_NE(gpu.queueSummary.find("Copy: 1 batches"), std::string::npos);
    EXPECT_NE(gpu.queueSummary.find("timestamp queries unavailable"), std::string::npos);
    EXPECT_EQ(gpu.queueSummary.find("confirmed overlap"), std::string::npos);
}
TEST(EditorProfilerModel, RefreshSharesFramesAndLateTimingReplacesOnlyItsNode) {
    ProfilerModel model;
    const editor::profiler::State state{.cpuTab = true};
    model.Observe(Cpu(1), {}, "Edit");
    model.Observe(Cpu(2), {}, "Edit");
    model.Observe(Cpu(3), {}, "Edit");
    model.RefreshView(.25, state);
    const auto& initial = model.Project(state, "Vulkan");
    const auto* pending = initial.displayFrames[0];
    const auto* unchanged = initial.displayFrames[1];
    EXPECT_EQ(pending, model.Frames()[0].get());
    EXPECT_EQ(unchanged, model.Frames()[1].get());
    std::array records{profiler::ScopeRecord{40'000'000, 41'000'000, 0, "Late", 0, Owner::Editor}};
    const std::array threads{profiler::ThreadScopes{0, records, 0}};
    model.Observe(std::nullopt, Gpu(2), "Edit", app::CpuScopeFrameTiming{2, threads});
    EXPECT_FALSE(pending->gpu);
    EXPECT_TRUE(pending->scopes.empty());
    EXPECT_NE(model.Frames()[0].get(), pending);
    EXPECT_EQ(model.Frames()[1].get(), unchanged);
    model.RefreshView(.25, state);
    const auto& updated = model.Project(state, "Vulkan");
    EXPECT_EQ(updated.displayFrames[0], model.Frames()[0].get());
    EXPECT_EQ(updated.displayFrames[1], unchanged);
    EXPECT_TRUE(updated.displayFrames[0]->gpu.has_value());
    ASSERT_EQ(updated.cpuRows.size(), 1U);
    EXPECT_EQ(updated.cpuRows[0].instances[0].serial, 2U);
}
TEST(EditorProfilerModel, ModeChangeRejectsThePreviousModesLastFrameAndFirstNewInterval) {
    ProfilerModel model;
    Add(model, 1);
    Add(model, 2);
    model.Observe(Cpu(3), Gpu(2), "Play");
    EXPECT_TRUE(model.Frames().empty());
    model.Observe(Cpu(4), Gpu(3), "Play");
    EXPECT_TRUE(model.Frames().empty());
    model.Observe(Cpu(5), Gpu(5), "Play");
    ASSERT_EQ(model.Frames().size(), 1U);
    EXPECT_EQ(model.Frames().front()->serial, 5U);
    EXPECT_EQ(View(model).mode, "Play");
}
TEST(EditorProfilerModel, PauseSnapshotSurvivesModeChangesUntilResume) {
    ProfilerModel model;
    Add(model, 1);
    Add(model, 2, true);
    model.TogglePause();
    model.Observe(Cpu(3), Gpu(3), "Simulate");
    model.Observe(Cpu(4), Gpu(4), "Simulate");
    model.Observe(Cpu(5), Gpu(5), "Simulate");
    model.RefreshView(1, {});
    ASSERT_TRUE(model.Paused());
    ASSERT_EQ(model.Frames().size(), 1U);
    EXPECT_EQ(model.Frames().front()->serial, 2U);
    ASSERT_TRUE(model.Frames().front()->gpu);
    EXPECT_EQ(model.Frames().front()->gpu->passes.size(), 3U);
    EXPECT_EQ(View(model).mode, "Edit");
    model.TogglePause();
    EXPECT_FALSE(model.Paused());
    EXPECT_EQ(model.Frames().front()->serial, 5U);
    EXPECT_EQ(View(model).mode, "Simulate");
}
TEST(EditorProfilerModel, ProjectingHistoryDoesNotDiscardRecords) {
    ProfilerModel model;
    Add(model, 1);
    Add(model, 2);
    const auto before = model.Project({}, "Vulkan");
    Add(model, 3);
    const auto after = model.Project({}, "Vulkan");
    EXPECT_EQ(before.frames.size(), 1U);
    EXPECT_EQ(after.frames.size(), 2U);
    EXPECT_EQ(after.frames.front()->serial, 2U);
}
TEST(EditorProfilerModel, FollowingRefreshesOnlyEveryQuarterSecondWhileCollectingEveryFrame) {
    ProfilerModel model;
    Add(model, 1);
    Add(model, 2);
    model.RefreshView(0, {});
    EXPECT_EQ(View(model).displayFrames.back()->serial, 2U);
    for (std::uint64_t serial = 3; serial <= 31; ++serial) {
        Add(model, serial);
        model.RefreshView(.008, {});
        EXPECT_EQ(View(model).displayFrames.back()->serial, 2U);
        EXPECT_EQ(View(model).frames.back()->serial, serial);
    }
    EXPECT_EQ(model.Frames().size(), 30U);
    model.RefreshView(.018, {});
    EXPECT_EQ(View(model).displayFrames.back()->serial, 31U);
    EXPECT_EQ(View(model).frames.back()->serial, 31U);
    EXPECT_EQ(View(model).frames.size(), 30U);
}
TEST(EditorProfilerModel, AxisRisesImmediatelyAndRequiresTwoContinuousSecondsBeforeFalling) {
    ProfilerModel model;
    editor::profiler::State state;
    state.visibleFrames = 60;
    Add(model, 1);
    auto cpu = Cpu(2);
    cpu.intervalNs = 60'000'000;
    model.Observe(cpu, Gpu(2), "Edit");
    model.RefreshView(0, state);
    EXPECT_DOUBLE_EQ(View(model, state).axisCeilingMs, 66.67);
    for (std::uint64_t serial = 3; serial <= 62; ++serial)
        Add(model, serial);
    model.RefreshView(1.99, state);
    EXPECT_DOUBLE_EQ(View(model, state).axisCeilingMs, 66.67);
    model.RefreshView(.01, state);
    EXPECT_DOUBLE_EQ(View(model, state).axisCeilingMs, 33.33);
    cpu = Cpu(63);
    cpu.intervalNs = 90'000'000;
    model.Observe(cpu, Gpu(63), "Edit");
    model.RefreshView(.001, state);
    EXPECT_DOUBLE_EQ(View(model, state).axisCeilingMs, 133.33);
}
TEST(EditorProfilerModel, SelectedFrameDoesNotChangeWhenItsGpuReadbackArrives) {
    ProfilerModel model;
    model.Observe(Cpu(1), {}, "Edit");
    model.Observe(Cpu(2), {}, "Edit");
    model.RefreshView(0, {});
    editor::profiler::State state;
    state.selection = editor::profiler::Range{2, 2};
    model.Observe(Cpu(3), Gpu(2), "Edit");
    model.RefreshView(1, state);
    const auto frozen = View(model, state);
    EXPECT_FALSE(frozen.displayFrames.front()->gpu);
    EXPECT_FALSE(frozen.frames.front()->gpu);
    EXPECT_EQ(frozen.frames.back()->serial, 3U);
    EXPECT_FALSE(frozen.stats.gpuMs);
    model.RefreshView(.25, {});
    EXPECT_TRUE(View(model).displayFrames.front()->gpu);
}
TEST(EditorProfilerModel, SelectedStatisticsFreezeWhileTheOverviewKeepsCollecting) {
    ProfilerModel model;
    Add(model, 1);
    Add(model, 2);
    model.RefreshView(0, {});
    Add(model, 3);
    editor::profiler::State state;
    state.selectedPass = "scene_color/editor.viewport.0";
    model.RefreshView(.001, state);
    EXPECT_EQ(View(model, state).displayFrames.back()->serial, 2U);
    EXPECT_EQ(View(model, state).frames.back()->serial, 3U);
}
TEST(EditorProfilerModel, ModeChangesClearTheDisplayedViewWithoutWaitingForTheFollowTimer) {
    ProfilerModel model;
    Add(model, 1);
    Add(model, 2);
    model.RefreshView(0, {});
    model.Observe(Cpu(3), Gpu(3), "Simulate");
    model.RefreshView(.001, {});
    EXPECT_TRUE(View(model).frames.empty());
    EXPECT_EQ(View(model).mode, "Simulate");
}
TEST(EditorProfilerModel, IntermittentPassAverageUsesOccurrencesAndShareUsesAllGpuFrames) {
    ProfilerModel model;
    Add(model, 1);
    Add(model, 2, true);
    Add(model, 3);
    Add(model, 4);
    const auto all = View(model);
    const auto row =
        std::ranges::find(all.rows, "editor_thumbnail_render", &editor::profiler::Row::name);
    ASSERT_NE(row, all.rows.end());
    EXPECT_DOUBLE_EQ(row->avg, 3);
    EXPECT_DOUBLE_EQ(row->p50, 3);
    EXPECT_DOUBLE_EQ(row->p99, 3);
    EXPECT_DOUBLE_EQ(row->share, 10);
    EXPECT_EQ(row->instances.size(), 1U);
    EXPECT_EQ(row->frameCount, 1U);
    editor::profiler::State state;
    state.selection = editor::profiler::Range{3, 4};
    const auto range = View(model, state);
    EXPECT_EQ(std::ranges::count(range.passRows, "editor_thumbnail_render"), 1);
    EXPECT_EQ(
        std::ranges::count(range.rows, "editor_thumbnail_render", &editor::profiler::Row::name), 0);
    EXPECT_EQ(range.range.first, 3U);
    EXPECT_EQ(range.range.last, 4U);
}
TEST(EditorProfilerModel, OwnerTotalsIncludeOutlineAndMeasurePerFrameLoad) {
    ProfilerModel model;
    Add(model, 1);
    Add(model, 2, true);
    Add(model, 3);
    const auto view = View(model);
    EXPECT_DOUBLE_EQ(view.stats.owners[0].avg, 4);
    EXPECT_DOUBLE_EQ(view.stats.owners[1].avg, 2.5);
    EXPECT_DOUBLE_EQ(view.stats.owners[1].share, 25);
    EXPECT_EQ(view.rows.size(), 3U);
    EXPECT_EQ(std::ranges::count(view.rows, "editor_selection_outline/editor.viewport.0",
                                 &editor::profiler::Row::name),
              1);
}

TEST(EditorProfilerModel, OwnerPeaksAreMeasuredFromPerFrameSums) {
    ProfilerModel model;
    Add(model, 1);
    auto gpu = Gpu(2);
    gpu.passes = {{"a", 9'000'000, 0, Owner::Editor, "A"},
                  {"b", 1'000'000, 9'000'000, Owner::Editor, "B"}};
    gpu.unattributedGpuNs = 0;
    model.Observe(Cpu(2), gpu, "Edit");
    gpu.frameSerial = 3;
    gpu.passes[0].gpuNs = 1'000'000;
    gpu.passes[1].gpuNs = 9'000'000;
    model.Observe(Cpu(3), gpu, "Edit");
    const auto view = View(model);
    EXPECT_EQ(view.stats.ownerFrameCount, 2U);
    EXPECT_DOUBLE_EQ(view.stats.owners[1].avg, 10);
    EXPECT_DOUBLE_EQ(view.stats.owners[1].p99, 10);
    EXPECT_DOUBLE_EQ(view.stats.owners[1].max, 10);
    EXPECT_DOUBLE_EQ(view.stats.owners[1].share, 100);
}

TEST(EditorProfilerModel, ReadyOwnerAbsenceIsZeroAndMissingGpuIsNotASample) {
    ProfilerModel model;
    Add(model, 1);
    Add(model, 2);
    auto empty = Gpu(3);
    empty.passes.clear();
    empty.unattributedGpuNs = empty.frameGpuNs;
    model.Observe(Cpu(3), empty, "Edit");
    model.Observe(Cpu(4), {.status = app::GpuTimingStatus::Waiting}, "Edit");
    const auto view = View(model);
    EXPECT_EQ(view.rangeFrameCount, 3U);
    EXPECT_EQ(view.stats.ownerFrameCount, 2U);
    EXPECT_DOUBLE_EQ(view.stats.owners[1].avg, .5);
    EXPECT_DOUBLE_EQ(view.stats.owners[1].p99, 1);
    EXPECT_DOUBLE_EQ(view.stats.owners[1].max, 1);
    EXPECT_DOUBLE_EQ(view.stats.owners[1].share, 5);
}

TEST(EditorProfilerModel, TruncatedGpuIsNotACompleteOwnerLoadSample) {
    ProfilerModel model;
    Add(model, 1);
    auto gpu = Gpu(2);
    gpu.truncated = true;
    gpu.passLimit = 1024;
    model.Observe(Cpu(2), gpu, "Edit");
    const auto view = View(model);
    EXPECT_TRUE(view.stats.truncated);
    EXPECT_EQ(view.stats.minPassLimit, 1024U);
    EXPECT_EQ(view.stats.maxPassLimit, 1024U);
    EXPECT_EQ(view.stats.ownerFrameCount, 0U);
    EXPECT_EQ(view.rows.size(), 2U);
}

TEST(EditorProfilerModel, CpuOwnerLoadAccumulatesCallsBeforeAveragingValidFrames) {
    ProfilerModel model;
    Add(model, 1);
    std::array<profiler::ScopeRecord, 100> calls;
    for (std::size_t i = 0; i < calls.size(); ++i) {
        const auto start = 40'000'000 + i * 100'000;
        calls[i] = {start, start + 100'000, 0, "Repeated", 0, Owner::Scene};
    }
    const std::array threads{profiler::ThreadScopes{0, calls, 0}};
    model.Observe(Cpu(2), {.status = app::GpuTimingStatus::Unavailable}, "Edit",
                  app::CpuScopeFrameTiming{2, threads});
    const std::array empty{profiler::ThreadScopes{0, {}, 0}};
    model.Observe(Cpu(3), {.status = app::GpuTimingStatus::Unavailable}, "Edit",
                  app::CpuScopeFrameTiming{3, empty});
    model.Observe(Cpu(4), {.status = app::GpuTimingStatus::Unavailable}, "Edit");
    const auto view = View(model);
    ASSERT_EQ(view.cpuRows.size(), 1U);
    EXPECT_EQ(view.cpuRows.front().instances.size(), 100U);
    EXPECT_NEAR(view.cpuRows.front().exclAvg, .1, 1e-12);
    EXPECT_EQ(view.cpuOwnerFrameCount, 2U);
    EXPECT_NEAR(view.cpuOwners[0], 5, 1e-10);
    EXPECT_NEAR(view.cpuOwnerMax[0], 10, 1e-10);
}

TEST(EditorProfilerModel, CpuOwnerLoadAccumulatesAllThreadsRatherThanWallTime) {
    ProfilerModel model;
    Add(model, 1);
    const std::array main{
        profiler::ScopeRecord{40'000'000, 44'000'000, 0, "Main work", 0, Owner::Editor}};
    const std::array worker{
        profiler::ScopeRecord{40'000'000, 46'000'000, 0, "Worker work", 0, Owner::Editor}};
    const std::array threads{profiler::ThreadScopes{0, main, 0},
                             profiler::ThreadScopes{1, worker, 0}};
    model.Observe(Cpu(2), {.status = app::GpuTimingStatus::Unavailable}, "Edit",
                  app::CpuScopeFrameTiming{2, threads});
    const auto view = View(model);
    EXPECT_EQ(view.cpuOwnerFrameCount, 1U);
    EXPECT_DOUBLE_EQ(view.cpuOwners[1], 10);
    EXPECT_DOUBLE_EQ(view.cpuOwnerMax[1], 10);
}

TEST(EditorProfilerModel, RepeatedPassInstancesCountTheirFrameOnlyOnce) {
    ProfilerModel model;
    Add(model, 1);
    auto gpu = Gpu(2, true);
    gpu.passes.push_back({"editor_thumbnail_render", 1'000'000, 9'000'000, Owner::Editor});
    gpu.unattributedGpuNs -= 1'000'000;
    model.Observe(Cpu(2), gpu, "Edit");
    Add(model, 3);
    const auto view = View(model);
    const auto row =
        std::ranges::find(view.rows, "editor_thumbnail_render", &editor::profiler::Row::name);
    ASSERT_NE(row, view.rows.end());
    EXPECT_EQ(row->instances.size(), 2U);
    EXPECT_EQ(row->frameCount, 1U);
    EXPECT_DOUBLE_EQ(row->avg, 2);
    EXPECT_DOUBLE_EQ(row->share, 20);
}
TEST(EditorProfilerModel, PercentilesUseObservedInstancesAndTheVisibleRange) {
    ProfilerModel model;
    constexpr std::uint64_t first = 1U << 24;
    Add(model, first);
    for (std::uint64_t serial = first + 1; serial <= first + 3; ++serial) {
        auto gpu = Gpu(serial);
        gpu.passes[0].gpuNs = serial == first + 1   ? 2'000'000
                              : serial == first + 2 ? 4'000'000
                                                    : 9'000'000;
        model.Observe(Cpu(serial), gpu, "Edit");
    }
    editor::profiler::State state;
    state.visibleFrames = 2;
    state.frameEnd = first + 3;
    const auto view = View(model, state);
    const auto row =
        std::ranges::find(view.rows, "scene_color/editor.viewport.0", &editor::profiler::Row::name);
    ASSERT_NE(row, view.rows.end());
    EXPECT_DOUBLE_EQ(row->avg, 6.5);
    EXPECT_DOUBLE_EQ(row->p50, 4);
    EXPECT_DOUBLE_EQ(row->p99, 9);
    EXPECT_DOUBLE_EQ(row->max, 9);
    EXPECT_EQ(view.range.first, first + 2);
    EXPECT_EQ(view.range.last, first + 3);
    EXPECT_EQ(row->maximum.serial, first + 3);
    EXPECT_EQ(row->instances.size(), 2U);
}
TEST(EditorProfilerModel, WaitingGpuRemainsAbsentAndDoesNotContributeZeroSamples) {
    ProfilerModel model;
    model.Observe(Cpu(1), {}, "Edit");
    model.Observe(Cpu(2), Gpu(2), "Edit");
    model.Observe(Cpu(3), {.status = app::GpuTimingStatus::Waiting}, "Edit");
    const auto view = View(model);
    ASSERT_TRUE(view.stats.gpuMs);
    EXPECT_DOUBLE_EQ(*view.stats.gpuMs, 10);
    EXPECT_FALSE(view.frames.back()->gpu);
}
TEST(EditorProfilerModel, FrameAndWaitEventsShareOneLaneButFrameDisplaysWork) {
    ProfilerModel model;
    Add(model, 1);
    Add(model, 2);
    const auto events = editor::profiler::Events(*model.Frames().front());
    ASSERT_GE(events.size(), 3U);
    EXPECT_DOUBLE_EQ(events[0].durationMs, 20);
    EXPECT_DOUBLE_EQ(events[0].displayMs, 17);
    EXPECT_DOUBLE_EQ(events[1].startMs - events[0].startMs, 1);
    EXPECT_DOUBLE_EQ(events[1].durationMs, 2);
    EXPECT_DOUBLE_EQ(events[2].startMs - events[0].startMs, 18);
    EXPECT_DOUBLE_EQ(events[2].durationMs, 1);
}

TEST(EditorProfilerModel, CpuFlatGroupsNamesAndThreadsAndSubtractsDirectChildren) {
    ProfilerModel model;
    Add(model, 1);
    const std::array main{
        profiler::ScopeRecord{40'000'000, 50'000'000, 4'000'000, "Parent", 0, Owner::Scene},
        profiler::ScopeRecord{41'000'000, 45'000'000, 0, "Child", 1, Owner::Scene},
        profiler::ScopeRecord{51'000'000, 53'000'000, 0, "Render prepare", 0, Owner::Scene},
        profiler::ScopeRecord{54'000'000, 58'000'000, 0, "Render prepare", 1, Owner::Scene}};
    const std::array worker{
        profiler::ScopeRecord{39'000'000, 42'000'000, 0, "Render prepare", 0, Owner::Editor}};
    const std::array threads{profiler::ThreadScopes{0, main, 0},
                             profiler::ThreadScopes{2, worker, 1}};
    model.Observe(Cpu(2), {.status = app::GpuTimingStatus::Unavailable}, "Edit",
                  app::CpuScopeFrameTiming{2, threads});
    const auto view = View(model);
    ASSERT_EQ(view.cpuRows.size(), 4U);
    const auto parent = std::ranges::find(view.cpuRows, "Parent", &editor::profiler::Row::name);
    ASSERT_NE(parent, view.cpuRows.end());
    EXPECT_DOUBLE_EQ(parent->avg, 10);
    EXPECT_DOUBLE_EQ(parent->exclAvg, 6);
    const auto render = std::ranges::find_if(view.cpuRows, [](const auto& row) {
        return row.name == "Render prepare" && row.thread == 0;
    });
    ASSERT_NE(render, view.cpuRows.end());
    EXPECT_DOUBLE_EQ(render->avg, 3);
    EXPECT_DOUBLE_EQ(render->exclAvg, 3);
    EXPECT_DOUBLE_EQ(render->max, 4);
    EXPECT_EQ(render->instances.size(), 2U);
    EXPECT_EQ(render->frameCount, 1U);
    const auto other = std::ranges::find_if(view.cpuRows, [](const auto& row) {
        return row.name == "Render prepare" && row.thread == 2;
    });
    ASSERT_NE(other, view.cpuRows.end());
    EXPECT_EQ(other->instances.size(), 1U);
    EXPECT_NE(other->instances.front(), render->instances.front());
    // Partial rows remain inspectable, but a truncated frame cannot prove either owner's load.
    EXPECT_EQ(view.cpuOwnerFrameCount, 0U);
    EXPECT_DOUBLE_EQ(view.cpuOwners[0], 0);
    EXPECT_DOUBLE_EQ(view.cpuOwners[1], 0);
    EXPECT_TRUE(view.cpuTruncated);
    const auto events = editor::profiler::Events(*model.Frames().front());
    const auto crossFrame =
        std::ranges::find(events, other->instances.front(), &editor::profiler::Event::id);
    ASSERT_NE(crossFrame, events.end());
    EXPECT_DOUBLE_EQ(crossFrame->startMs - model.Frames().front()->startMs, -1);
    EXPECT_DOUBLE_EQ(crossFrame->selfMs, 3);
}

TEST(EditorProfilerModel, CpuCaptureCopiesBorrowedRecordsAndFreezesUntilResumeAcrossModeChanges) {
    ProfilerModel model;
    Add(model, 1);
    std::array records{
        profiler::ScopeRecord{40'000'000, 43'000'000, 0, "Editor UI", 0, Owner::Editor}};
    const std::array threads{profiler::ThreadScopes{0, records, 0}};
    model.Observe(Cpu(2), {}, "Edit");
    model.Observe(Cpu(3), {}, "Edit", app::CpuScopeFrameTiming{2, threads});
    ASSERT_EQ(model.Frames().front()->scopes.size(), 1U);
    records[0].name = "Reused buffer";
    records[0].endNs += 100'000'000;
    model.TogglePause();
    model.Observe(Cpu(4), {}, "Play", app::CpuScopeFrameTiming{3, threads});
    model.Observe(Cpu(5), {}, "Play");
    model.Observe(Cpu(6), {}, "Play", app::CpuScopeFrameTiming{6, threads});
    const auto frozen = View(model);
    ASSERT_EQ(frozen.cpuRows.size(), 1U);
    EXPECT_EQ(frozen.cpuRows.front().name, "Editor UI");
    EXPECT_DOUBLE_EQ(frozen.cpuRows.front().avg, 3);
    EXPECT_EQ(frozen.mode, "Edit");
    model.TogglePause();
    ASSERT_EQ(model.Frames().size(), 1U);
    EXPECT_EQ(model.Frames().front()->serial, 6U);
    const auto resumed = View(model);
    ASSERT_EQ(resumed.cpuRows.size(), 1U);
    EXPECT_EQ(resumed.cpuRows.front().name, "Reused buffer");
    EXPECT_EQ(resumed.mode, "Play");
}

TEST(EditorProfilerModel, CpuLaneDepthUsesTheWholeBufferAndIgnoresTheStatisticalRange) {
    ProfilerModel model;
    Add(model, 1);
    const std::array records{
        profiler::ScopeRecord{40'000'000, 41'000'000, 0, "Deep", 4, Owner::Scene}};
    const std::array threads{profiler::ThreadScopes{1, records, 1}};
    model.Observe(Cpu(2), {}, "Edit", app::CpuScopeFrameTiming{2, threads});
    Add(model, 3);
    editor::profiler::State state;
    state.selection = editor::profiler::Range{3, 3};
    const auto selected = View(model, state);
    EXPECT_TRUE(selected.cpuRows.empty());
    EXPECT_FALSE(selected.cpuTruncated);
    ASSERT_EQ(selected.cpuTracks.size(), 1U);
    EXPECT_EQ(selected.cpuTracks.front().thread, 1U);
    EXPECT_EQ(selected.cpuTracks.front().depth, 4U);
}

TEST(EditorProfilerModel, SelectedCpuScopeStatisticsStayFrozenWhileNewFramesAreCollected) {
    ProfilerModel model;
    Add(model, 1);
    std::array records{
        profiler::ScopeRecord{40'000'000, 42'000'000, 0, "Editor UI", 0, Owner::Editor}};
    const std::array threads{profiler::ThreadScopes{0, records, 0}};
    model.Observe(Cpu(2), {}, "Edit", app::CpuScopeFrameTiming{2, threads});
    model.RefreshView(0, {});
    editor::profiler::State selected;
    selected.selectedScope = editor::profiler::ScopeIdentity{"Editor UI", 0};
    records[0].beginNs = 60'000'000;
    records[0].endNs = 68'000'000;
    model.Observe(Cpu(3), {}, "Edit", app::CpuScopeFrameTiming{3, threads});
    model.RefreshView(1, selected);
    const auto frozen = View(model, selected);
    ASSERT_EQ(frozen.cpuRows.size(), 1U);
    EXPECT_DOUBLE_EQ(frozen.cpuRows.front().avg, 2);
    EXPECT_EQ(frozen.cpuRows.front().instances.size(), 1U);
    EXPECT_EQ(frozen.frames.back()->serial, 3U);
    model.RefreshView(.25, {});
    const auto following = View(model);
    ASSERT_EQ(following.cpuRows.size(), 1U);
    EXPECT_DOUBLE_EQ(following.cpuRows.front().avg, 5);
    EXPECT_EQ(following.cpuRows.front().instances.size(), 2U);
}

TEST(EditorProfilerModel, DuplicateDisplayNamesKeepTheirRegistrationGroupsAcrossRangeChanges) {
    ProfilerModel model;
    model.Observe(Cpu(1), {}, "Edit");
    auto first = Gpu(2);
    first.passes.resize(1);
    first.passes[0].displayName = "Scene color";
    model.Observe(Cpu(2), first, "Edit");
    auto second = first;
    second.frameSerial = 3;
    second.passes[0].name = "scene_color/other.output";
    second.passes[0].gpuNs = 2'000'000;
    model.Observe(Cpu(3), second, "Edit");
    const auto all = View(model);
    ASSERT_EQ(all.rows.size(), 2U);
    EXPECT_EQ(all.passDisplayNames.at(first.passes[0].name),
              "Scene color · scene_color/editor.viewport.0");
    EXPECT_EQ(all.passDisplayNames.at(second.passes[0].name),
              "Scene color · scene_color/other.output");
    EXPECT_DOUBLE_EQ(all.rows[0].avg, 4);
    EXPECT_DOUBLE_EQ(all.rows[1].avg, 2);
    ASSERT_EQ(all.rows[0].instances.size(), 1U);
    ASSERT_EQ(all.rows[1].instances.size(), 1U);
    EXPECT_EQ(all.rows[0].instances[0].serial, 2U);
    EXPECT_EQ(all.rows[1].instances[0].serial, 3U);
    const auto selected = View(model, {.selection = editor::profiler::Range{2, 2}});
    ASSERT_EQ(selected.rows.size(), 1U);
    EXPECT_EQ(selected.passDisplayNames, all.passDisplayNames);
}

TEST(EditorProfilerModel, LateDisplayMetadataIsCopiedAndFrozenUntilResume) {
    ProfilerModel model;
    model.Observe(Cpu(1), {}, "Edit");
    model.Observe(Cpu(2), {}, "Edit");
    auto late = Gpu(2);
    late.passes.resize(1);
    late.passes[0].displayName = "Scene color";
    model.Observe(Cpu(3), late, "Edit");
    late.passes[0].displayName.assign("reused query");
    model.TogglePause();
    auto next = Gpu(4);
    next.passes.resize(1);
    next.passes[0].name = "scene_color/another.output";
    next.passes[0].displayName = "Scene color";
    model.Observe(Cpu(4), next, "Edit");
    EXPECT_EQ(View(model).passDisplayNames.at("scene_color/editor.viewport.0"), "Scene color");
    EXPECT_EQ(View(model).passDisplayNames.size(), 1U);
    model.TogglePause();
    EXPECT_EQ(View(model).passDisplayNames.at("scene_color/editor.viewport.0"),
              "Scene color · scene_color/editor.viewport.0");
}

#if defined(_MSC_VER) && defined(_DEBUG)
namespace {
thread_local std::size_t* projectionAllocations = nullptr;
int CountProjectionAllocations(int operation, void*, std::size_t, int block, long,
                               const unsigned char*, int) {
    if (projectionAllocations && operation == _HOOK_ALLOC && block != _CRT_BLOCK)
        ++*projectionAllocations;
    return 1;
}
} // namespace
#endif

TEST(EditorProfilerModel, FrozenThousandFrameProjectionReusesStatisticsAndInstanceStorage) {
    ProfilerModel model;
    Add(model, 1);
    std::array<profiler::ScopeRecord, 256> scopes;
    const std::array threads{profiler::ThreadScopes{0, scopes, 0}};
    for (std::uint64_t serial = 2; serial <= 1001; ++serial) {
        for (std::size_t i = 0; i < scopes.size(); ++i) {
            const auto start = serial * 20'000'000 + i * 10'000;
            scopes[i] = {start, start + 10'000, 0, "Repeated stage", 0, Owner::Editor};
        }
        model.Observe(Cpu(serial), Gpu(serial), "Edit", app::CpuScopeFrameTiming{serial, threads});
    }
    model.TogglePause();
    editor::profiler::State state{.cpuTab = true};
    const auto& first = model.Project(state, "Vulkan");
    ASSERT_EQ(first.frames.size(), 1000U);
    ASSERT_EQ(first.cpuRows.size(), 1U);
    ASSERT_EQ(first.cpuRows.front().instances.size(), 256000U);
    const auto* rows = first.cpuRows.data();
    const auto* instances = rows->instances.data();
    std::size_t allocations = 0;
#if defined(_MSC_VER) && defined(_DEBUG)
    const auto previous = _CrtSetAllocHook(CountProjectionAllocations);
    projectionAllocations = &allocations;
#endif
    bool reused = true;
    for (int i = 0; i < 60; ++i) {
        const auto& next = model.Project(state, "Vulkan");
        reused &= next.cpuRows.data() == rows && next.cpuRows.front().instances.data() == instances;
    }
#if defined(_MSC_VER) && defined(_DEBUG)
    projectionAllocations = nullptr;
    _CrtSetAllocHook(previous);
#endif
    EXPECT_TRUE(reused);
    EXPECT_EQ(allocations, 0U);
    const auto& subset =
        model.Project({.selection = editor::profiler::Range{1001, 1001}, .cpuTab = true}, "Vulkan");
    EXPECT_EQ(subset.cpuRows.front().instances.size(), 256U);
    EXPECT_EQ(subset.rangeFrameCount, 1U);
    const auto& restored = model.Project(state, "Vulkan");
    EXPECT_EQ(restored.cpuRows.front().instances.size(), 256000U);
}

TEST(EditorProfilerModel, FollowingFullHistoryPreservesInstanceOrderAcrossRefreshes) {
    ProfilerModel model;
    editor::profiler::State state{.cpuTab = true};
    auto gpu = Gpu(1);
    std::array<std::string, 24> names;
    for (std::size_t i = 0; i < names.size(); ++i) {
        names[i] = "CPU scope with a stable name " + std::to_string(i);
        const auto pass = "GPU pass with a stable name " + std::to_string(i);
        gpu.passes.push_back({pass, 100'000, 200'000.0 * i, Owner::Scene, pass});
    }
    std::array<profiler::ScopeRecord, 48> scopes;
    const std::array threads{profiler::ThreadScopes{0, scopes, 0}};
    for (std::uint64_t serial = 1; serial <= 1003; ++serial) {
        gpu.frameSerial = serial;
        for (std::size_t i = 0; i < scopes.size(); ++i) {
            const auto start = serial * 20'000'000 + (i < names.size() ? 100'000 : 10'000);
            scopes[i] = {start, start + 2'000'000,
                         0,     names[(i + serial % 2) % names.size()].c_str(),
                         0,     Owner::Editor};
        }
        model.Observe(Cpu(serial), gpu, "Edit", app::CpuScopeFrameTiming{serial, threads});
        if (serial < 1001)
            continue;
        model.RefreshView(.25, state);
        const auto& view = model.Project(state, "Vulkan");
        EXPECT_EQ(view.rangeFrameCount, 1000U);
        EXPECT_EQ(view.passRows.size(), gpu.passes.size());
        ASSERT_EQ(view.cpuRows.size(), names.size());
        const auto& row = view.cpuRows.front();
        EXPECT_EQ(row.name, names.front());
        EXPECT_DOUBLE_EQ(row.avg, 2);
        ASSERT_EQ(row.instances.size(), 2000U);
        for (std::size_t i = 0; i < row.instances.size(); i += 2) {
            const auto frame = serial - 999 + i / 2;
            const auto firstIndex = frame % 2 ? 23U : 0U;
            EXPECT_EQ(row.instances[i].serial, frame);
            EXPECT_EQ(row.instances[i].index, firstIndex + 24U);
            EXPECT_EQ(row.instances[i + 1].serial, frame);
            EXPECT_EQ(row.instances[i + 1].index, firstIndex);
        }
    }
}

TEST(EditorProfilerModel, GpuViewDefersCpuStatisticsUntilTabOrScopeSelectionNeedsThem) {
    ProfilerModel model;
    Add(model, 1);
    const std::array scopes{
        profiler::ScopeRecord{40'000'000, 42'000'000, 0, "Stage", 0, Owner::Scene}};
    const std::array threads{profiler::ThreadScopes{0, scopes, 0}};
    model.Observe(Cpu(2), Gpu(2), "Edit", app::CpuScopeFrameTiming{2, threads});
    const auto& gpu = model.Project({}, "Vulkan");
    EXPECT_TRUE(gpu.cpuRows.empty());
    ASSERT_EQ(gpu.cpuTracks.size(), 1U);
    const auto& cpu = model.Project({.cpuTab = true}, "Vulkan");
    ASSERT_EQ(cpu.cpuRows.size(), 1U);
    EXPECT_EQ(cpu.cpuRows[0].instances.size(), 1U);
    EXPECT_TRUE(model.Project({}, "Vulkan").cpuRows.empty());
    const auto& selected =
        model.Project({.selectedScope = editor::profiler::ScopeIdentity{"Stage", 0}}, "Vulkan");
    EXPECT_EQ(selected.cpuRows.size(), 1U);
}

TEST(EditorProfilerModel, TruncationKeepsTheCapturedLimitsAcrossOrdinaryAndDetailedFrames) {
    ProfilerModel model;
    Add(model, 1);
    const std::array<profiler::ThreadScopes, 1> threads{{{0, {}, 1}}};
    auto ordinary = Gpu(2), detailed = Gpu(3);
    ordinary.truncated = detailed.truncated = true;
    ordinary.passLimit = 64;
    detailed.passLimit = 1024;
    model.Observe(Cpu(2), ordinary, "Edit", app::CpuScopeFrameTiming{2, threads});
    model.Observe(Cpu(3), detailed, "Edit", app::CpuScopeFrameTiming{3, threads});
    const auto view = View(model);
    EXPECT_EQ(view.stats.minPassLimit, 64U);
    EXPECT_EQ(view.stats.maxPassLimit, 1024U);
    EXPECT_TRUE(view.cpuTruncated);
    EXPECT_EQ(view.cpuScopeLimit, profiler::kScopesPerThread);
}
