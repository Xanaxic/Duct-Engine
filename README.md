# Duct Engine

Duct Engine 是一个处于 Phase 0 起步阶段的 C++20 3D 游戏引擎工程。当前仓库已经具备可验证的基础工程骨架：根 CMake、`duct_core` / `duct_platform` / `duct_rhi` 三个静态库 target、`duct_runtime` / `duct_editor` 两个入口程序，以及一条最小 smoke test。

## 当前状态

- 架构文档：完整，位于 [docs/architecture](docs/architecture)
- 实施计划：Phase 0 计划位于 [docs/implementation/phase-0-plan.md](docs/implementation/phase-0-plan.md)
- 代码状态：Task 0-5 已落地并验证，数学库成熟化计划主体能力已合入本地工作区
  - ✅ Task 0：项目骨架与构建系统
  - ✅ Task 1：错误处理系统（Result<T>、Assert、Verify）
  - ✅ Task 2：日志系统（控制台 + 文件输出）
  - ✅ Task 3：完整数学库（向量、矩阵、四元数、颜色、几何、噪声/RNG、Transform、投影/反投影、剔除、BVH、packing、picking、spatial code、large world、性质测试、显式逆/分解 API、SIMD 检测与 selected backend）
  - ✅ Task 4：内存分配器（Default、Pool、Linear）
  - ✅ Task 5：CVar 系统（运行时配置变量、TOML 加载、Registry）

### 项目验证

| 指标 | 状态 |
|------|------|
| 编译 | ✅ 通过（MSBuild result code 0） |
| 单元测试与基准 | ✅ 45/45 通过 |
| 代码覆盖 | ✅ 数学、Core、CVar、benchmark 基线均在 CTest 中验证 |
| 代码格式 | ✅ .clang-format 规范 |

## Agent 代码准则

为保证后续多 Agent 协作时风格一致、可审计、可维护，仓库内统一遵循：

- Agent 入口规则：[.github/copilot-instructions.md](.github/copilot-instructions.md)
- 主规范文档：[docs/engineering/agent-coding-guidelines.md](docs/engineering/agent-coding-guidelines.md)
- 项目覆盖模板：[docs/engineering/project-coding-overrides.md](docs/engineering/project-coding-overrides.md)
- 新项目接入清单：[docs/engineering/new-project-agent-setup-checklist.md](docs/engineering/new-project-agent-setup-checklist.md)

建议在新增项目时复用这三层结构，并仅通过项目级 override 文档维护差异项。

## 已验证命令

```powershell
cmake --preset debug
cmake --build --preset debug
ctest --preset debug
```

在当前仓库状态下，上述命令已经验证通过。

如果要使用已拉取的本地依赖，优先使用：

```powershell
cmake --preset debug-vcpkg
cmake --build --preset debug-vcpkg
ctest --preset debug
```

## 运行入口

```powershell
.\build\debug\runtime-app\duct_runtime.exe
.\build\debug\editor-app\duct_editor.exe
```

## 依赖说明

当前仓库已经通过本地 [extern/vcpkg](extern) 检出并安装了 [vcpkg.json](vcpkg.json) 中声明的依赖。默认推荐使用 `debug-vcpkg` preset，它会直接指向仓库内的 `extern/vcpkg` 工具链；如果你已经有外部 vcpkg 环境变量，也可以使用 `debug-vcpkg-env`。

当前已拉取的顶层依赖包括：SDL3、Vulkan Headers、Vulkan Memory Allocator、fmt、doctest、Tracy、zstd、EnTT。

Windows 可执行文件图标来自仓库根目录的 [Duct_Engine_logo.svg](Duct_Engine_logo.svg)，生成脚本位于 [tools/generate_windows_icon.ps1](tools/generate_windows_icon.ps1)。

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

下一阶段应按 [docs/implementation/phase-0-plan.md](docs/implementation/phase-0-plan.md) 推进 Task 6（Tracy profiler）与 Task 7（VFS）。
