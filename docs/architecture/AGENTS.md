# Duct Engine Architecture Docs

31 documents covering the full engine design. No code — architecture only.

## STRUCTURE

```
docs/architecture/
├── 00-overview.md              ← START HERE: Layer stack, dependency graph, phases
│
├── 01-core/          (5 docs)  ← Engine core (L0-L3)
│   ├── 01-platform.md           SDL3: window, input (ActionMap), events, timing
│   ├── 02-core-foundation.md    Math, allocators, JobSystem, VFS, logging, profiler
│   ├── 03-rendering.md          Vulkan RHI, Frame Graph, PBR, lighting, GPU resources
│   ├── 04-ecs.md                Archetype ECS: Entity/Component/Archetype/Chunk/System/Query/World
│   └── 14-serialization.md      Reflection macros, binary/TOML, schema evolution
│
├── 02-systems/       (9 docs)  ← Functional systems
│   ├── 05-scene-world.md        Transform hierarchy, Octree, frustum culling, LOD
│   ├── 06-resource.md           Asset pipeline, async loading, GUID, Bundle, VFS
│   ├── 07-physics.md            Jolt Physics: RigidBody, Collider, ECS bridge
│   ├── 08-animation.md          Skeletal animation, BlendTree, ComputeSkinning
│   ├── 09-audio.md              miniaudio: 3D spatial, streaming
│   ├── 13-runtime-ui.md         ImGui runtime UI: HUD, menus, ECS data binding
│   ├── 16-post-processing.md    Bloom, TAA, DOF, SSAO, SSR, tonemapping, color grading
│   ├── 24-camera.md             FPS/TPS/Orbit/Cinemachine cameras, blending, split-screen
│   └── 25-save-system.md        World serialization, version migration, checkpoints
│
├── 03-world/         (4 docs)  ← World building
│   ├── 17-terrain.md            Heightfield, CDLOD, material layers, vegetation
│   ├── 18-ocean.md              FFT Tessendorf waves, cascades, foam, underwater
│   ├── 19-pcg.md                PCG node graph, noise system, roads, dungeons, biomes
│   └── 23-ai-navigation.md      Recast/Detour NavMesh, behavior trees, perception
│
├── 04-editor/        (5 docs)  ← Editor + visual tools
│   ├── 10-scripting.md          Lua + sol2, ECS binding, hot reload
│   ├── 11-editor.md             ImGui panels, viewport, inspector, undo/redo, editor ECS
│   ├── 20-material-editor.md    Node graph → GLSL → SPIR-V, real-time preview
│   ├── 21-blueprint.md          Visual scripting VM, event graph, bytecode
│   └── 22-sequencer.md          Timeline, tracks, keyframes, sub-sequences
│
└── 05-infrastructure/ (7 docs) ← Infrastructure
    ├── 12-application.md        Game loop, lifecycle, module system
    ├── 15-build-system.md       CMake + vcpkg, directory layout, code style
    ├── 26-networking.md         Dedicated server, replication, RPC, prediction
    ├── 27-localization.md       String tables, fallback chain, font fallback
    ├── 28-testing.md            Unit/integration/golden image, CI/CD
    ├── 29-tools-cli.md          Asset cooker, shader compiler, bundle packer
    └── 30-debugging.md          In-game console, CVars, debug draw, crash reporter
```

## DOCUMENT CONVENTIONS

Every module doc follows the same template:

1. **职责** — Single responsibility statement
2. **依赖** — Upstream modules (with doc references)
3. **模块划分** — Internal component breakdown with design rationale
4. **接口** — Public API surface (C++ pseudo-code, Lua API)
5. **设计决策** — Decision + Reason table
6. **被依赖** — Downstream modules that depend on this

## LAYER MODEL (simplified)

```
L12: Application (game loop, lifecycle)
L11: Editor  |  L10: Scripting  |  L10b: Blueprint
L9:  Runtime UI  |  L8: Audio  |  L7: AI/Nav  |  Camera  |  Save
L6:  Physics  |  Animation
World Building: Terrain · Ocean · PCG
L5:  Scene & World (transform hierarchy, spatial, culling)
L4:  Resource Management (asset pipeline, async load)
L3:  ECS Core (archetypes, systems, queries)
Serialization / Reflection
L2:  Rendering (Vulkan RHI, Frame Graph, PBR, PostProcess)
L1:  Core Foundation (math, memory, threading, I/O)
L0:  Platform (SDL3)
```

Rule: upper depends on lower, never reverse. Same-layer modules communicate through interfaces.

## READING ORDER

**First time**: `00-overview.md` → then follow the Phase Plan.

**By phase**:
- Phase 0: `01-platform.md` → `02-core-foundation.md` → `15-build-system.md` → `28-testing.md`
- Phase 1: `03-rendering.md` → `16-post-processing.md` → `24-camera.md`
- Phase 2: `04-ecs.md` → `14-serialization.md` → `05-scene-world.md` → `06-resource.md`
- Phase 3: `07-physics.md` → `08-animation.md` → `09-audio.md` → `13-runtime-ui.md` → `25-save-system.md`
- Phase 4: `11-editor.md` → `10-scripting.md` → `29-tools-cli.md` → `30-debugging.md`
- Phase 5: `17-terrain.md` → `18-ocean.md` → `23-ai-navigation.md` → `27-localization.md`
- Phase 6: `20-material-editor.md` → `21-blueprint.md` → `22-sequencer.md` → `19-pcg.md`
- Phase 7: `26-networking.md`

## DESIGN DECISIONS (project-wide)

| Decision | Rationale |
|----------|-----------|
| Vulkan 1.3, not OpenGL/DX12 | Cross-platform, modern, no legacy baggage |
| SDL3, not GLFW | Better gamepad, SDL_GPU future compatibility |
| Archetype ECS, not sparse-set | Cache-friendly traversal, SoA memory layout |
| Custom ECS, not EnTT | Learning, full control, no dependency risk (can swap later) |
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
