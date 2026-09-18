# Duct Engine Architecture Docs

This folder contains 72 module design documents with `status:` front-matter, generated architecture
indexes, and local navigation notes for agents. It is architecture only; implementation details belong
in code or tests.

## Source Of Truth

- Module identity, layer, dependencies, CMake target ownership, and standards declarations live in
  each module doc's YAML front-matter.
- Generated outputs:
  - `MAP.md` - human-readable dependency graph and module index
  - `architecture.json` - machine-readable architecture index
  - `05-infrastructure/module-registry.md` - generated module registry and link tree
- Do not hand-edit generated outputs. Regenerate and check them through the commands in the root
  [AGENTS.md](../../AGENTS.md) section "Architecture Doc Changes (archmap)".

## Directory Map

```
docs/architecture/
├── 00-overview.md              ← START HERE: layer stack, phases, directory map
├── MAP.md                      ← generated dependency graph and module index
├── architecture.json           ← generated machine-readable index
├── ARCHITECTURE_GAP_AUDIT.md   ← low-level skeleton audit and follow-up split list
├── CODEBASE_REALITY.md         ← human-readable current-facts snapshot
├── IMPLEMENTATION_STATUS.md    ← design intent vs. as-built status matrix
├── AGENTS.md                   ← this file
│
├── 01-core/                    ← Core, runtime data, and rendering foundations (25 module docs)
│   ├── 01-platform.md
│   ├── 02-core-foundation.md
│   ├── error-policy.md
│   ├── foundation-lifetime.md
│   ├── identity-handles.md
│   ├── job-system.md
│   ├── threading-model.md
│   ├── startup-presentation.md
│   ├── 03a-rendering-rhi.md
│   ├── 03b-gpu-runtime.md
│   ├── 03c-rendering-scene.md
│   ├── 03d-gpu-upload.md
│   ├── 03e-descriptor-bindless.md
│   ├── 03f-pipeline-cache.md
│   ├── 03g-gpu-memory.md
│   ├── 03h-frame-resources-sync.md
│   ├── 03i-render-core.md
│   ├── 03j-render-runtime.md
│   ├── 03k-render-pipeline-forward.md
│   ├── 03l-render-assets.md
│   ├── 03m-render-transient-runtime.md
│   ├── 04-ecs.md
│   ├── ecs-command-buffer.md
│   ├── ecs-scheduler.md
│   └── 14-serialization.md
│
├── 02-systems/                 ← Runtime systems and resource/scene boundaries (16 module docs)
│   ├── 05-scene-world.md
│   ├── scene-identity-prefab.md
│   ├── 06-resource.md
│   ├── 06a-asset-identity-database.md
│   ├── 06b-import-graph.md
│   ├── 06c-cook-pack-pipeline.md
│   ├── 06d-runtime-resource-resolution.md
│   ├── gpu-feature-profile.md
│   ├── 07-physics.md
│   ├── 08-animation.md
│   ├── 09-audio.md
│   ├── vfx-particles.md
│   ├── 13-runtime-ui.md
│   ├── 16-post-processing.md
│   ├── 24-camera.md
│   └── 25-save-system.md
│
├── 03-world/                   ← World building (5 module docs)
│   ├── 17-terrain.md
│   ├── 18-ocean.md
│   ├── 19-pcg.md
│   ├── 23-ai-navigation.md
│   └── 31-weather.md
│
├── 04-editor/                  ← Editor, scripting, and visual tools (15 module docs)
│   ├── 10-scripting.md
│   ├── 11-editor.md
│   ├── dgui.md
│   ├── imgui-backend.md
│   ├── ui-runtime.md
│   ├── ui-theme.md
│   ├── editor-framework.md
│   ├── editor-documents.md
│   ├── editor-tools.md
│   ├── editor-widgets.md
│   ├── editor-window-hosts.md
│   ├── editor-workspace-runtime.md
│   ├── 20-material-editor.md
│   ├── 21-blueprint.md
│   └── 22-sequencer.md
│
└── 05-infrastructure/          ← Cross-cutting infrastructure and generated registry (11 module docs)
    ├── 12-application.md
    ├── 15-build-system.md
    ├── 26-networking.md
    ├── 27-localization.md
    ├── 27-replication.md
    ├── 28-testing.md
    ├── testing-gates.md
    ├── 29-tools-cli.md
    ├── 30-debugging.md
    ├── editor-app.md
    ├── editor-project.md
    └── module-registry.md      ← generated; not a module doc
```

Counts above cover module docs with `status:` front-matter. `module-registry.md`, `MAP.md`,
`architecture.json`, and the entry/reality files at the folder root are generated or navigation
artifacts, not module docs.

## Reading Order

First pass:

1. `00-overview.md`
2. `MAP.md`
3. The module docs for the subsystem being changed

Cross-cutting contracts to read before feature work:

- `01-core/error-policy.md`
- `01-core/foundation-lifetime.md`
- `01-core/identity-handles.md`
- `01-core/threading-model.md`
- `02-systems/gpu-feature-profile.md`
- `05-infrastructure/testing-gates.md`
- `05-infrastructure/module-registry.md`

Phase-oriented reading:

| Phase | Start Here |
|---|---|
| Phase 0 Foundation | `01-platform.md`, `02-core-foundation.md`, `foundation-lifetime.md`, `identity-handles.md`, `15-build-system.md`, `28-testing.md`, `testing-gates.md` |
| Phase 1 Rendering Core | `03a-rendering-rhi.md`, `03b-gpu-runtime.md`, `03e-descriptor-bindless.md`, `03f-pipeline-cache.md`, `03g-gpu-memory.md`, `03h-frame-resources-sync.md` |
| Phase 2 Engine Core | `04-ecs.md`, `ecs-command-buffer.md`, `ecs-scheduler.md`, `14-serialization.md`, `06-resource.md`, `06a-asset-identity-database.md`, `06b-import-graph.md`, `06c-cook-pack-pipeline.md`, `06d-runtime-resource-resolution.md`, `05-scene-world.md`, `scene-identity-prefab.md`, `03c-rendering-scene.md`, `03d-gpu-upload.md`, `16-post-processing.md`, `24-camera.md`, `vfx-particles.md` |
| Phase 3 Gameplay | `07-physics.md`, `08-animation.md`, `09-audio.md`, `13-runtime-ui.md`, `25-save-system.md` |
| Phase 4 Editor And Scripting | `11-editor.md`, `10-scripting.md`, `29-tools-cli.md`, `30-debugging.md` |
| Phase 5 World And AI | `31-weather.md`, `17-terrain.md`, `18-ocean.md`, `23-ai-navigation.md`, `27-localization.md` |
| Phase 6 Advanced Tooling | `20-material-editor.md`, `21-blueprint.md`, `22-sequencer.md`, `19-pcg.md` |
| Phase 7 Networking | `26-networking.md` |

## Design Rules For Agents

- Upper layers may depend on lower layers. Lower layers must not know upper layers.
- Same-layer dependencies must be explicit in front-matter and kept narrow.
- Distinguish current v0 facts from planned contracts. Do not claim planned systems are implemented.
- `status: planned` and future-line phase docs are design intent, not executable implementation
  specs. Before coding from them, revalidate current source/CMake/tests, `MAP.md` or
  `architecture.json`, and the relevant foundation docs. If the plan is stale, revise the doc or
  write an implementation plan before coding.
- Persistent identity means `Guid`, `AssetId`, `SceneEntityId`, or another versioned persistent ID.
  Runtime handles, path hashes, record order, names, and VFS paths are not stable identity.
- Components are pure data. ECS execution, scheduling, and structural mutation rules live in
  `ecs-command-buffer.md` and `ecs-scheduler.md`.
- Runtime code must not depend on importer/database/Assimp/JSON tool targets to load shipping assets.
- GPU resources, descriptors, bindless slots, upload chunks, and frame-local data obey fence/timeline
  retirement rules. Do not hide this behind ad hoc pools or silent fallback.

## Maintenance

After adding, deleting, renaming, or changing architecture/module docs, YAML front-matter,
dependencies, layers, CMake targets, standards declarations, or status markers, run the archmap
check/generate sequence defined in the root [AGENTS.md](../../AGENTS.md) section
"Architecture Doc Changes (archmap)".

Update front-matter when implementation status changes; do not only update prose. Then update
`00-overview.md` and this file if the visible directory structure or reading order changed.
