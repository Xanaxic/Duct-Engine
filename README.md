# Duct Engine

Duct Engine 是一个处于 Phase 0 起步阶段的 C++20 3D 游戏引擎工程。当前仓库已经具备可验证的基础工程骨架：根 CMake、`duct_core` / `duct_platform` / `duct_rhi` 三个静态库 target、`duct_runtime` / `duct_editor` 两个入口程序，以及一条最小 smoke test。

## 当前状态

- 架构文档：完整，位于 [docs/architecture](docs/architecture)
- 实施计划：Phase 0 计划位于 [docs/implementation/phase-0-plan.md](docs/implementation/phase-0-plan.md)
- 代码状态：Task 0 已落地并验证，Task 1 以后仍待实现

## 已验证命令

```powershell
cmake --preset debug
cmake --build --preset debug
ctest --preset debug
```

在当前仓库状态下，上述命令已经验证通过。

## 运行入口

```powershell
.\build\debug\runtime-app\duct_runtime.exe
.\build\debug\editor-app\duct_editor.exe
```

## 依赖说明

当前 Task 0 骨架不强制要求安装 SDL3 / Vulkan / fmt 等第三方库即可完成空壳构建。后续进入 Platform 和 RHI 真实实现时，应通过 [vcpkg.json](vcpkg.json) 提供依赖，并优先使用 `VCPKG_ROOT` 配合 `debug-vcpkg` preset。

## 仓库结构

```text
engine/        引擎静态库源码
runtime-app/   运行时入口
editor-app/    编辑器入口
tests/         单元测试
cmake/         公共 CMake 模块
config/        默认配置
docs/          架构与实施文档
```

## 下一步

下一阶段应按 [docs/implementation/phase-0-plan.md](docs/implementation/phase-0-plan.md) 继续实现 Task 1：统一错误处理与 `Result<T>` 基础设施，然后补日志系统和数学库。
