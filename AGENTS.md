# DUCT ENGINE — Project Knowledge Base

> Status Update (2026-04-26)
>
> The repository is now in active implementation (Phase 0 skeleton exists). For all coding tasks, the authoritative agent behavior and code style rules are:
> - `.github/copilot-instructions.md`
> - `docs/engineering/agent-coding-guidelines.md`
> - `docs/engineering/project-coding-overrides.md` (if non-empty)
>
> If any legacy planning text in this file conflicts with those rules, follow the files above.

**Phase:** Phase 0 — Implementation In Progress
**Generated:** 2026-04-24
**Branch:** N/A (no git yet)

## OVERVIEW

Duct Engine — C++20 3D game engine. PC-only (Windows/Linux). Vulkan 1.3 rendering, SDL3 platform layer, ECS (EnTT-based), Jolt Physics, Lua scripting, ImGui editor + runtime UI.

## CURRENT STATE

Phase 0 implementation has started. The repository contains a working project skeleton (CMake targets, app entry points, and baseline tests) plus 37 architecture design documents in `docs/architecture/`.

## STRUCTURE

```
Duct Engine/
├── docs/
│   └── architecture/          ← ALL project knowledge lives here
│       ├── 00-overview.md      ← Start here. Layer stack, dependency graph, 7-phase plan
│       ├── 01-core/            ← Engine foundation (L0-L5): Platform, Core, RHI, GPU Bridge, ECS, Serialization, Scene Renderer
│       ├── 02-systems/         ← Functional systems: Scene, Resource, VFX, Physics, Animation, Audio, UI, Camera, Save
│       ├── 03-world/           ← World building: Terrain, Ocean, PCG, AI/Navigation
│       ├── 04-editor/          ← Editor + tools: Scripting, Editor, Material Editor, Blueprint, Sequencer
│       └── 05-infrastructure/  ← Infrastructure: App, Build, Networking, Localization, Testing, CLI, Debug, Strategy docs
└── Duct_Engine_logo.svg
```

## TECH STACK

| Layer | Technology | Notes |
|-------|-----------|-------|
| Language | C++20 | concepts, span, format, constexpr |
| Build | CMake 3.21+ + vcpkg | Static lib engine, separate game projects |
| Platform | SDL3 | Window, input (ActionMap), events |
| Rendering | Vulkan 1.3 | RHI abstraction, Frame Graph, PBR, Bindless |
| ECS | EnTT (header-only, MIT) | Sparse Set storage, View/Group queries, System DAG, JobSystem parallel |
| Physics | Jolt Physics | MIT, Horizon Forbidden West proven |
| Audio | miniaudio | MIT, 3D spatial |
| Scripting | Lua + LuaJIT | sol2 binding |
| UI | Dear ImGui (Docking) | Both editor + runtime UI |
| Compression | zstd | Asset bundles, save files |
| Profiling | Tracy | CPU + GPU sync markers |

## WHERE TO LOOK

| Task | Location | Notes |
|------|----------|-------|
| Understand the whole thing | `docs/architecture/00-overview.md` | Layer stack, dependency graph, phase plan |
| Figure out what to build first | `docs/architecture/05-infrastructure/15-build-system.md` | CMake, vcpkg, directory structure |
| Start coding Phase 0 | `docs/architecture/01-core/01-platform.md` then `02-core-foundation.md` | SDL3 window + Vulkan swapchain + clear-color |
| Find a module's design | `docs/architecture/<category>/<nn>-<name>.md` | Each doc:职责→依赖→设计→API→决策 |
| Understand ECS data model | `docs/architecture/01-core/04-ecs.md` | Entity/Component/View/Group/System/Query/World |
| Understand rendering (RHI core) | `docs/architecture/01-core/03a-rendering-rhi.md` | L2a: Vulkan RHI, Frame Graph core, shader system |
| Understand rendering (GPU bridge) | `docs/architecture/01-core/03b-gpu-resource-bridge.md` | L2b: GPU resource lifecycle, upload queue, bindless |
| Understand rendering (scene) | `docs/architecture/01-core/03c-rendering-scene.md` | L4: PBR, lighting, scene renderer (needs ECS) |
| Understand rendering (legacy) | `docs/architecture/01-core/03-rendering.md` | ⚠️ DEPRECATED: split into 03a/03b/03c |
| Add a new module design | Follow existing doc template (see conventions below) | Same structure as other docs |

## CONVENTIONS

### Architecture Docs
- Every doc: **职责 → 依赖 → 模块划分 → 接口 → 设计决策 → 被谁依赖**
- Dependencies explicit: "依赖" lists upstream, "被依赖" lists downstream
- All design decisions have rationale ("决策 | 理由" table)
- Component definitions use pseudo-code, not real C++
- No implementation details — architecture only

### Upcoming Code Conventions (Phase 0)
- Namespace: `duct::<module>` (e.g. `duct::ecs`)
- Classes PascalCase, functions PascalCase, members `trailingUnderscore_`
- File names: `snake_case.h` / `snake_case.cpp`
- Build variants: `DUCT_DEBUG`, `DUCT_DEVELOPMENT`, `DUCT_RELEASE`
- Allocators injectable, ECS uses Pool/Linear internally

## ANTI-PATTERNS (THIS PROJECT)

- **NEVER** start coding without reading the relevant architecture doc
- **NEVER** violate layer dependency direction (upper→lower only)
- **NEVER** suppress type errors (`as any`, `@ts-ignore` equivalents)
- **NEVER** put logic in Components — Components are pure data
- **NEVER** skip writing tests — test infrastructure is part of Phase 0

## DEVELOPMENT PHASES

| Phase | Scope | Docs |
|-------|-------|------|
| 0 | Build system, SDL3 window, Vulkan swapchain (clear-color), RHI Device init, math, logging, tests | 01-platform, 02-core-foundation, 15-build-system, 28-testing |
| 1 | RHI (full), Frame Graph, GPU Resource Bridge, Shader System, basic triangle (handwritten CameraView) | 03a-rendering-rhi, 03b-gpu-resource-bridge |
| 2 | ECS, Serialization, Resource pipeline, Scene Renderer, PBR, Lighting, Post-Processing, Camera (ECS-based), VFX particles | 04-ecs, 14-serialization, 05-scene-world, 06-resource, 03c-rendering-scene, 16-post-processing, 24-camera, vfx-particles |
| 3 | Physics, animation, audio, runtime UI, save system | 07-physics, 08-animation, 09-audio, 13-runtime-ui, 25-save-system |
| 4 | Editor, scripting, CLI tools, debugging | 11-editor, 10-scripting, 29-tools-cli, 30-debugging |
| 5 | Terrain, ocean, AI, localization | 17-terrain, 18-ocean, 23-ai-navigation, 27-localization |
| 6 | Material editor, blueprint, sequencer, PCG | 20-material-editor, 21-blueprint, 22-sequencer, 19-pcg |
| 7 | Networking | 26-networking |

## COMMANDS

```bash
# No build commands yet — Phase 0 not started
# Planned:
#   cmake -B build -S . -DCMAKE_TOOLCHAIN_FILE=[vcpkg-root]/scripts/buildsystems/vcpkg.cmake
#   cmake --build build --config Debug
#   ctest --test-dir build
```

## NOTES

- Game projects are **separate repositories** — engine is a static library they link against
- Editor is a **separate executable** from runtime — `duct_editor` vs `duct_runtime`
- The editor is itself an ECS World — editor Camera, Gizmo, Selection are Entities with Components
- Phase 0 is the only phase without an explicit dependency on any other phase
- All 37 design docs were generated in a single session — coherent but may need refinement during implementation
- Phase 0 uses a handwritten CameraView struct (not ECS Camera component) as a placeholder to enable triangle rendering before ECS is implemented. In Phase 2, this is replaced with the ECS-based Camera system (see 24-camera.md)
