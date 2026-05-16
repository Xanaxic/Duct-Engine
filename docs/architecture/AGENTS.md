# Duct Engine Architecture Docs

39 design documents covering the full engine architecture, plus this local guide. No code — architecture only.

## STRUCTURE

```
docs/architecture/
├── 00-overview.md              ← START HERE: Layer stack, dependency graph, phases
│
├── 01-core/          (7 docs)  ← Engine core (L0-L5 split)
│   ├── 01-platform.md           SDL3: window, input (ActionMap), events, timing
│   ├── 02-core-foundation.md    Math, allocators, JobSystem, VFS, logging, profiler, TypeRegistry
│   ├── 03a-rendering-rhi.md     NEW L2a: Vulkan RHI abstractions, Frame Graph core, Shader system
│   ├── 03b-gpu-resource-bridge.md NEW L2b: GPU resource lifecycle, upload queue, descriptors, bindless
│   ├── 03c-rendering-scene.md   NEW L5: PBR renderer, GPU culling, lighting
│   ├── 04-ecs.md                ECS (EnTT-based): Entity/Component/View/Group/System/Query/World
│   └── 14-serialization.md      Reflection macros, binary/TOML, schema evolution
│
├── 02-systems/       (10 docs) ← Functional systems
│   ├── 05-scene-world.md        Transform hierarchy, Loose Octree, culling, LOD, world composition, scene layers, streaming
│   ├── 06-resource.md           Asset pipeline (Import→Cook→Runtime), async loading, GUID, Bundle, VFS, cache, dependency graph
│   ├── 07-physics.md            Jolt Physics: RigidBody, Collider, CharacterController, constraints, CCD, trigger, queries, streaming
│   ├── 08-animation.md          Skeletal animation, BlendTree, BlendSpace, IK (CCD/FABRIK), retargeting, root motion, compression, streaming
│   ├── 09-audio.md              miniaudio: 3D spatial, streaming, DSP effects chain, occlusion, reverb zones, prioritization, bus mixing
│   ├── vfx-particles.md         NEW L5: GPU compute particle system, emitter ECS, CPU fallback
│   ├── 13-runtime-ui.md         ImGui runtime UI: HUD, menus, font system, layout, events, animation/tweening, data binding, accessibility
│   ├── 16-post-processing.md    Bloom, TAA, DOF, SSAO (GTAO), SSR, DLSS/FSR, motion vectors, checkerboard, tone mapping, color grading
│   ├── 24-camera.md             FPS/TPS/Orbit/Cinemachine cameras, rigs, shake, blending, post-process volumes, occlusion, stacking
│   └── 25-save-system.md        World serialization, version migration, checkpoints, encryption, cloud save, incremental saves, auto-save
│
├── 03-world/         (5 docs)  ← World building
│   ├── 17-terrain.md            Heightfield, CDLOD, virtual texturing, holes/caves, decals, brush system, erosion, grass/detail, streaming
│   ├── 18-ocean.md              FFT Tessendorf waves, cascades, foam, underwater rendering, buoyancy, shoreline, reflections
│   ├── 19-pcg.md                PCG node graph, noise, grammar generation, biomes, seeds, terrain adaptation, caching, runtime PCG
│   ├── 23-ai-navigation.md      Recast/Detour NavMesh, behavior trees, perception, GOAP, crowd sim, formations, AI LOD
│   └── 31-weather.md            Sky/atmosphere, volumetric clouds, precipitation, wind, lightning, weather transitions
│
├── 04-editor/        (5 docs)  ← Editor + visual tools
│   ├── 10-scripting.md          Lua + sol2, ECS binding, coroutines, hot reload, module system, debugger, profiling, sandboxing
│   ├── 11-editor.md             ImGui docking, panels (viewport/hierarchy/inspector/console/profiler), undo/redo, PIE, prefabs, extensions
│   ├── 20-material-editor.md    Node graph → GLSL → SPIR-V, preview, material functions, layers, shader variants, code generation
│   ├── 21-blueprint.md          Visual scripting VM, bytecode ISA, event graph, debug protocol, compilation pipeline, macros, diff/merge
│   └── 22-sequencer.md          Timeline, tracks, keyframes, curves, shot tracks, blending, property binding, camera rigs, serialization
│
└── 05-infrastructure/ (11 docs) ← Infrastructure
    ├── 12-application.md        Game loop, lifecycle, PIMPL Application, headless modes, init/shutdown, PIE support [Phase 0 code-aligned]
    ├── 15-build-system.md       CMake + vcpkg manifest, presets, targets, CI matrix, clang-tidy [code-aligned]
    ├── 26-networking.md         Dedicated server, replication, RPC, prediction, interest mgmt, lag compensation, NAT traversal, security
    ├── 27-localization.md       String tables, plural rules, ICU, text shaping (HarfBuzz), pseudo-localization, translation memory
    ├── 28-testing.md            Unit/integration/golden image, CI/CD, doctest, benchmarks, 127 registered CTest entries [code-aligned]
    ├── 29-tools-cli.md          Asset cooker, shader compiler, bundle packer, project generator, localization tools, validation, profiling
    ├── 30-debugging.md          In-game console, CVars, debug draw, remote debug, assertions, cheat system, memory tools, GPU markers
    ├── error-policy.md          NEW: Unified Result<T>/Fatal/Assert error handling across all modules
    ├── threading-model.md       NEW: Global thread/ownership matrix, sync primitives, game loop timeline
    ├── gpu-feature-profile.md   NEW: Minimum GPU, required Vulkan features, CI capability, VRAM budget
    └── module-registry.md       NEW: Full dependency matrix, CMake target map, init order verification
```

## DOCUMENT CONVENTIONS

Every module doc follows the same template:

1. **职责** — Single responsibility statement
2. **依赖** — Upstream modules (with doc references). Must also reference `error-policy.md` and `threading-model.md` if the module handles errors or threading
3. **模块划分** — Internal component breakdown with design rationale
4. **接口** — Public API surface (C++ pseudo-code, Lua API)
5. **设计决策** — Decision + Reason table
6. **被依赖** — Downstream modules that depend on this (verify: low-layer modules CANNOT appear here)

## LAYER MODEL (simplified)

```
L12: Application (game loop, lifecycle)
L11: Editor  |  L10: Blueprint
L9:  Runtime UI  |  L8: Scripting
L7:  Audio  |  AI/Nav  |  Terrain · Ocean · PCG · Weather
L6:  Physics  |  Animation  |  Camera  |  Save
L5:  Scene, VFX & Scene Renderer (transform hierarchy, spatial queries, visibility; particles; PBR, lighting)
L4:  Resource & Post-Processing (asset pipeline, async loading)
L3:  ECS (EnTT-based, systems, queries)  |  Serialization / Reflection
L2b: GPU Resource Bridge (upload queue, descriptors, bindless)
L2a: Rendering RHI (Vulkan abstractions, Frame Graph, shader system)
L1:  Core Foundation (math, memory, threading, I/O, TypeRegistry)
L0:  Platform (SDL3)
```

Rule: upper depends on lower, never reverse. Same-layer modules communicate through interfaces.
Key: L2a RHI and L3 ECS are **independent** — RHI can be built before ECS. L2b depends on L2a only. L4 depends on L2a + L2b + L3.

Current resource identity note (2026-05-13): persistent resource identity uses `duct::core::Guid`/`AssetId` canonical UUIDs. `duct_asset_database` is a tool-only target that assigns stable generated-asset GUIDs from project-relative `(sourcePath, kind, slot, outputPath)` keys; runtime code consumes `.ductmanifest` v2 UUIDs through `duct_resource`, not through importer path hashes.

## READING ORDER

**First time**: `00-overview.md` → then follow the Phase Plan.

**Cross-cutting strategy docs** (inform all phases): `error-policy.md` → `threading-model.md` → `gpu-feature-profile.md` → `module-registry.md`

**By phase**:
- Phase 0: `01-platform.md` → `02-core-foundation.md` → `15-build-system.md` → `28-testing.md`
- Phase 1: `03a-rendering-rhi.md` → `03b-gpu-resource-bridge.md`
- Phase 2: `04-ecs.md` → `14-serialization.md` → `06-resource.md` → `05-scene-world.md` → `03c-rendering-scene.md` → `16-post-processing.md` → `24-camera.md` → `vfx-particles.md` *(ECS + Serialization + Resource v0 + Scene v0 implemented through Batch 3, 2026-05-03)*
- Phase 3: `07-physics.md` → `08-animation.md` → `09-audio.md` → `13-runtime-ui.md` → `25-save-system.md`
- Phase 4: `11-editor.md` → `10-scripting.md` → `29-tools-cli.md` → `30-debugging.md`
- Phase 5: `31-weather.md` → `17-terrain.md` → `18-ocean.md` → `23-ai-navigation.md` → `27-localization.md`
- Phase 6: `20-material-editor.md` → `21-blueprint.md` → `22-sequencer.md` → `19-pcg.md`
- Phase 7: `26-networking.md`

## DESIGN DECISIONS (project-wide)

| Decision | Rationale |
|----------|-----------|
| Vulkan 1.3, not OpenGL/DX12 | Cross-platform, modern, no legacy baggage |
| SDL3, not GLFW | Better gamepad, SDL_GPU future compatibility |
| EnTT-based ECS | MIT license, header-only, dense storage traversal, production-proven |
| Jolt, not Bullet/PhysX | MIT, modern API, production-proven |
| ImGui editor + runtime UI | Dev speed, single codebase for all UI |
| C++20, not C++17 | concepts, span, format — compiler support mature |
| CMake + vcpkg | Industry standard, cross-platform, CI-friendly |
| Lua + LuaJIT | Battle-tested, fast, trivial embedding |
| Static lib engine | LTO optimization, no DLL boundary overhead |

## NOTES

- Docs reference each other by filename (e.g., `04-ecs.md`) — relative to their category directory
- Numbers in filenames are for ordering only, not priority
- The `00-overview.md` is the authoritative index — always consult it after adding new docs
- ECS is the spinal cord — almost every module above L3 depends on it
- Frame Graph is the second most critical — every rendering feature is a Pass
- The editor IS an ECS World — not a separate architecture
