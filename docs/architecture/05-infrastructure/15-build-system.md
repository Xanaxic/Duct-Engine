---
id: build-system
layer: 12
title: Build System
status: v0
group: infrastructure
cmake_targets: []
depends_on: []
standards:
  layer-discipline: implements
  result-error-handling: implements
  stable-guid-identity: n/a
  versioned-persistent-format: n/a
  components-pure-data: n/a
---

# Build System & Project Organization

## 职责

定义引擎和项目的目录结构、构建系统、第三方依赖管理，以及引擎/游戏项目的边界划分。**这是 Phase 0 实际开工前必须确定的部分。**

## 依赖

- 无（工具链层面）

---

## 目录结构

```
Duct Engine/
├── engine/                               ← 引擎源码 (all static library targets)
│   ├── core/                             ← L1: Core Foundation (duct_core)
│   │   ├── error/                        ←   Result<T>, ErrorCode, assert
│   │   ├── math/                         ←   Vec2/3/4, Mat3/4, Quat, geometry, SIMD
│   │   ├── memory/                       ←   Allocators: default, pool, linear
│   │   ├── log/                          ←   Logging system + sinks
│   │   ├── config/                       ←   engine_config, project manifests
│   │   ├── profiler/                     ←   Tracy profiler wrapper
│   │   ├── io/                           ←   Virtual File System
│   │   └── reflection/                   ←   Type Registry
│   ├── platform/                         ← L0: Platform (duct_platform)
│   │   └── sdl3/                         ←   SDL3 event converter + platform impl
│   ├── rendering/                        ← L2: Rendering
│   │   ├── rhi/                          ← L2a: RHI interface headers (duct_rhi)
│   │   ├── vulkan/                       ← L2a: Vulkan backend impl (duct_rhi_vulkan)
│   │   ├── d3d12/                        ← L2a: D3D12 backend impl (duct_rhi_d3d12, Windows-only)
│   │   ├── rhi_dispatch/                 ← L2a: Public backend dispatch (duct_rhi_dispatch)
│   │   ├── frame_graph/                  ← L2a: Frame Graph (duct_frame_graph)
│   │   └── gpu_runtime/                   ← L2b: GPU Runtime (duct_gpu_runtime)
│   ├── ecs/                              ← L3: ECS Core (duct_ecs)
│   ├── scene/                            ← L5: Scene & World (duct_scene)
│   ├── resource/                         ← L4: Resource Management (future)
│   ├── physics/                          ← L6: Physics / Jolt (future)
│   ├── animation/                        ← L6: Animation (future)
│   ├── audio/                            ← L7: Audio (future)
│   ├── ui/                               ← L9: Runtime UI (future)
│   ├── scripting/                        ← L8: Scripting / Lua (future)
│   ├── editor/                           ← L11: Editor Core (future)
│   ├── serialization/                    ← L3: Reflection & Serialization (duct_serialization)
│   ├── camera/                           ← L6: Camera (future)
│   ├── ai/                               ← L7: AI/Navigation (future)
│   ├── terrain/                          ← L7: Terrain (future)
│   ├── ocean/                            ← L7: Ocean (future)
│   ├── pcg/                              ← L7: Procedural Generation (future)
│   ├── blueprint/                        ← L10: Blueprint (future)
│   ├── sequencer/                        ← L11: Sequencer (future)
│   ├── network/                          ← L9: Networking (future)
│   ├── vfx/                              ← L5: VFX/Particles (future)
│   ├── save/                             ← L6: Save System (future)
│   ├── localization/                     ← L7: Localization (future)
│   └── application/                      ← L12: Application + Game Loop (duct_application)
│
├── editor-app/                           ← Editor executable (duct_editor)
│   └── main.cpp
│
├── runtime-app/                          ← Pure runtime executable (duct_runtime)
│   └── main.cpp
│
├── tests/                                ← Tests
│   ├── unit/
│   │   ├── core/                         ← Unit tests for duct_core
│   │   ├── math/                         ← Unit tests for math types
│   │   ├── platform/                     ← Unit tests for duct_platform
│   │   ├── rendering/                    ← Unit tests for duct_rhi / duct_frame_graph / duct_gpu_runtime
│   │   ├── ecs/                          ← Unit tests for duct_ecs
│   │   ├── serialization/                ← Unit tests for duct_serialization
│   │   └── scene/                        ← Unit tests for duct_scene
│   ├── integration/
│   │   └── rendering/                    ← GPU integration tests (off by default)
│   └── benchmark/
│       └── math/                         ← Math micro-benchmarks
│
├── tools/                                ← CLI tools (future)
│   ├── asset-cooker/
│   ├── shader-compiler/
│   └── scene-batcher/
│
├── shaders/                              ← Runtime shader package root
│   ├── shader_packages.ductshader
│   ├── src/                              ← Stage sources and shared includes
│   └── compiled/                         ← Committed SPIR-V / DXIL by domain
│
├── extern/                               ← Third-party submodules + local vcpkg
│   └── vcpkg/                            ← vcpkg as git submodule (toolchain + ports)
│
├── cmake/                                ← Shared CMake modules
│   └── CompilerWarnings.cmake
│
├── config/                               ← Default engine configuration
│   └── engine.toml
│
├── resources/                            ← Platform resources (icons, manifests)
│   └── windows/
│       ├── runtime.rc
│       └── editor.rc
│
├── docs/                                 ← Documentation
│   └── architecture/
│
├── CMakeLists.txt                        ← Root CMake
├── CMakePresets.json                     ← CMake presets (base, MSVC/Ninja, GPU, sanitizer, compiler variants)
├── vcpkg.json                            ← vcpkg manifest (declarative dependencies)
├── vcpkg-configuration.json              ← vcpkg custom registries / overlays
├── .clang-format                         ← Formatting rules; version pin in tools/clang-format-version.txt
└── .clang-tidy                           ← Static analysis checks
```

**CMake target dependency graph:**

```
duct_core  (L1: math, memory, error, log, config, profiler, vfs, type-registry)
  |-- fmt (via vcpkg)
  |-- zstd (via vcpkg)
  |-- tracy (optional, off by default in Phase 0)

duct_platform  (L0: SDL3 window, events, input, timing)
  |-- duct_core
  |-- SDL3::SDL3 (via vcpkg, with vulkan feature)

duct_rhi  (L2a: backend-neutral RHI contract)
  |-- duct_core

duct_rhi_vulkan  (L2a: Vulkan RHI backend)
  |-- duct_rhi
  |-- duct_platform
  |-- Vulkan::Vulkan (via vcpkg)

duct_rhi_d3d12  (L2a: D3D12 RHI backend resource/draw slice, Windows-only)
  |-- duct_rhi
  |-- duct_platform
  |-- SDL3::SDL3 (private HWND extraction)
  |-- directx12-agility (vcpkg app-local Core + SDK Layers)
  |-- d3d12.lib / dxgi.lib (Windows SDK)

duct_rhi_dispatch  (L2a: public backend factory/adapter dispatch)
  |-- duct_rhi
  |-- duct_rhi_vulkan
  |-- duct_rhi_d3d12 (only when DUCT_RHI_ENABLE_D3D12=ON)

duct_frame_graph  (L2a: Frame Graph)
  |-- duct_core
  |-- duct_rhi

duct_gpu_runtime  (L2b: GPU Runtime)
  |-- duct_core
  |-- duct_rhi

duct_ecs  (L3: ECS)
  |-- duct_core

duct_serialization  (L3: Reflection & Serialization)
  |-- duct_core

duct_scene  (L5: Scene & World)
  |-- duct_ecs
  |-- duct_serialization

duct_application  (L12: Application shell + game loop)
  |-- duct_core
  |-- duct_platform
  |-- duct_rhi
  |-- duct_rhi_dispatch

duct_runtime  (executable: pure runtime, no editor)
  |-- duct_application

duct_editor  (executable: editor mode, no headless yet)
  |-- duct_editor_app  (L12; the only editor library that may depend on duct_application)
```

Key architectural points:
- `duct_core` has no dependencies on any other engine module.
- `duct_rhi` (L2a) and `duct_ecs` (L3) are **independent** -- no dependency between them.
- `duct_frame_graph` and `duct_gpu_runtime` each depend on `duct_rhi` but not on each other.
- `duct_scene` depends on `duct_ecs` and `duct_serialization`, and has no rendering/platform dependency.
- `duct_application` links `duct_core`, `duct_platform`, `duct_rhi`, and `duct_rhi_dispatch` -- it is the common shell for both editor and runtime. It must not link a concrete backend only to obtain the public factory.
- All targets are `STATIC` libraries except the two executables (`duct_runtime`, `duct_editor`).

### Game Project Directory (Separate Repository)

```
MyGame/
├── assets/                        ← Game assets (source format)
│   ├── textures/
│   ├── models/
│   ├── materials/
│   ├── animations/
│   ├── audio/
│   ├── scripts/
│   ├── scenes/
│   ├── prefabs/
│   ├── fonts/
│   └── shaders/                   ← Project-specific shaders
│
├── cooked/                        ← Cooked assets (gitignored)
│
├── config/
│   ├── engine.toml
│   ├── input.toml
│   └── project.toml
│
├── src/                           ← C++ game code
│   └── game_main.cpp
│
├── CMakeLists.txt                 ← References Duct Engine CMake
└── game.toml                      ← Project descriptor
```

---

## Build System: CMake

### Why CMake

| Candidate | Assessment |
|-----------|------------|
| **CMake** | Industry standard, near-universal C++ library support, excellent IDE integration (CLion / VS / VSCode) |
| Premake | Lua scripting, simple but small ecosystem |
| xmake | Modern, but small community |
| Bazel | Used by Google, but heavy configuration |

**Selected: CMake.** Minimum version: 3.21 (required for `CMAKE_CXX_STANDARD` with C++20, presets JSON support).

### Compilers and Standard

| Platform | Compiler | C++ Standard |
|----------|----------|-------------|
| Windows | MSVC 2022+ (17.x) / clang-cl (LLVM 16+, MSVC ABI) | **C++20** |
| Linux | GCC 13+ / Clang 16+ | **C++20** |

**Key C++20 features used:** concepts, `std::span`, `constexpr` enhancements, `std::format`, `std::source_location`.

### Root CMakeLists.txt Structure

The root `CMakeLists.txt` sets up the project-wide configuration and delegates to subdirectories:

```cmake
cmake_minimum_required(VERSION 3.21)

# Use CMake's MSVC debug information abstraction when available.
# This must be set before project()/enable_language() for CMP0141.
if(POLICY CMP0141)
    cmake_policy(SET CMP0141 NEW)
    set(DUCT_MSVC_EMBED_DEBUG_INFO_VIA_CMAKE ON)
    set(CMAKE_MSVC_DEBUG_INFORMATION_FORMAT
        "$<$<CONFIG:Debug,RelWithDebInfo>:Embedded>")
else()
    set(DUCT_MSVC_EMBED_DEBUG_INFO_VIA_CMAKE OFF)
endif()

# Local vcpkg toolchain auto-detection
set(DUCT_LOCAL_VCPKG_TOOLCHAIN
    "${CMAKE_CURRENT_LIST_DIR}/extern/vcpkg/scripts/buildsystems/vcpkg.cmake")

if(NOT DEFINED CMAKE_TOOLCHAIN_FILE AND EXISTS "${DUCT_LOCAL_VCPKG_TOOLCHAIN}")
    set(CMAKE_TOOLCHAIN_FILE "${DUCT_LOCAL_VCPKG_TOOLCHAIN}"
        CACHE FILEPATH "Duct Engine vcpkg toolchain")
endif()

set(VCPKG_APPLOCAL_DEPS OFF CACHE BOOL
    "Duct Engine stages runtime DLLs explicitly through DuctRuntimeDlls" FORCE)

set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)

project(DuctEngine VERSION 0.1.0 LANGUAGES CXX)

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)

if(CMAKE_CXX_COMPILER_ID STREQUAL "MSVC")
    set(CMAKE_CXX17_STANDARD_COMPILE_OPTION "/std:c++17")
    set(CMAKE_CXX17_EXTENSION_COMPILE_OPTION "/std:c++17")
    set(CMAKE_CXX20_STANDARD_COMPILE_OPTION "/std:c++20")
    set(CMAKE_CXX20_EXTENSION_COMPILE_OPTION "/std:c++20")
    add_compile_options("$<$<COMPILE_LANGUAGE:CXX>:/Zc:preprocessor>")

    foreach(feature cxx_std_17 cxx_std_20)
        if(NOT "${feature}" IN_LIST CMAKE_CXX_COMPILE_FEATURES)
            list(APPEND CMAKE_CXX_COMPILE_FEATURES ${feature})
        endif()
    endforeach()
endif()

if(MSVC)
    foreach(config DEBUG RELWITHDEBINFO)
        foreach(flag_var CMAKE_CXX_FLAGS_${config} CMAKE_C_FLAGS_${config})
            if(DEFINED ${flag_var})
                string(REPLACE "/Zi" "" ${flag_var} "${${flag_var}}")
                string(REPLACE "-Zi" "" ${flag_var} "${${flag_var}}")
                string(REPLACE "/ZI" "" ${flag_var} "${${flag_var}}")
                string(REPLACE "-ZI" "" ${flag_var} "${${flag_var}}")
                if(NOT DUCT_MSVC_EMBED_DEBUG_INFO_VIA_CMAKE AND
                   NOT "${${flag_var}}" MATCHES "(^| )[/-]Z7($| )")
                    string(APPEND ${flag_var} " /Z7")
                endif()
                set(${flag_var} "${${flag_var}}" CACHE STRING
                    "MSVC ${config} flags without external compile PDB debug info" FORCE)
            endif()
        endforeach()
    endforeach()
endif()

# Default to Debug if no build type specified
if(NOT CMAKE_CONFIGURATION_TYPES AND NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Debug CACHE STRING "Build type" FORCE)
endif()

set_property(GLOBAL PROPERTY USE_FOLDERS ON)

# Project options
option(DUCT_WARNINGS_AS_ERRORS "Treat compiler warnings as errors" ON)
option(DUCT_ENABLE_TESTS "Build Duct Engine tests" ON)
option(DUCT_ENABLE_GPU_TESTS "Enable GPU and window integration tests (requires GPU backend and display)" OFF)
option(DUCT_BUILD_LABS "Build experimentation labs under labs/ (sandbox executables, not shipped)" OFF)
option(DUCT_REQUIRE_SHADER_VALIDATION_TOOLS "Require GLSL/SPIR-V validation tools during configure" OFF)
```

`DUCT_REQUIRE_SHADER_VALIDATION_TOOLS` defaults to `OFF` for local Windows development where `glslangValidator` / `spirv-val` may not be installed. It is forced **`ON`** in:

- All Linux CMake presets (`linux-gcc-vcpkg-env`, `linux-clang-vcpkg-env`, and sanitizer variants that inherit from them)
- The WSL local verification script (`tools/run_wsl_linux_verification.ps1`)

When `ON`, missing shader validation tools are a **configure-time fatal error**. The `duct_validate_shaders` target is also explicitly built and run before CTest in the WSL verification script.

Shader validation is therefore a **local/WSL gate**: hosted CI runners do not provide pinned
`glslangValidator`/`spirv-val` tools, so the CI CTest invocations keep `-LE tools` and skip the
`duct_validate_shaders` CTest entry. Local runs of the daily test preset (which does not pass
`-LE tools`) execute it when the tools are installed, and the WSL verification script explicitly
builds and runs the target.

```cmake
include(CompilerWarnings)
include(DuctHeaderDependencies)
include(DuctPrecompiledHeaders)
include(DuctRuntimeDlls)
if(DUCT_ENABLE_TESTS)
    include(DuctTests)
endif()

# Platform-specific
if(WIN32)
    enable_language(RC)
endif()

if(DUCT_ENABLE_TESTS)
    enable_testing()
endif()

# Subdirectories
add_subdirectory(engine)
add_subdirectory(runtime-app)
add_subdirectory(editor-app)
add_subdirectory(tools/asset_database)
add_subdirectory(tools/asset_manifest_io)
add_subdirectory(tools/asset_importer)
add_subdirectory(tools/generate_editor_box)
add_subdirectory(shaders)

if(DUCT_BUILD_LABS)
    add_subdirectory(labs)
endif()

if(DUCT_ENABLE_TESTS)
    add_subdirectory(tests)
endif()
```

### Windows Runtime DLL Staging

Duct disables vcpkg's implicit per-executable `VCPKG_APPLOCAL_DEPS` copy path and owns runtime DLL
availability explicitly:

- Product/tool executables (`duct_runtime`, `duct_editor`, `duct_asset_importer`) call
  `duct_copy_runtime_dlls(target)`, which keeps them directly launchable from their output
  directory.
- The vcpkg dependency scan treats existing DLLs in the target output directory as stale copied
  artifacts, not authoritative dependency sources. If a target directory copy and the active vcpkg
  bin directory contain the same DLL name, the vcpkg bin copy is the source for staging; other
  multi-directory conflicts remain hard errors.
- GoogleTest executables default to `duct_configure_test_runtime_dlls(target)`, which uses CMake's
  `TEST_LAUNCHER` to prepend the test output directory and the active vcpkg runtime bin directory to
  `PATH` for both `gtest_discover_tests(... DISCOVERY_MODE PRE_TEST)` and actual CTest execution.
- Hand-written CTest compatibility entries for GoogleTest executables must use
  `duct_add_runtime_test(target name)` so they inherit the same launcher instead of starting the
  executable with a bare `$<TARGET_FILE:...>` command.
- When `directx12-agility` targets are available, both runtime helpers stage the package-matched
  `D3D12Core.dll` and `d3d12SDKLayers.dll` under executable-relative `D3D12/`. D3D12-linked final
  executables export `D3D12SDKVersion` and `D3D12SDKPath=.\\D3D12\\`; the loader contract therefore
  selects these files rather than a potentially mismatched host Core/SDK Layers pair.
- `DUCT_COPY_TEST_RUNTIME_DLLS=ON` is the opt-in fallback when a specific local workflow must launch
  test executables directly outside CTest.

This avoids multiplying vcpkg applocal scans and DLL copies by the number of test executables while
preserving direct launch behavior for product-facing binaries.

### Engine Libraries: Modular Static Targets

Each engine module is a **separate `STATIC` library target**. There is no monolithic `duct_engine` library. This design enables:
- **Incremental linking** -- changing one module does not relink everything.
- **Explicit dependency tracking** -- CMake propagates dependencies correctly.
- **Test isolation** -- each test executable links only the modules it needs.

#### duct_core (L1: Core Foundation)

`duct_core` is a `STATIC` target defined by `engine/core/CMakeLists.txt`. Its source list groups
error/result, math, memory, log, config, profiler, VFS, and reflection implementation files; that
module CMake file is the single source of truth, so no second copy of the file list is kept here.
Its usage requirements (public include root, `cxx_std_20`, build-config defines
`DUCT_DEBUG`/`DUCT_DEVELOPMENT`/`DUCT_RELEASE`, platform defines, and the optional Tracy
dependency) are set through `target_*` commands in the same file.

```cmake
target_include_directories(duct_core PUBLIC ${PROJECT_SOURCE_DIR})
target_compile_features(duct_core PUBLIC cxx_std_20)

# Build-config conditional defines
target_compile_definitions(duct_core PUBLIC
    $<$<CONFIG:Debug>:DUCT_DEBUG>
    $<$<CONFIG:RelWithDebInfo>:DUCT_DEVELOPMENT>
    $<$<CONFIG:Release>:DUCT_RELEASE>
)

# Platform conditional defines
if(WIN32)
    target_compile_definitions(duct_core PUBLIC DUCT_PLATFORM_WINDOWS)
elseif(UNIX AND NOT APPLE)
    target_compile_definitions(duct_core PUBLIC DUCT_PLATFORM_LINUX)
endif()

# Tracy profiler (off by default in Phase 0)
option(DUCT_ENABLE_PROFILING "Enable Tracy profiler integration" OFF)
if(DUCT_ENABLE_PROFILING)
    find_package(Tracy CONFIG REQUIRED)
    target_compile_definitions(duct_core PUBLIC DUCT_ENABLE_PROFILING)
    target_link_libraries(duct_core PUBLIC Tracy::TracyClient)
endif()

duct_set_target_warnings(duct_core)
```

Public include root: `${PROJECT_SOURCE_DIR}` -- headers are included as
`engine/core/math/vec3.h`, etc. This include root is a path convention, not a statement that every
header under `engine/` is public API. Headers under `internal/` directories and concrete backend
directories such as `engine/rendering/vulkan/` and `engine/platform/sdl3/` are implementation
headers unless a module document explicitly says otherwise.

#### duct_platform (L0: Platform / SDL3)

```cmake
add_library(duct_platform STATIC
    platform.h
    sdl3/platform_sdl3.cpp
    sdl3/window_sdl3.cpp
    sdl3/cursor_sdl3.cpp
    timer.cpp timer.h
    event.cpp event.h
    input.cpp input.h
    file_manager.cpp file_manager.h
    native_dialog.cpp native_dialog.h
    window.h window_chrome.h vulkan_surface.h
    win32/window_chrome_win32.cpp win32/window_chrome_win32.h
    win32/window_chrome_sdl3_win32.cpp
    sdl3/sdl3_event_converter.h sdl3/sdl3_event_converter.cpp
    sdl3/window_sdl3_internal.h
    sdl3/vulkan_surface_sdl3.cpp
)

find_package(SDL3 CONFIG REQUIRED)
target_include_directories(duct_platform PUBLIC ${PROJECT_SOURCE_DIR})
target_compile_features(duct_platform PUBLIC cxx_std_20)
target_link_libraries(duct_platform PUBLIC duct_core)
target_link_libraries(duct_platform PRIVATE SDL3::SDL3)
if(WIN32)
    target_link_libraries(duct_platform PRIVATE dwmapi)
endif()
duct_set_target_warnings(duct_platform)
```

#### duct_rhi (L2a: Backend-Neutral RHI)

```cmake
add_library(duct_rhi STATIC
    presentation_target_registry_internal.h
    presentation_target_registry_internal.cpp
    rhi/headers...
)

target_include_directories(duct_rhi PUBLIC ${PROJECT_SOURCE_DIR})
target_compile_features(duct_rhi PUBLIC cxx_std_20)
target_link_libraries(duct_rhi PUBLIC duct_core)
target_link_libraries(duct_rhi PRIVATE duct_platform)
duct_set_target_warnings(duct_rhi)
```

`duct_rhi` owns only backend-neutral contracts: handles, bind group descriptors, shader bytecode
format, feature profile, resource states, adapter info/selection helpers, device-lost observer
types, rendering structs, command-list interface, and swapchain interface. M1-B 另加入不公开的
presentation-target identity/lifecycle registry policy；它只复用 Platform 的 typed `WindowId`，因此
`duct_platform` 是 private abstraction dependency，不暴露 native Window 或 SDL。`duct_rhi` 声明 public
factory/adapter functions 但不定义它们；不得链接 Vulkan、D3D12、SDL 或 platform backend details。

#### duct_rhi_vulkan (L2a: Vulkan RHI Backend)

```cmake
# DUCT_RHI_VULKAN_SOURCES lists root headers and private domain files explicitly.
add_library(duct_rhi_vulkan STATIC ${DUCT_RHI_VULKAN_SOURCES})
source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES ${DUCT_RHI_VULKAN_SOURCES})

find_package(Vulkan REQUIRED)
target_include_directories(duct_rhi_vulkan PUBLIC ${PROJECT_SOURCE_DIR})
target_compile_features(duct_rhi_vulkan PUBLIC cxx_std_20)
target_link_libraries(duct_rhi_vulkan PUBLIC duct_rhi duct_platform Vulkan::Vulkan)
duct_set_target_warnings(duct_rhi_vulkan)
```

Current runtime rendering is implemented by `duct_rhi_vulkan`, but public factory symbols are not
defined in this target. The Vulkan backend exposes backend-neutral named entry points:
`CreateVulkanDevice(config, adapter, window)`, `EnumerateVulkanAdapters()`, and
`VulkanAdapterSupportsPresentation(adapter, window)`.

#### duct_rhi_d3d12 (L2a: D3D12 RHI Backend, Windows-only)

```cmake
add_library(duct_rhi_d3d12 STATIC
    d3d12_agility_exports.cpp
    d3d12_adapter.h d3d12_adapter.cpp
    d3d12_debug.h d3d12_debug.cpp
    d3d12_descriptor_storage.h d3d12_descriptor_storage.cpp
    d3d12_device.h d3d12_device.cpp
    d3d12_device_lost.h d3d12_device_lost.cpp
    d3d12_factory.h d3d12_factory.cpp
    d3d12_pipeline.h d3d12_pipeline.cpp
    d3d12_resource_state.h d3d12_resource_state.cpp
    d3d12_root_signature.h d3d12_root_signature.cpp
    d3d12_shader.h d3d12_shader.cpp
    d3d12_window.h d3d12_window.cpp
)

find_package(SDL3 CONFIG REQUIRED)
find_package(D3D12MemoryAllocator CONFIG REQUIRED)
find_package(directx12-agility CONFIG REQUIRED)
target_include_directories(duct_rhi_d3d12 PUBLIC ${PROJECT_SOURCE_DIR})
target_compile_features(duct_rhi_d3d12 PUBLIC cxx_std_20)
target_link_libraries(duct_rhi_d3d12 PUBLIC duct_rhi duct_platform)
target_link_libraries(duct_rhi_d3d12 PRIVATE
    SDL3::SDL3 GPUOpen::D3D12MemoryAllocator d3d12.lib dxgi.lib dxguid.lib)
duct_set_target_warnings(duct_rhi_d3d12)
```

`duct_rhi_d3d12` is gated by `DUCT_RHI_ENABLE_D3D12`: Windows defaults to `ON`, non-Windows is
forced `OFF`, and the `d3d12/` subdirectory is not added when the option is disabled. The current
target includes Windows/DXGI/D3D12 headers only in backend-private implementation files, enumerates
DXGI adapters into backend-neutral `AdapterInfo`, validates selected adapter identity via
LUID/vendor/device id, and answers the adapter/window presentation query. It owns a backend-private
`ResourceState` mapper with separate buffer/texture entry points so invalid state/context pairs
return explicit `Result` errors, and a backend-private DXIL shader module seam that validates
`DXBC` containers and dynamically loads `dxcompiler.dll` for CBV/SRV/Sampler resource reflection
metadata plus VS input signature reflection. The descriptor path has bounded CBV/SRV/UAV and
SAMPLER shader-visible heaps, generation + free-list stale-safety, fence retirement, root signature
table planning, public bind group update/bind support, and graphics PSO creation. There is
intentionally no `dxcompiler.lib` or `dxcapi.h` compile/link dependency: missing `dxcompiler.dll` is
a runtime `Result` error on D3D12 shader module creation, not a configure-time fallback.

The backend's `d3d12_agility_exports.cpp` takes `D3D12SDKVersion` directly from the
`directx-headers` `D3D12_SDK_VERSION` macro supplied by the Agility dependency and exports the
executable-relative `D3D12SDKPath`. The static-library link interface force-retains both exports in
the final executable. `DuctRuntimeDlls.cmake` stages the matching Core and SDK Layers into that path;
updating the vcpkg baseline therefore updates headers, export version and runtime payload as one
dependency transaction.

The public D3D12 `Device` is present-capable and executes the RF-11 resource/draw slice: it
extracts the Win32 HWND from the SDL window inside backend-private code, creates the D3D12
device/graphics queue/fence, DXGI swapchain, RTV heap/backbuffers, supports `BeginFrame`,
`BeginCommandList`, batched texture/buffer/swapchain barriers, render pass begin/end, pipeline and
bind group binding, draw/DrawIndexed, push constants, `SubmitAndPresent`, resource last-use
retirement, and framebuffer resize. `rhi::d3d12::DeviceLostTracker` records D3D12/DXGI device-removed
failures once through the public observer registry and is used by command-list close/reset, frame
fence signal/wait, present, lifetime tracking and copy helper paths. Fence completion classifies the
documented device-removal sentinel before monotonic completion and bounded waits periodically query
the device-removed reason. `enableValidation` is a process-global D3D12 policy: config-aware adapter
enumeration and adapter-explicit creation both establish DRED, the debug layer and GPU-based
validation before their first native device probe; a later conflicting policy fails closed. The
device keeps a bounded `ID3D12InfoQueue` for diagnostics without forcing process breaks.
`enableDebugLabels` maps to `ID3D12Object::SetName()`. Full 03e global/frame/transient descriptor
allocator, native AS
storage/build ownership, dedicated async transfer/readback queue and Forward product D3D12 golden
parity remain follow-up work.

#### duct_rhi_dispatch (L2a: Public RHI Backend Dispatch)

```cmake
add_library(duct_rhi_dispatch STATIC
    rhi_dispatch.cpp
)

target_include_directories(duct_rhi_dispatch PUBLIC ${PROJECT_SOURCE_DIR})
target_compile_features(duct_rhi_dispatch PUBLIC cxx_std_20)
target_link_libraries(duct_rhi_dispatch PUBLIC duct_rhi duct_rhi_vulkan)
if(DUCT_RHI_ENABLE_D3D12)
    target_link_libraries(duct_rhi_dispatch PUBLIC duct_rhi_d3d12)
    target_compile_definitions(duct_rhi_dispatch PRIVATE DUCT_RHI_D3D12_ADAPTER_QUERY_ENABLED)
    target_compile_definitions(duct_rhi_dispatch PRIVATE DUCT_RHI_D3D12_PRESENT_READY)
else()
    target_compile_definitions(duct_rhi_dispatch PRIVATE DUCT_RHI_D3D12_DISABLED)
endif()
duct_set_target_warnings(duct_rhi_dispatch)
```

`duct_rhi_dispatch` is the only target that defines public `rhi::CreateDevice`,
`rhi::EnumerateAdapters`, and `rhi::AdapterSupportsPresentation`. Application/runtime GPU consumers
link this target instead of a concrete backend just to obtain the factory. D3D12 support is gated by
`DUCT_RHI_ENABLE_D3D12`: Windows defaults to `ON`, non-Windows is forced `OFF`. With the option ON,
dispatch links `duct_rhi_d3d12` and routes D3D12 adapter enumeration, presentation queries, and
present-capable resource/draw device creation to the D3D12 named factory. With the option OFF, the
dispatch D3D12 branch compiles to explicit disabled errors and never falls back to Vulkan.

#### duct_frame_graph (L2a: Frame Graph)

```cmake
add_library(duct_frame_graph STATIC
    frame_graph.h frame_graph.cpp
)

target_include_directories(duct_frame_graph PUBLIC ${PROJECT_SOURCE_DIR})
target_compile_features(duct_frame_graph PUBLIC cxx_std_20)
target_link_libraries(duct_frame_graph PUBLIC duct_core duct_rhi)
duct_set_target_warnings(duct_frame_graph)
```

#### duct_gpu_runtime (L2b: GPU Runtime)

```cmake
add_library(duct_gpu_runtime STATIC
    gpu_runtime.h
    gpu_runtime_internal.h
    gpu_runtime.cpp
    gpu_runtime_descriptor.cpp
    gpu_runtime_diagnostics.cpp
    gpu_runtime_memory.cpp
    gpu_runtime_readback.cpp
    gpu_runtime_retirement.cpp
    gpu_runtime_sampler.cpp
    gpu_runtime_upload.cpp
)

target_include_directories(duct_gpu_runtime PUBLIC ${PROJECT_SOURCE_DIR})
target_compile_features(duct_gpu_runtime PUBLIC cxx_std_20)
target_link_libraries(duct_gpu_runtime PUBLIC duct_core duct_rhi)
duct_set_target_warnings(duct_gpu_runtime)
```

#### duct_application (L12: Application Shell)

`duct_application` is defined by `engine/application/CMakeLists.txt`: a `STATIC` target whose
sources are `application.cpp`/`application.h` plus `internal/application_internal.h` and
`game_loop.h`/`game_loop.cpp`. It exposes `duct_core` publicly and keeps `duct_platform`,
`duct_rhi`, and `duct_rhi_dispatch` private, with the public include root and `cxx_std_20` set the
same way as the other module targets.

### Executable Targets

```cmake
# Standalone Runtime executable (no editor modules)
add_executable(duct_runtime main.cpp runtime_project_scene.cpp)
target_link_libraries(duct_runtime PRIVATE duct_application duct_asset_manifest_io duct_camera duct_scene)

# Editor executable (links the editor application layer; engine libs arrive transitively)
add_executable(duct_editor main.cpp)
target_link_libraries(duct_editor PRIVATE duct_editor_app)
```

**Difference between runtime and editor:**
- `duct_runtime` links `duct_application` for the player and the dev manifest reader for explicit
  project launches. It does not link Editor, the asset database, or the importer. The dev manifest
  route is not a shipping pack implementation.
- `duct_editor` links only `duct_editor_app` (L12). `editor-app/CMakeLists.txt`
  intentionally keeps `duct_core`, `duct_platform`, and `duct_rhi` out of the executable link line;
  they are reachable transitively and the absence enforces the layer boundary. Editor-specific
  dependencies live in `duct_editor_app`.

A **headless** variant (`duct_headless`) is planned for dedicated server, CI testing, and asset cooking scenarios. It will exclude all rendering and windowing dependencies:

```
duct_headless (planned) → duct_core + duct_platform (event loop only, no window)
                         defines DUCT_HEADLESS
```

### Build Configurations and Compile Defines

| CMake Build Type | C++ Macro | Optimization | Assertions | Purpose |
|------------------|-----------|-------------|------------|---------|
| `Debug` | `DUCT_DEBUG` | -O0 | Enabled | Development, ASan, Tracy |
| `RelWithDebInfo` | `DUCT_DEVELOPMENT` | -O2 | Enabled | Profiling, QA testing, editor dev builds |
| `Release` | `DUCT_RELEASE` | -O3 | Compiled out | Final shipping binary |

**Conditional compilation macros:**

| Macro | Defined When | Meaning |
|-------|-------------|---------|
| `DUCT_DEBUG` | `CMAKE_BUILD_TYPE=Debug` | Debug build (verbose logging, leak detection, full asserts) |
| `DUCT_DEVELOPMENT` | `CMAKE_BUILD_TYPE=RelWithDebInfo` | Development build (editor + profiler + hot reload) |
| `DUCT_RELEASE` | `CMAKE_BUILD_TYPE=Release` | Release build (max optimization, no debug features) |
| `DUCT_PLATFORM_WINDOWS` | `WIN32` is true | Windows platform code paths |
| `DUCT_PLATFORM_LINUX` | `UNIX AND NOT APPLE` | Linux platform code paths |
| `DUCT_ENABLE_PROFILING` | `DUCT_ENABLE_PROFILING=ON` | Tracy profiler instrumentation enabled |

---

## CMake Preset System

Most presets use the **Ninja** generator for fast, parallel builds. `debug-msvc-vcpkg-ninja` is the
canonical Windows MSVC path, and `debug-msvc-vcpkg-ninja-gpu` is the canonical strict GPU path.
`release-msvc-vcpkg-ninja` owns the fixed-runner performance gate. NMake presets have been removed.
Presets are defined in `CMakePresets.json` (version 3).

### Configure Presets

```
┌─────────────────────┐
│  debug              │  base preset: Debug, Ninja, build/debug
│  release            │  base preset: Release, Ninja, build/release
└─────────┬───────────┘
          │ inherits
    ┌─────┴──────────────┐
    │  debug-vcpkg-env   │  external vcpkg via VCPKG_ROOT env var
    │  debug-msvc-vcpkg-ninja │ canonical MSVC + Ninja path (build/debug-msvc-ninja)
    │  release-msvc-vcpkg-ninja │ canonical Release benchmark path
    │  debug-clangcl-vcpkg │ clang-cl + lld-link + llvm-rc (build/debug-clangcl)
    │  clangd            │  Debug + local vcpkg, for IDE IntelliSense (build/clangd)
    │  linux-gcc-vcpkg-env │ Linux GCC + external VCPKG_ROOT (build/linux-gcc)
    │  linux-clang-vcpkg-env │ Linux Clang + external VCPKG_ROOT (build/linux-clang)
    └────────────────────┘
          │ inherits
    ┌─────┴──────────────┐
    │  debug-msvc-vcpkg-ninja-gpu │ canonical MSVC + Ninja GPU path
    │  debug-clangcl-vcpkg-gpu │ inherits debug-clangcl-vcpkg + DUCT_ENABLE_GPU_TESTS=ON
    └────────────────────┘
```

### Build Presets

| Preset Name | Configure Preset | Configuration |
|-------------|-----------------|---------------|
| `debug` | `debug` | Debug |
| `release` | `release` | Release |
| `debug-vcpkg-env` | `debug-vcpkg-env` | Debug |
| `debug-msvc-vcpkg-ninja` | `debug-msvc-vcpkg-ninja` | Debug |
| `release-msvc-vcpkg-ninja` | `release-msvc-vcpkg-ninja` | Release |
| `debug-msvc-vcpkg-ninja-gpu` | `debug-msvc-vcpkg-ninja-gpu` | Debug |
| `debug-clangcl-vcpkg` | `debug-clangcl-vcpkg` | Debug |
| `linux-gcc-vcpkg-env` | `linux-gcc-vcpkg-env` | Debug |
| `linux-clang-vcpkg-env` | `linux-clang-vcpkg-env` | Debug |
| `debug-clangcl-vcpkg-gpu` | `debug-clangcl-vcpkg-gpu` | Debug |

### Test Presets

| Preset Name | Configure Preset | Notes |
|-------------|-----------------|-------|
| `debug` | `debug` | All unit + benchmark tests, `--output-on-failure` |
| `debug-clangcl` | `debug-clangcl-vcpkg` | All unit + benchmark tests with clang-cl, `--output-on-failure` |
| `debug-msvc-ninja-no-benchmark` | `debug-msvc-vcpkg-ninja` | Canonical Windows tests excluding benchmarks, `--output-on-failure` |
| `linux-gcc` | `linux-gcc-vcpkg-env` | Linux GCC portability tests, `--output-on-failure` |
| `linux-clang` | `linux-clang-vcpkg-env` | Linux Clang portability tests, `--output-on-failure` |
| `debug-gpu` | `debug-msvc-vcpkg-ninja-gpu` | Canonical MSVC+Ninja GPU tests (label filter: `gpu`), `--output-on-failure` |
| `debug-clangcl-gpu` | `debug-clangcl-vcpkg-gpu` | GPU tests only with clang-cl, `--output-on-failure` |

### Daily Usage

```powershell
# First-time dependency setup on a fresh Windows machine
.\tools\print_env_report.ps1
.\tools\bootstrap_vcpkg.ps1 -Triplet x64-windows -AllowClone

# Daily dependency check after extern/vcpkg is already valid
.\tools\bootstrap_vcpkg.ps1 -Triplet x64-windows

# Canonical Windows local verification: MSVC cl + Ninja.
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-msvc-vcpkg-ninja
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-msvc-ninja-no-benchmark --output-on-failure

# Alternative: external vcpkg via VCPKG_ROOT
cmake --preset debug-vcpkg-env
cmake --build --preset debug-vcpkg-env

# Optional: clang-cl frontend + lld-link on Windows (still needs MSVC STL/Windows SDK)
# Root CMake and tools/with_msvc_env.ps1 auto-detect common LLVM x64 install paths.
# Set DUCT_LLVM_BIN for custom LLVM bin directories.
cmake --preset debug-clangcl-vcpkg
cmake --build --preset debug-clangcl-vcpkg
ctest --preset debug-clangcl --output-on-failure

# Optional: Linux portability verification from Windows through WSL.
# Requires a WSL distro plus Linux cmake/ninja/gcc/clang/python3, Vulkan/SDL host dev packages, and VCPKG_ROOT.
.\tools\run_wsl_linux_verification.ps1 -Compiler both

# Run all unit + benchmark tests
ctest --preset debug --output-on-failure

# Run GPU integration tests (requires D3D12/Vulkan-capable backend + display)
cmake --preset debug-msvc-vcpkg-ninja-gpu
cmake --build --preset debug-msvc-vcpkg-ninja-gpu
ctest --preset debug-gpu

# IDE intellisense (build/clangd with compile_commands.json)
cmake --preset clangd
```

### Watchdog for Local Long-Running Commands

Windows local builds can fail in ways that leave `cmake`, `ninja`, `cl`, or `ctest` silent for
minutes. `debug-msvc-vcpkg-ninja` is the canonical Windows path; use the watchdog to distinguish a
real stall from a long compile. NMake presets have been removed and must not be reconstructed.

Historical localized MSVC `/showIncludes` depfile failures motivated explicit object dependencies
for layout-sensitive Platform public headers through `DuctHeaderDependencies.cmake`; this prevents
stale-object ABI mismatches when `engine/platform/event.h` or related Platform headers change.

Use `tools/run_with_watchdog.ps1` for agent-driven verification and for any local command where
silence should be treated as a hang. The wrapper emits heartbeat output, writes stdout/stderr logs
under `build/watchdog-logs/`, and stops the process tree when the command exceeds either the total
timeout or the no-output timeout.

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-msvc-vcpkg-ninja
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-msvc-ninja-no-benchmark --output-on-failure

# Prefer targeted verification while iterating.
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target duct_test_mesh_import_core
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-msvc-ninja-no-benchmark --output-on-failure -R duct_test_mesh_import_core
```

Default limits are `TimeoutSeconds=900`, `IdleTimeoutSeconds=90`, and `HeartbeatSeconds=15`.
Increase `IdleTimeoutSeconds` only for known-slow single commands; do not leave silent builds
running indefinitely.

---

## Third-Party Dependency Management

### Scheme: vcpkg (Manifest Mode)

Dependencies are declared declaratively in `vcpkg.json` at the project root. Windows local
development uses `tools/bootstrap_vcpkg.ps1` to prepare a script-managed `extern/vcpkg/` checkout
pinned by `cmake/vcpkg-version.txt`, then installs manifest dependencies into
`build/debug/vcpkg_installed/`. External `VCPKG_ROOT` remains available through the
`debug-vcpkg-env` preset for CI or explicitly managed environments.

### Actual vcpkg.json

```json
{
  "name": "duct-engine",
  "version": "0.1.0",
  "dependencies": [
    {
      "name": "sdl3",
      "default-features": false,
      "features": ["vulkan"],
      "platform": "windows"
    },
    {
      "name": "sdl3",
      "default-features": false,
      "features": ["vulkan", "x11", "wayland"],
      "platform": "linux"
    },
    "vulkan-headers",
    "vulkan-memory-allocator",
    {
      "name": "d3d12-memory-allocator",
      "platform": "windows"
    },
    {
      "name": "directx12-agility",
      "platform": "windows"
    },
    "fmt",
    "gtest",
    "tracy",
    "zstd",
    "entt",
    "enkits",
    {
      "name": "imgui",
      "default-features": false,
      "features": ["freetype", "docking-experimental", "wchar32"]
    },
    "assimp",
    "stb",
    "nlohmann-json"
  ]
}
```

**Dependency responsibilities:**

| Package | Version Strategy | Used By | Notes |
|---------|-----------------|---------|-------|
| `sdl3` + `[vulkan]` (Windows), `[vulkan,x11,wayland]` (Linux) | vcpkg baseline | `duct_platform`, `duct_rhi_vulkan` | Default features are disabled so Linux static SDL does not pull unused IME backends; Vulkan feature flag required for `SDL_Window` with `VkSurfaceKHR` |
| `vulkan-headers` | vcpkg baseline | `duct_rhi_vulkan` | Header-only; Vulkan 1.3 required |
| `vulkan-memory-allocator` | vcpkg baseline | planned / backend-private future | Header-only GPU memory allocation library; current Vulkan allocator remains raw allocation v0 |
| `d3d12-memory-allocator` | vcpkg baseline, Windows-only | `duct_rhi_d3d12` | Backend-private committed/backing/placed allocation owner |
| `directx12-agility` | vcpkg baseline, Windows-only | `duct_rhi_d3d12`, runtime staging | Version-matched app-local D3D12 Core + SDK Layers; final executables export the package header's SDK version and executable-relative path |
| `fmt` | vcpkg baseline | `duct_core` | Compile-time format strings, used by logging + type system |
| `gtest` | vcpkg baseline | New and migrated test targets | GoogleTest framework, registered through `duct_add_gtest()` and CTest |
| `tracy` | vcpkg baseline | `duct_core` (optional) | Profiler client; off by default (`DUCT_ENABLE_PROFILING`) |
| `zstd` | vcpkg baseline | `duct_core` | Compression for VFS and save system |
| `entt` | vcpkg baseline | `duct_ecs` | Header-only ECS library |
| `enkits` | vcpkg baseline | `duct_jobs` | Job-system implementation dependency |
| `imgui` + `[freetype,docking-experimental,wchar32]` | vcpkg baseline | `duct_imgui_backend`, editor UI | Custom RHI/platform integration; wchar32 is part of the text ABI |
| `assimp` | pinned local vcpkg source + manifest install | `duct_asset_importer_core` | Offline `.gltf/.glb` mesh/material import |
| `stb` | pinned local vcpkg source + manifest install | `duct_asset_importer_core` | Importer-only image decode for texture sidecars |
| `nlohmann-json` | pinned local vcpkg source + manifest install | `duct_asset_database`, `duct_asset_manifest_io` | Tooling JSON serialization |

**Advantages of manifest-mode vcpkg:**
- Declarative dependency list with repo-pinned vcpkg source
- Cross-platform (Windows + Linux)
- Native CMake integration (toolchain file)
- Local checkout/install tree = no system-wide install required
- CI-friendly (single command reproducibility)

### Current Dependencies (Active in vcpkg.json)

| Library | Purpose | vcpkg features |
|---------|---------|---------------|
| `imgui` | Editor UI (Dear ImGui, docking layout) | `freetype`, `docking-experimental` |

Note: `sdl3-binding` and `vulkan-binding` ImGui features are intentionally **not** enabled. The engine provides its own RHI-level integration.

### Planned Dependencies (Phased Introduction)

| Library | Purpose | Phase |
|---------|---------|-------|
| `lua` + `sol2` | Scripting runtime | Phase 3+ |
| `joltphysics` | Physics simulation | Phase 4+ |
| `miniaudio` | Audio playback | Phase 5+ |
| `cgltf` | glTF model loading | Phase 5+ |
| `toml11` | TOML config parsing | Phase 5+ (if self-written TOML parser is insufficient) |
| `DirectXShaderCompiler` | HLSL to SPIR-V/DXIL compilation; `tools/compile_dxil_fixture.ps1` uses PATH `dxc` to reproduce D3D12 test fixtures, while runtime reflection dynamically loads `dxcompiler.dll` when D3D12 shader modules are created | Shader tooling / D3D12 backend |
| `meshoptimizer` | Mesh optimization (LOD, quantization) | Asset cooking |
| `RecastDetour` | NavMesh generation and pathfinding | AI/Navigation |

---

## Compiler Warnings and Static Analysis

### Compiler Warnings

Defined in `cmake/CompilerWarnings.cmake` as a reusable CMake function:

```cmake
function(duct_set_target_warnings target_name)
    if(MSVC)
        target_compile_options(${target_name} PRIVATE /W4)
        if(DUCT_WARNINGS_AS_ERRORS)
            target_compile_options(${target_name} PRIVATE /WX)
        endif()
    else()
        target_compile_options(${target_name} PRIVATE -Wall -Wextra -Wpedantic)
        if(DUCT_WARNINGS_AS_ERRORS)
            target_compile_options(${target_name} PRIVATE -Werror)
        endif()
    endif()
endfunction()
```

Every engine and test target calls `duct_set_target_warnings(target_name)`. The `DUCT_WARNINGS_AS_ERRORS` option (default ON) promotes all warnings to errors, enforced in both local dev and CI.

### clang-tidy

The `.clang-tidy` configuration at the project root enables the following checks:

```yaml
Checks: >
  clang-analyzer-*,
  bugprone-*,
  -performance-enum-size,
  performance-*,
  modernize-*
WarningsAsErrors: ''
HeaderFilterRegex: 'engine/.*'
```

**Check categories:**
- `clang-analyzer-*` -- all Clang Static Analyzer checks (null dereference, use-after-free, memory leaks)
- `bugprone-*` -- bug-prone patterns (incorrect rounding, swapped arguments, macro misuse)
- `performance-*` (except `performance-enum-size`) -- performance anti-patterns (unnecessary copies, pass-by-value for large objects)
- `modernize-*` -- modern C++ recommendations (use nullptr, override, range-based for)

**Scope:** `HeaderFilterRegex: 'engine/.*'` limits checks to engine source headers, excluding third-party code from `extern/`.

Run clang-tidy manually (not integrated into the build, to avoid slowing compilation):

```bash
# Run on all engine sources
clang-tidy -p build/clangd engine/core/math/vec3.cpp

# Run on a specific module
find engine/core -name '*.cpp' | xargs clang-tidy -p build/clangd
```

### clang-format

The `.clang-format` configuration enforces consistent formatting:

```yaml
BasedOnStyle: LLVM
IndentWidth: 4
ColumnLimit: 100
AllowShortFunctionsOnASingleLine: Inline
BreakBeforeBraces: Attach
PointerAlignment: Left
```

Key deviations from pure LLVM style:
- 4-space indent (LLVM default is 2)
- 100-column limit (LLVM default is 80)
- Left-aligned pointers (`int* p` not `int *p`)

The formatter version is pinned in `tools/clang-format-version.txt`. Hosted CI
installs that PyPI `clang-format` wheel and fails if `clang-format --version` does not
match the pin. Do not use apt or a `PATH` LLVM package; those rewrite trailing-return `auto`
and other constructs differently and will fight the pin.

```bash
python -m pip install "clang-format==$(tr -d '[:space:]' < tools/clang-format-version.txt)"
python tools/check_clang_format.py --root . --version-only
python tools/check_clang_format.py --root . --files path/to/changed.cpp
python tools/check_clang_format.py --root .
```

Whole-tree dry-run is the local check command. It is not fail-closed in hosted CI yet: the
tree still has files that 22.1.4 would rewrite. Format only the files in the current change
until a dedicated normalization pass lands.

---

## Test Infrastructure

### Test Framework

New and migrated tests use **GoogleTest** through the vcpkg `gtest` package. Tests are still
registered with CTest so local and CI workflows keep using CTest presets and labels. Some legacy
tests still use hand-written `main()`/`assert()` style during migration; do not use that style for
new tests.

Test enablement goes through `GoogleTestAddTests` with `DISCOVERY_MODE PRE_TEST` and
`DISCOVERY_TIMEOUT`; that discovery path requires CMake >= 4.2. The configure-time floor stays
`cmake_minimum_required(VERSION 3.21)`, so CMake 3.21-4.1 does not guarantee the test-enablement
path.

### Test Organization

```
tests/
├── unit/                    ← Fast, no I/O, no GPU, no window
│   ├── core/                ← Tests for duct_core (Result<T>, assert, log, allocators, VFS, type registry, profiler, engine config)
│   ├── math/                ← Tests for math types (Vec2/3/4, Mat3/4, Quat, geometry, SIMD, swizzle, curves, noise, random, picking, culling, BVH, etc.)
│   ├── platform/            ← Tests for duct_platform (timer, platform types, event queue, input snapshot)
│   └── rendering/           ← Unit tests for duct_rhi / duct_frame_graph / duct_gpu_runtime (types, resource descriptors, frame graph logic)
├── integration/
│   └── rendering/           ← GPU integration tests (D3D12/Vulkan clear, triangle via frame graph)
└── benchmark/
    └── math/                ← Micro-benchmarks (Mat4, Vec3, SIMD, culling, BVH, noise)
```

### Test Labeling System

Each GoogleTest executable is declared with one or more labels through the `LABELS` argument of
`duct_add_gtest()`. The helper forwards those labels to `gtest_discover_tests()` so the discovered
GoogleTest cases stay visible to CTest label filters:

| Label | Meaning | Example Tests |
|-------|---------|--------------|
| `unit` | Fast deterministic test, no external resources | All tests under `tests/unit/` |
| `integration` | Requires GPU + display | `duct_test_d3d12_clear`, `duct_test_vulkan_clear`, `duct_test_triangle_frame_graph` |
| `benchmark` | Performance micro-benchmark | `duct_bench_mat4`, `duct_bench_vec3` |
| `vulkan` | Vulkan-dependent | Integration rendering tests |
| `d3d12` | D3D12-dependent | `duct_test_d3d12_clear` |
| `gpu` | Requires a GPU-capable backend or equivalent adapter plus display | All integration tests |
| `window` | Requires a display/window | All integration tests |

Label-based filtering:

```bash
# Run only unit tests
ctest --test-dir build/debug -L unit --output-on-failure

# Run only benchmarks
ctest --test-dir build/debug -L benchmark --output-on-failure

# Run GPU tests (requires DUCT_ENABLE_GPU_TESTS=ON)
ctest --test-dir build/debug -L gpu --output-on-failure
```

### Test Topology Reporting

`tools/build_test/report_test_topology.py` is the build-system-side inventory tool for
CTest/GoogleTest target shape. It reports the current unit/integration/benchmark distribution and
lists module-level unit directories that are candidates for bundling:

```powershell
python tools\build_test\report_test_topology.py --root . --min-bundle-targets 4
```

Bundling is a measured optimization, not the default rule for every test. Unit tests may be grouped
by module when profile data shows link/post-build overhead dominates and when GoogleTest case names,
CTest labels, and failure diagnostics remain intact. GPU/window/integration/benchmark targets remain
independent by default.

### GPU Test Gating

GPU/integration tests are **disabled by default** by passing CTest properties through
`duct_add_gtest()`:

```cmake
duct_add_gtest(duct_test_vulkan_clear
    SOURCES test_vulkan_clear.cpp
    LIBS
        duct_core
        duct_platform
        duct_rhi
        duct_rhi_dispatch
    LABELS "integration;vulkan;gpu;window"
    PROPERTIES
        DISABLED $<NOT:$<BOOL:${DUCT_ENABLE_GPU_TESTS}>>
)
```

This ensures CI without a GPU can still run all unit tests. Enable GPU tests only when you have a
D3D12/Vulkan-capable GPU or WARP-equivalent path and a display available:

```bash
cmake --preset debug-msvc-vcpkg-ninja-gpu
cmake --build --preset debug-msvc-vcpkg-ninja-gpu
ctest --preset debug-gpu
```

### Test Executable Conventions

- Default: one executable per test file. Module-level unit bundles are allowed when profile data
  shows link/post-build overhead dominates and GoogleTest suite/case names, CTest labels, and
  failure diagnostics stay intact (`duct_test_math` is the current math example).
- Each executable links **only** the engine libraries it needs (not all of them).
- New single-file GoogleTest pattern:
  ```cmake
  duct_add_gtest(duct_test_some_feature
      SOURCES test_some_feature.cpp
      LIBS duct_core
      LABELS "unit;core"
  )
  ```
- A bundle passes all module sources in one `SOURCES` list. GPU/window/Vulkan, integration,
  benchmark, death-test, concurrency, and environment-mutating tests stay in their own executables.

---

## How to Add a New Engine Module

Use this step-by-step guide to add a new module (e.g., `duct_physics` at L6). The pattern is derived from the existing modules.

### Step 1: Confirm Layer and Dependencies

Identify the module's layer and what it depends on:

| Module | Layer | Depends On |
|--------|-------|-----------|
| Example: `physics` | L6 | `duct_core`, `duct_platform` (for timing), JoltPhysics |

### Step 2: Create Directory and Source Files

```
engine/physics/
├── physics.h              ← Public interface header
├── physics.cpp            ← Implementation
├── physics_world.h        ← Sub-component header
├── physics_world.cpp      ← Sub-component implementation
└── CMakeLists.txt         ← Module CMake
```

### Step 3: Write the CMakeLists.txt

Follow the pattern established by existing modules:

```cmake
# engine/physics/CMakeLists.txt
add_library(duct_physics STATIC
    physics.h
    physics.cpp
    physics_world.h
    physics_world.cpp
)

# Find vcpkg-provided packages
find_package(JoltPhysics CONFIG REQUIRED)

# Public include root is always the project root
target_include_directories(duct_physics PUBLIC
    ${PROJECT_SOURCE_DIR}
)

target_compile_features(duct_physics PUBLIC cxx_std_20)

# Dependencies: expose only what public headers require; keep implementation-only deps PRIVATE.
target_link_libraries(duct_physics PUBLIC
    duct_core
)
target_link_libraries(duct_physics PRIVATE
    duct_platform
    JoltPhysics::JoltPhysics
)

# Always apply compiler warnings
duct_set_target_warnings(duct_physics)

# Optional: IDE folder grouping
source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES
    physics.h
    physics.cpp
    physics_world.h
    physics_world.cpp
)
```

**Rules for module CMakeLists.txt:**
1. **Include root** is always `${PROJECT_SOURCE_DIR}` -- never relative or `${CMAKE_CURRENT_SOURCE_DIR}`.
2. **`target_include_directories` remains PUBLIC** for the project-root include convention, but this
   does not make `internal/` or backend headers public API.
3. **`target_link_libraries` scope follows public header exposure**: dependencies required by public
   headers are `PUBLIC`; implementation-only engine modules and third-party libraries are `PRIVATE`.
4. **Always call `duct_set_target_warnings()`** on the target.
5. **Use `cxx_std_20`** via `target_compile_features` for toolchain-agnostic C++20 enforcement.
6. **Use `source_group(TREE ...)`** for clean IDE folder display (maps source files to their directory tree).

### Step 4: Register in the Engine CMakeLists.txt

Add the subdirectory to `engine/CMakeLists.txt`:

```cmake
# engine/CMakeLists.txt
add_subdirectory(core)
add_subdirectory(platform)
add_subdirectory(rendering)
add_subdirectory(application)
add_subdirectory(physics)       # <-- added
```

### Step 5: Add Tests

Create test directory and add to `tests/unit/CMakeLists.txt` or `tests/integration/CMakeLists.txt`:

```
tests/unit/physics/
├── CMakeLists.txt
├── test_physics_world.cpp
└── test_physics_collision.cpp
```

```cmake
# tests/unit/physics/CMakeLists.txt
duct_add_gtest(duct_test_physics_world
    SOURCES test_physics_world.cpp
    LIBS
        duct_core
        duct_physics
    LABELS "unit;physics"
)
```

Register the test subdirectory in `tests/unit/CMakeLists.txt`:

```cmake
# tests/unit/CMakeLists.txt
add_subdirectory(core)
add_subdirectory(math)
add_subdirectory(platform)
add_subdirectory(rendering)
add_subdirectory(physics)       # <-- added
```

### Step 6: Add to vcpkg.json (if new external dependency)

If the module requires a new vcpkg package that is not yet in `vcpkg.json`, add it:

```json
{
  "dependencies": [
    ...
    "joltphysics"    // <-- added
  ]
}
```

Then re-run CMake configure to let vcpkg fetch and build the new dependency.

### Step 7: Update Application Linkage (if applicable)

If the new module should be available in the runtime or editor executable, add it to the appropriate target:

```cmake
# For runtime (via application shell):
# engine/application/CMakeLists.txt
target_link_libraries(duct_application PUBLIC
    duct_core
)
target_link_libraries(duct_application PRIVATE
    duct_platform
    duct_rhi
    duct_physics       # <-- added
)

# For editor (direct linkage):
# editor-app/CMakeLists.txt -- editor links engine libs explicitly
```

---

## CI Build Matrix

### Platforms and Compilers

| OS | Compiler | Build Config | vcpkg Mode | Tests |
|----|----------|-------------|-----------|-------|
| Ubuntu latest | GCC | Debug | `VCPKG_ROOT` env, `x64-linux` | Unit + non-GPU/window/Vulkan integration |
| Ubuntu latest | Clang | Debug | `VCPKG_ROOT` env, `x64-linux` | Unit + non-GPU/window/Vulkan integration |

### What CI Does

Preflight installs `clang-format` from `tools/clang-format-version.txt` and runs
`python tools/check_clang_format.py --root . --version-only` before any compiler job.

For each matrix entry:
1. Install Linux host packages for Ninja, GCC/Clang, Vulkan loader development files, SDL window headers, Wayland/X11 headers, `glslangValidator`, and SPIR-V tools.
2. Configure with the compiler-specific Linux preset (`linux-gcc-vcpkg-env` or `linux-clang-vcpkg-env`) and `DUCT_REQUIRE_SHADER_VALIDATION_TOOLS=ON`.
3. Build with the matching build preset.
4. Run `tools/check_include_boundaries.py --root .`.
5. Run unit tests, including `duct_validate_shaders`, plus non-GPU/window integration tests with the matching Linux test preset.

### Why No GPU Tests in CI

GPU tests require a GPU-capable backend or equivalent adapter plus a window system/display server.
CI runners are headless. GPU tests run on demand on developer machines with
`--preset debug-msvc-vcpkg-ninja-gpu`.

---

## Engine vs. Game Project Boundary

| Layer | Content | Maintained By |
|-------|---------|--------------|
| Engine core (L0-L3) | Platform, core, rendering RHI/GPU Runtime, ECS, serialization | Engine development |
| Engine features (L4-L12) | Resources, scene rendering, scene, physics, animation, audio, UI, scripting, editor | Engine development |
| Game-specific Systems | Custom ECS Systems | Game development |
| Game-specific Components | Custom data structures | Game development |
| Game assets | Textures, models, scenes | Artists / Designers |

**Engine exposes to games:**
- Public headers (`engine/<module>/` include directory)
- Static libraries (e.g., `duct_core`, `duct_platform`, etc.)
- CMake integration (`find_package` or `add_subdirectory`)

---

## Code Conventions

### Naming Conventions

| Category | Rule | Example |
|----------|------|---------|
| Namespace | `duct::<module>` (lowercase) | `duct::core`, `duct::math`, `duct::log` |
| Classes / Structs | PascalCase | `World`, `TransformComponent`, `LinearAllocator` |
| Functions / Methods | PascalCase | `CreateEntity()`, `GetComponent()`, `Allocate()` |
| Private/Protected State | camelCase with trailing `_` | `entityId_`, `poolSize_`, `allocatedBytes_` |
| Public Data Fields | camelCase without trailing `_` | `debugName`, `maxFramesInFlight`, `clearColor` |
| Constants | kPascalCase | `kMaxEntities`, `kDefaultPoolSize` |
| Macros | ALL_CAPS | `DUCT_REFLECT_BEGIN`, `DUCT_ASSERT` |
| File Names | snake_case | `transform_component.h`, `pool_allocator.cpp` |

### Header File Organization

```
engine/core/math/
├── vec3.h              ← Public header (declarations + template definitions)
├── vec3.cpp            ← Implementation (non-template functions only)
└── std140_layout.h     ← Standalone utility header

Each public header MUST be self-contained (no implicit includes).
```

**Self-contained header rule:**
- A header `foo.h` must compile successfully when included as the **first** include in a `.cpp` file.
- No consumer should need to include `bar.h` before including `foo.h`.
- Violations will be caught by CI (one `.cpp` per engine header, single-include pattern).

---

## Design Decisions

| Decision | Rationale |
|----------|-----------|
| CMake + vcpkg manifest | Industry standard, Windows/Linux consistent, CI-friendly, declarative deps |
| C++20 | Modern features (span, concepts, format), compiler support is mature |
| Engine as static libs (per-module) | LTO optimization, no DLL boundary overhead, dead code elimination, incremental linking |
| Modular static targets (not one monolith) | Fast incremental builds, explicit dependencies, test isolation |
| Separate engine and game repositories | Engine versioned independently, games do not pollute engine code |
| Flat directory structure (no deep nesting) | Fast file location, IDE-friendly |
| Ninja generator for all canonical Windows CPU/GPU/benchmark gates | `debug-msvc-vcpkg-ninja`, `debug-msvc-vcpkg-ninja-gpu`, and `release-msvc-vcpkg-ninja` are the standard parallel paths; no NMake preset remains |
| Explicit Platform header object dependencies under CMake | Historical localized MSVC `/showIncludes` output could leave depfiles incomplete; Platform ABI headers are explicit object prerequisites for Platform consumers to avoid stale object ABI mismatches |
| Configure-time try-compile uses static libraries | Avoids silent MSVC executable-link probes during CMake compiler detection; real executable links are still verified by normal build targets |
| MSVC Debug info uses embedded `/Z7` under Ninja | Avoids `mspdbsrv.exe` hangs in local Debug/RelWithDebInfo builds while preserving debuggable symbols; older CMake versions get an explicit `/Z7` fallback |
| C++20 module scanning disabled | The project uses C++20 language features but not C++20 modules; disabling scanner avoids unnecessary MSVC/Ninja dependency-scan steps and silent local build stalls |
| Shared PCH requires at least `DUCT_PCH_MIN_TU` compiled TUs | Building a target-local PCH has fixed serial cost; measured tiny targets lose time when they wait on a barely amortized PCH, so `DuctPrecompiledHeaders.cmake` only applies the shared PCH to targets with enough `.cpp` / `.cc` / `.cxx` files |
| Local vcpkg submodule (default) | Zero host setup required; clangd/IDE Just Works |
| One executable per test file, module bundles when measured | Fast parallel test execution and minimal re-link on test change; unit bundles reduce exe/link/post-build growth without hiding cases, while GPU/integration/benchmark isolation is preserved |
| GPU tests gated behind CMake option | CI can run without GPU; developers opt in when hardware is available |
| Public RHI factory lives in dispatch target | `duct_rhi` stays backend-neutral and concrete backends expose named factories; `duct_rhi_dispatch` aggregates public `CreateDevice` / adapter functions so static linking can include multiple backends without duplicate symbols or static-init registries |
| D3D12 backend uses an option-gated subdirectory | `DUCT_RHI_ENABLE_D3D12` defaults ON on Windows and is forced OFF elsewhere; this is the rendering-backend exception to unconditional module subdirectories so non-Windows and pure-Vulkan builds do not see a half-available Windows SDK target |

---

## Current Build Status

**Completed targets:**
- `duct_core` -- L1 foundation (math, error, log, memory, config, profiler, VFS, type registry)
- `duct_platform` -- L0 platform layer (SDL3 window, input, events, timing)
- `duct_rhi` -- L2a backend-neutral RHI contract (handles, descriptors, feature profile, adapter seam, device-lost seam)
- `duct_rhi_vulkan` -- L2a Vulkan backend (device, swapchain, pipeline, command list, shader, etc.)
- `duct_rhi_d3d12` -- L2a Windows D3D12 backend RF-11 slice (DXGI adapter enumeration/presentation query, ResourceState mapper, DXIL reflection, D3D12MA resources, descriptor/root-signature/PSO creation, command-list barrier/bind/draw/submit path, device-lost/debug helper)
- `duct_rhi_dispatch` -- L2a public RHI factory/adapter dispatch
- `duct_frame_graph` -- L2a frame graph (resource handles, passes, barriers)
- `duct_gpu_runtime` -- L2b GPU Runtime (lifecycle, descriptor, upload/readback ticket, retirement, diagnostics)
- `duct_ecs` -- L3 ECS core (EnTT-backed World, System, ECB, component traits)
- `duct_serialization` -- L3 reflection and binary/schema serialization
- `duct_scene` -- L5 Scene v0 (Transform hierarchy, SceneWorld, Serializer)
- `duct_application` -- L12 application shell + game loop
- `duct_runtime` -- Runtime executable
- `duct_editor` -- Editor executable

**Test status:** GoogleTest cases are registered through CTest in the canonical
`debug-msvc-ninja-no-benchmark` configuration. GPU/window integration tests are disabled unless the
dedicated GPU presets are used; obtain fresh counts with `ctest -N` instead of hardcoding them here.

**Next implementation targets (Phase 2+):**
- `duct_resource` -- L4 resource management
- `duct_scene_renderer` -- L5 ECS-driven scene renderer
- `duct_postprocess` -- L4 post-processing

---

## 被依赖

- All modules (build infrastructure)
