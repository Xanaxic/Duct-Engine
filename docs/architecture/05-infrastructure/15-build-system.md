# Build System & Project Organization

## 职责

定义引擎和项目的目录结构、构建系统、第三方依赖管理，以及引擎/游戏项目的边界划分。**这是 Phase 0 实际开工前必须确定的部分。**

## 依赖

- 无（工具链层面）

---

## 目录结构

```
Duct Engine/
├── engine/                        ← 引擎源码
│   ├── core/                      ← L1: Core Foundation
│   │   ├── math/
│   │   ├── memory/
│   │   ├── threading/
│   │   ├── io/
│   │   ├── log/
│   │   └── profiler/
│   ├── platform/                  ← L0: Platform (SDL3)
│   ├── rendering/                 ← L2a/L2b/L4: Rendering (Vulkan)
│   │   ├── rhi/                   ← L2a: RHI (duct_rhi)
│   │   ├── gpu_bridge/            ← L2b: GPU Resource Bridge (duct_gpu_bridge)
│   │   ├── frame_graph/           ← L2a: Frame Graph
│   │   ├── pbr/                   ← L4: PBR (duct_scene_renderer)
│   │   ├── lighting/              ← L4: Lighting (duct_scene_renderer)
│   │   ├── shader/                ← L2a: Shader System
│   │   └── post_process/          ← L4: Post-Processing (duct_postprocess)
│   ├── ecs/                       ← L3: ECS Core
│   ├── scene/                     ← L5: Scene & World
│   ├── resource/                  ← L4: Resource Management
│   ├── physics/                   ← L6: Physics (Jolt)
│   ├── animation/                 ← L6: Animation
│   ├── audio/                     ← L7: Audio
│   ├── ui/                        ← L9: Runtime UI
│   ├── scripting/                 ← L8: Scripting (Lua)
│   ├── editor/                    ← L11: Editor Core
│   ├── serialization/             ← L3: Reflection & Serialization
│   ├── camera/                    ← L6: Camera
│   ├── ai/                        ← L7: AI/Navigation
│   ├── terrain/                   ← L7: Terrain
│   ├── ocean/                     ← L7: Ocean
│   ├── pcg/                       ← L7: Procedural Generation
│   ├── blueprint/                 ← L10: Blueprint
│   ├── sequencer/                 ← L11: Sequencer
│   ├── network/                   ← L9: Networking
│   ├── vfx/                       ← L5: VFX/Particles (duct_vfx)
│   ├── save/                      ← L6: Save System
│   ├── localization/              ← L7: Localization
│   └── application/               ← L12: Application
│
├── editor-app/                    ← 编辑器可执行文件
│   └── main.cpp
│
├── runtime-app/                   ← 纯运行时可执行文件（打包发布用）
│   └── main.cpp
│
├── tests/                         ← 测试
│   ├── unit/
│   ├── integration/
│   └── benchmark/
│
├── tools/                         ← CLI 工具
│   ├── asset-cooker/
│   ├── shader-compiler/
│   └── scene-batcher/
│
├── shaders/                       ← Shader 源文件
│   ├── common/
│   ├── pbr/
│   ├── post_process/
│   ├── ui/
│   └── vfx/
│
├── extern/                        ← 第三方库（git submodule）
│   ├── SDL/
│   ├── vulkan-headers/
│   ├── VulkanMemoryAllocator/
│   ├── imgui/
│   ├── sol2/
│   ├── lua/
│   ├── JoltPhysics/
│   ├── miniaudio/
│   ├── tracy/
│   ├── zstd/
│   ├── stb/
│   ├── cgltf/
│   └── toml11/
│
├── docs/                          ← 文档（当前）
│   └── architecture/
│
├── CMakeLists.txt                 ← 根 CMake
└── README.md
```

**三个可执行文件共享 `duct_engine` 静态库**，CMake target 依赖关系：
  `duct_editor` → links `duct_engine` (with DUCT_EDITOR)
  `duct_runtime` → links `duct_engine` (with DUCT_RUNTIME)
  `duct_headless` → links `duct_engine` (with DUCT_HEADLESS)

### 游戏项目目录（独立仓库）

```
MyGame/
├── assets/                        ← 游戏资产（源格式）
│   ├── textures/
│   ├── models/
│   ├── materials/
│   ├── animations/
│   ├── audio/
│   ├── scripts/
│   ├── scenes/
│   ├── prefabs/
│   ├── fonts/
│   └── shaders/                   ← 项目特定 Shader
│
├── cooked/                        ← Cook 后资产（gitignore）
│
├── config/
│   ├── engine.toml
│   ├── input.toml
│   └── project.toml
│
├── src/                           ← C++ 游戏代码
│   └── game_main.cpp
│
├── CMakeLists.txt                 ← 引用 Duct Engine CMake
└── game.toml                      ← 项目描述文件
```

---

## 构建系统：CMake

### 选择 CMake 的理由

| 候选 | 评价 |
|------|------|
| **CMake** | 行业标准，几乎所有 C++ 库支持，IDE 集成好（CLion/VS/VSCode） |
| Premake | Lua 脚本，简单但生态小 |
| xmake | 现代，但社区小 |
| Bazel | Google 用，但配置繁重 |

**选 CMake**。最低 CMake 版本：3.21（支持 `CMAKE_CXX_STANDARD` 等）。

### 编译器和标准

| 平台 | 编译器 | C++ 标准 |
|------|--------|---------|
| Windows | MSVC 2022+ / Clang 16+ | **C++20** |
| Linux | GCC 13+ / Clang 16+ | **C++20** |

**C++20 关键特性使用**：concepts、`std::span`、`constexpr` 增强、`std::format`。

### 核心 CMake 结构

```cmake
# 根 CMakeLists.txt
cmake_minimum_required(VERSION 3.21)
project(DuctEngine LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# 引擎库
add_library(duct_engine STATIC)
target_sources(duct_engine PRIVATE
    engine/core/math/vec3.cpp
    engine/core/memory/allocator.cpp
    ...
)

# 编辑器可执行文件
add_executable(duct_editor editor-app/main.cpp)
target_link_libraries(duct_editor PRIVATE duct_engine)

# 运行时可执行文件（发布用，不含编辑器模块）
add_executable(duct_runtime runtime-app/main.cpp)
target_link_libraries(duct_runtime PRIVATE duct_engine)
target_compile_definitions(duct_runtime PRIVATE DUCT_RUNTIME)
```

### 编译选项

```
Debug:       -O0 -g -DDUCT_DEBUG -fsanitize=address (ASan)
Development: -O2 -g -DDUCT_DEVELOPMENT
Release:     -O3 -DNDEBUG -DDUCT_RELEASE

Windows: /W4 /WX (MSVC) 或 -Wall -Werror (Clang)
Linux:   -Wall -Wextra -Wpedantic -Werror
```

### 条件编译宏

| 宏 | 含义 |
|----|------|
| `DUCT_DEBUG` | Debug 构建（断言、检漏、日志 Verbose） |
| `DUCT_DEVELOPMENT` | 开发构建（编辑器 + Profiler + Hot Reload） |
| `DUCT_RELEASE` | 发布构建（最优化，无调试功能） |
| `DUCT_EDITOR` | 包含编辑器模块 |
| `DUCT_RUNTIME` | 纯运行时，不含编辑器 |
| `DUCT_PLATFORM_WINDOWS` | Windows 平台代码 |
| `DUCT_PLATFORM_LINUX` | Linux 平台代码 |

---

## 第三方依赖管理

### 方案：vcpkg (manifest mode)

```
vcpkg.json 在项目根目录:
{
  "name": "duct-engine",
  "version": "0.1.0",
  "dependencies": [
    "sdl3",
    "vulkan-headers",
    "vulkan-memory-allocator",
    "imgui[docking-experimental]",
    "lua",
    "sol2",
    "joltphysics",
    "miniaudio",
    "tracy",
    "zstd",
    "stb",
    "cgltf",
    "toml11"
  ]
}
```

**优点**：声明式、版本锁定、跨平台、CMake 原生集成。

### 备选依赖（按需引入）

| 库 | 用途 | 何时引入 |
|----|------|---------|
| `assimp` | 3D 模型导入 | Cook 阶段 |
| `meshoptimizer` | Mesh 优化 | Cook 阶段 |
| `DirectXShaderCompiler` | HLSL→SPIR-V | Shader 编译 |
| `RecastDetour` | NavMesh 生成/寻路 | AI/Navigation |
| `EnTT` | 备选 ECS（如果自研遇到瓶颈） | 后期评估 |
| `spdlog` | 备选日志库 | 如果自研日志不够 |

---

## 引擎与游戏项目边界

| 层次 | 内容 | 谁维护 |
|------|------|--------|
| 引擎核心 (L0–L3) | 平台、核心、渲染RHI/GPU Bridge、ECS、序列化 | 引擎开发 |
| 引擎功能 (L4–L12) | 资源、场景渲染、场景、物理、动画、音频、UI、脚本、编辑器 | 引擎开发 |
| 游戏特定 System | 自定义 ECS System | 游戏开发 |
| 游戏特定 Component | 自定义数据结构 | 游戏开发 |
| 游戏资产 | 纹理、模型、场景 | 美术/策划 |

**引擎暴露给游戏**：
- 头文件（`engine/` 下各模块 `include/`）
- 静态库 (`libduct_engine.a`)
- CMake 包 (`find_package(DuctEngine)`)

---

## 编码规范

### 命名约定

| 类型 | 规则 | 示例 |
|------|------|------|
| 命名空间 | lowercase | `duct::ecs` |
| 类/结构体 | PascalCase | `World`, `TransformComponent` |
| 函数/方法 | PascalCase | `CreateEntity()`, `GetComponent()` |
| 成员变量 | camelCase 后缀 `_` | `entityId_`, `poolSize_` |
| 常量 | kPascalCase | `kMaxEntities` |
| 宏 | ALL_CAPS | `DUCT_REFLECT_BEGIN` |
| 文件名 | snake_case | `transform_component.h` |

### 头文件组织

```
engine/core/math/
├── vec3.h              ← 公共头文件
├── vec3.cpp            ← 实现（非模板函数）
└── vec3_inl.h          ← 内联实现（可选）

每个 public 头文件必须是自包含的（不依赖隐含 include）
```

---

## 设计决策

| 决策 | 理由 |
|------|------|
| CMake + vcpkg manifest | 行业标准，Windows/Linux 一致，CI 友好 |
| C++20 | 现代特性（span, concepts, format），编译器支持成熟 |
| 引擎为 static lib | 编译优化（LTO），无 DLL 边界开销，链接时裁剪未使用代码 |
| 引擎与游戏分离仓库 | 引擎独立版本管理，游戏不污染引擎代码 |
| 目录扁平化（无 deep nesting） | 快速定位，IDE 友好 |

---

## 被依赖

- 所有模块（构建基础设施）
