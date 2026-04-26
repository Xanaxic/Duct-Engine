# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

## Project Overview

Duct Engine — C++20 3D game engine (PC: Windows/Linux). Vulkan 1.3 rendering, SDL3 platform layer, ECS (EnTT-based), Jolt Physics, Lua scripting, ImGui editor + runtime UI. Currently in **Phase 0** (foundation skeleton) with Tasks 0-5 completed.

## Build & Test Commands

```bash
# Configure + build (preferred — local vcpkg toolchain)
cmake --preset debug-vcpkg
cmake --build --preset debug-vcpkg

# Alternative (external vcpkg via VCPKG_ROOT env var)
cmake --preset debug-vcpkg-env
cmake --build --preset debug-vcpkg-env

# Run all tests
ctest --preset debug --output-on-failure

# Run a single test by name (doctest filter)
./build/debug/tests/unit/duct_test_vec3 -tc="*specific_test_name*"

# Run tests filtered by label
ctest --test-dir build/debug -L unit --output-on-failure

# Run runtime / editor entry points
./build/debug/runtime-app/duct_runtime.exe
./build/debug/editor-app/duct_editor.exe
```

## Build Variants & Defines

| CMake Preset | Config | Macro | Optimization |
|-------------|--------|-------|-------------|
| `debug-vcpkg` | Debug | `DUCT_DEBUG` | -O0, asserts enabled |
| `development` | RelWithDebInfo | `DUCT_DEVELOPMENT` | -O2, asserts enabled |
| `release` | Release | `DUCT_RELEASE` | -O3, asserts compiled out |

Platform macros: `DUCT_PLATFORM_WINDOWS` / `DUCT_PLATFORM_LINUX` (set automatically).

## Source Tree

```
engine/
├── core/            # duct_core (L1): math, memory, error, log, config/CVar, profiler, VFS, type registry
├── platform/        # duct_platform (L0): SDL3 window, input, events, timing
└── rendering/       # duct_rhi (L2): Vulkan RHI abstractions
    ├── rhi/         #   RHI interface headers
    └── vulkan/      #   Vulkan backend implementation
runtime-app/         # duct_runtime executable entry point
editor-app/          # duct_editor executable entry point
tests/unit/          # Unit test executables (one per test file)
config/              # engine.toml (CVar defaults)
cmake/               # Shared CMake modules (CompilerWarnings, DuctConfig)
docs/
├── architecture/    # 37 architecture design docs (authoritative for design decisions)
├── engineering/     # Agent coding guidelines (3-layer: copilot → base → overrides)
└── implementation/  # Phase-0 implementation plan
```

**CMake targets**: `duct_core` (deps: fmt) → `duct_platform` (deps: duct_core, SDL3) → `duct_rhi` (deps: duct_core, Vulkan, VMA). Each test executable links one or more engine targets.

## Mandatory Pre-Coding Checklist

Before writing any code in this repo, read in order:
1. Relevant module doc(s) under `docs/architecture/` — every module has a doc following the template: 职责 → 依赖 → 模块划分 → 接口 → 设计决策
2. `docs/engineering/agent-coding-guidelines.md` — universal coding rules
3. `docs/engineering/project-coding-overrides.md` — project-specific overrides (currently none)

## Code Conventions (Non-Negotiable)

- **Namespace**: `duct::<module>` (e.g., `duct::math`, `duct::log`, `duct::config`, `duct::memory`)
- **Naming**: types/functions `PascalCase`, member variables `camelCase_` (trailing underscore), constants `kPascalCase`, macros `ALL_CAPS`, files `snake_case.h/.cpp`
- **Formatting**: `.clang-format` (BasedOnStyle: LLVM, 4-space indent, 100-col limit, PointerAlignment: Left)
- **Error handling**: All fallible operations return `duct::Result<T>` / `Result<void>`. Never use bool/nullptr to signal errors. No silent fallbacks.
- **Layer discipline**: Upper layers depend on lower layers ONLY. Never introduce reverse dependencies. Same-layer modules communicate through interfaces.
- **Components are pure data**: No logic in ECS components.
- **Public headers must be self-contained**: No implicit includes.
- **Keep changes minimal**: Do not refactor unrelated code, do not introduce workarounds, do not suppress warnings/checks to "fix" issues.

## Layer Architecture

```
L12: Application          L11: Editor | L10: Blueprint
L9:  Runtime UI           L8:  Scripting
L7:  Audio | AI/Nav | Terrain · Ocean · PCG
L6:  Physics | Animation | Camera | Save
L5:  Scene & World | VFX | Scene Renderer
L4:  Resource & Post-Processing
L3:  ECS (EnTT) | Serialization/Reflection
L2b: GPU Resource Bridge          L2a: Rendering RHI (Vulkan)
L1:  Core Foundation (math, memory, threading, I/O, CVar, TypeRegistry)
L0:  Platform (SDL3)
```

Key: L2a RHI and L3 ECS are **independent** — no dependency between them. L2b depends on L2a only. L4+ depends on both.

## Key Design Decisions

- **Vulkan 1.3 only** (no 1.2 fallback) — Dynamic Rendering, Timeline Semaphores, Synchronization2
- **SDL3** (not GLFW) — better gamepad, SDL_GPU future compatibility
- **EnTT-based ECS** — MIT license, header-only, dense storage
- **Jolt Physics** — MIT, production-proven (Horizon Forbidden West)
- **Self-written math library** — column-major storage (matches Vulkan/GLSL), SIMD runtime dispatch, no GLM dependency
- **C++20** — concepts, span, format, constexpr
- **Static library engine** — no DLL boundary overhead, LTO optimization
- **Editor IS an ECS World** — editor camera, gizmo, selection are entities with components
- **Game projects are separate repositories** — engine is a static library they link against

## Commit Convention

Conventional Commits: `type(scope): subject` (in English). Types: `feat`, `fix`, `refactor`, `docs`, `test`, `build`, `ci`, `chore`.

## Current Phase (0) Status

**Completed**: Task 0 (build system), Task 1 (error handling / Result<T>), Task 2 (logging), Task 3 (math library), Task 4 (memory allocators), Task 5 (CVar system)
**Next up**: Task 6 (Tracy profiler), Task 7 (VFS), Task 8 (TypeRegistry), Task 9 (SDL3 window + events)
**Tests**: 15/15 passing (60+ test cases)
