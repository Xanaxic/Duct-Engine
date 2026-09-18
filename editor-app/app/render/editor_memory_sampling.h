#pragma once

#include "engine/application/memory_sampling.h"

namespace duct::editor_framework {
class CommandStack;
} // namespace duct::editor_framework

namespace duct::jobs {
class JobSystem;
} // namespace duct::jobs

namespace duct::render {
struct Diagnostics;
} // namespace duct::render

namespace duct::render_runtime {
struct FrameDiagnostics;
} // namespace duct::render_runtime

namespace duct::resource {
class Registry;
} // namespace duct::resource

namespace duct::editor {

// Editor-owned reading sources for one memory sample. A null source leaves its group empty so the
// sampler records the reading as unavailable instead of a fabricated zero; sources are borrowed
// for the fill call only and never stored.
struct EditorMemorySampleSources {
    const editor_framework::CommandStack* commandStack = nullptr;
    const resource::Registry* resourceRegistry = nullptr;
    const render_runtime::FrameDiagnostics* frameDiagnostics = nullptr;
    const render::Diagnostics* lifecycleDiagnostics = nullptr;
    const jobs::JobSystem* jobSystem = nullptr;
    app::memory_sampling::Reading<bool> deviceLost = std::nullopt;
};

// Copies the editor-owned reading groups into one sampler sample on the owner thread. Process
// metadata is stamped by the sampler on Submit, not here.
void FillEditorMemorySample(const EditorMemorySampleSources& sources,
                            app::memory_sampling::Sample& sample);

} // namespace duct::editor
