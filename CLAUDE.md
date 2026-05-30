# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

**Repository-wide policy** (applies to every assistant, not only Claude): read **`.github/copilot-instructions.md`** first for the short mandatory read order and non-negotiable rules, then the engineering docs below.

## Project Overview

Duct Engine — C++20 3D game engine (PC: Windows/Linux). Vulkan 1.3 rendering, SDL3 platform layer, ECS (EnTT-based), Jolt Physics, Lua scripting, ImGui editor + runtime UI. **Phase 0 is complete** (Tasks 0-13); Phase 2 engine core is substantially underway — ECS, Serialization, Scene, Resource, Scene Renderer, GPU Upload, Post-Processing, and Camera all have v0 implementations in place.

## Command Execution Rules

Claude Code may run in either PowerShell or Bash-like environments. Before running any command,
match the command syntax to the actual active shell shown by the tool/environment.

- In PowerShell, use PowerShell cmdlets and syntax: `Get-ChildItem`, `Select-Object`,
  `Where-Object`, `.\tools\script.ps1`, `$env:NAME`.
- In Bash, use POSIX/GNU commands and syntax: `find`, `ls`, `grep`, `sed`, `./tools/script.sh`,
  `NAME=value`.
- Never paste PowerShell pipelines into Bash. For example, do not run
  `Get-ChildItem ... | Select-Object ...` in a `bash` tool.
- Never paste Bash pipelines into PowerShell unless the commands are known to exist in the current
  Windows environment.
- If a command fails with `command not found`, stop and translate the command to the active shell
  instead of retrying the same syntax.
- Prefer cross-shell tools already used in this repo when possible: `rg`, `cmake`, `ctest`, and
  repository scripts under `tools/`.

## Tool Calling Rules

When calling tools, follow these rules strictly. They override conflicting habits from chat
training.

### Argument Formatting

1. Omit optional fields you do not need. Do not send `null`, empty strings, empty objects, or empty
   arrays as placeholders. If an optional field has no value, leave it out of the JSON entirely.
2. Match the container type exactly:
   - Array fields take JSON arrays, such as `["a", "b"]`; never a stringified array, object, or bare
     string.
   - Single-element arrays still need brackets, such as `["foo"]`, not `"foo"`.
   - Object fields take JSON objects, not arrays or strings.
3. Strings are raw strings. Do not wrap values in extra quotes, code fences, or Markdown.
4. Numbers and booleans are unquoted: `30`, not `"30"`; `true`, not `"true"`.

### Paths and Identifiers

5. File paths, URLs, IDs, and similar fields passed to tools must be plain raw values. Never format
   them as Markdown links, never wrap them in backticks, and never add explanatory parentheses.
   Correct: `"/Users/me/notes.md"`. Wrong: `"[notes.md](http://notes.md)"`,
   `` `"/Users/me/notes.md"` ``, or `"/Users/me/notes.md (the notes file)"`.
6. If a tool description says "path", treat the field as input to a filesystem call. Use no
   formatting or decoration.

### Related Parameters

7. When a tool has paired parameters, such as `offset` + `limit`, `start` + `end`, or `from` + `to`,
   provide both or neither. Read the description; half of a pair often produces an error.

### Recovery

8. If a tool returns a validation error, read the error message carefully and fix only what it
   complains about. Do not rewrite the whole call. Do not retry the same arguments.
9. If a tool returns a "Note:" with a defaulted value, treat it as informational, not an error.
   Continue the task. If the default is wrong, retry with the correct explicit value.

### Tool Selection

10. Use the tool whose description matches your intent most specifically. Do not reach for a shell
    command if a dedicated tool exists. Do not reach for code execution when a single-purpose tool
    can handle the task.

## Build & Test Commands

```powershell
# Configure + build (preferred — local vcpkg toolchain)
.\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg
.\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg

# Alternative (external vcpkg via VCPKG_ROOT env var)
.\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-env
.\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-env

# Run all tests
.\tools\with_msvc_env.ps1 ctest --preset debug --output-on-failure

# Optional clang-cl workflow used by VS Code tasks
.\tools\with_msvc_env.ps1 cmake --preset debug-clangcl-vcpkg
.\tools\with_msvc_env.ps1 cmake --build --preset debug-clangcl-vcpkg
.\tools\with_msvc_env.ps1 ctest --preset debug-clangcl --output-on-failure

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
└── rendering/       # duct_rhi / duct_frame_graph / duct_gpu_bridge / duct_gpu_upload
    ├── rhi/         #   RHI interface headers
    ├── frame_graph/ #   Frame Graph v0 target
    ├── gpu_bridge/  #   GPU Resource Bridge foundation
    ├── gpu_upload/  #   GPU upload glue (CPU resource → GPU buffer)
    └── vulkan/      #   Vulkan backend implementation
runtime-app/         # duct_runtime executable entry point
editor-app/          # duct_editor executable entry point
tests/unit/          # Unit test executables (one per test file)
config/              # engine.toml (CVar defaults)
cmake/               # Shared CMake modules (CompilerWarnings, DuctConfig)
docs/
├── architecture/    # 39 architecture design docs (authoritative for design decisions)
├── engineering/     # Agent coding guidelines (3-layer: workspace AI entry → base → overrides)
└── implementation/  # Phase-0 implementation plan
```

**Current CMake targets** (engine static libs): `duct_core`; `duct_platform` (deps: `duct_core`, SDL3); `duct_rhi` (deps: `duct_core`, `duct_platform`, Vulkan); `duct_rhi_vulkan` (Vulkan backend, deps: `duct_rhi`); `duct_frame_graph` (deps: `duct_core`, `duct_rhi`); `duct_gpu_bridge` (deps: `duct_core`, `duct_rhi`); `duct_gpu_upload` (deps: `duct_core`, `duct_resource`, `duct_gpu_bridge`, `duct_rhi`); `duct_ecs` (deps: `duct_core`, EnTT); `duct_serialization` (deps: `duct_core`); `duct_resource` (deps: `duct_core`, `duct_serialization`); `duct_scene` (deps: `duct_core`, `duct_ecs`, `duct_serialization`); `duct_scene_renderer` (deps: `duct_core`, `duct_rhi`, `duct_scene`); `duct_postprocess` (deps: `duct_core`, `duct_rhi`); `duct_camera` (deps: `duct_core`, `duct_ecs`); `duct_application`. Tool targets: `duct_asset_database`; `duct_asset_manifest_io`; `duct_asset_importer_core`; `duct_asset_importer` (executable). Entry points: `duct_runtime`; `duct_editor`. Each test executable links one or more engine targets.

## Mandatory Pre-Coding Checklist

Before writing any code in this repo, read in order:
1. `.github/copilot-instructions.md` — workspace AI entry (short mandatory order + non-negotiables; same file for Copilot/Cursor/others)
2. Relevant module doc(s) under `docs/architecture/` — every module has a doc following the template: 职责 → 依赖 → 模块划分 → 接口 → 设计决策
3. `docs/engineering/agent-coding-guidelines.md` — universal coding rules
4. `docs/engineering/project-coding-overrides.md` — project-specific overrides (currently none)

## Code Conventions (Non-Negotiable)

- **Namespace**: `duct::<module>` (e.g., `duct::math`, `duct::log`, `duct::config`, `duct::memory`)
- **Naming**: types/functions `PascalCase` except math primitives such as `float3`/`float4x4`; private/protected class state `camelCase_`; public pure-data fields `camelCase`; constants `kPascalCase`; macros `ALL_CAPS`; files `snake_case.h/.cpp`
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
L7:  Audio | AI/Nav | Terrain · Ocean · PCG · Weather
L6:  Physics | Animation | Camera | Save
L5:  Scene & World | VFX | Scene Renderer
L4:  Resource & Post-Processing
L3:  ECS (EnTT) | Serialization/Reflection
L2b: GPU Resource Bridge          L2a: Rendering RHI (Vulkan)
L1:  Core Foundation (math, memory, threading, I/O, CVar, TypeRegistry)
L0:  Platform (SDL3)
```

Key: L2a RHI and L3 ECS are **independent** — no dependency between them. L2b depends on L2a plus Core, never on ECS. L4+ depends on the lower layers it needs.

## Key Design Decisions

- **Vulkan 1.3 only** (no 1.2 fallback) — Dynamic Rendering is used; Synchronization2 is now fully in use (all submits use `vkQueueSubmit2`, all barriers use `vkCmdPipelineBarrier2` + `VkImageMemoryBarrier2`); Timeline Semaphores are not implemented (future direction)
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

## Current Status

**Completed**: Phase 0 Tasks 0-13, including build/test infrastructure, core error/log/math/memory/CVar/profiler/VFS/type registry, SDL3 platform, Vulkan device/swapchain clear path, Application loop, Frame Graph v0, and GPU Bridge foundation.
**Next up**: Phase 2 continued — Resource pipeline hardening, remaining Scene Renderer follow-up, VFX particles, and editor/tooling foundations.
**Tests**: See CI or run `ctest -N` for the current count; a small number of GPU/window integration tests are disabled unless GPU presets are used.
