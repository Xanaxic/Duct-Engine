# Batch E — Project Manifest / `.ductproj` 接缝（设计 spec）

> **面向 agent 执行者：** 本文件是 **设计阶段 spec**（目标 / 架构 / 设计决策 / 范围 /
> 接缝）。经 owner 审核后，在同一文件内展开为逐 Task/Step 的可执行计划。
>
> **执行顺序：** 本 spec 在 SimDomain 与 Batch D 修订之后执行。它不依赖 replication，但会让 editor/runtime
> 进入“项目驱动内容根”的长期形态。这里使用 **Batch E** 作为新的基础 seam ID，避免占用路线图中已经定义的
> **Batch C（渲染/基础设施加固）**。

## 目标

建立最小但真实的 Project seam：

- 持久化项目清单使用 `.ductproj`，版本化，包含稳定 `ProjectId`、项目名、内容根、默认场景与项目内
  `engine.toml`。
- Project parser 放在 `duct_core/config`，紧挨 `engine_config`，供 application/editor/tools 共用；不放进
  application-private，也不新增独立 `duct_project` target。
- `ApplicationDesc` 增加 `projectPath`。`Application::Create` 在有 projectPath 时先 `LoadProject()`，再加载该项目的
  `engine.toml`，并把 content root 挂到 VFS `/project`。
- editor save 不再硬编码 `resources/scenes/editor_default.scene`，而是使用 `Project.defaultScene` 相对 content root
  解析后的物理路径。

验收标准：runtime/editor 可以从一个 `.ductproj` 启动；读取资源经 `/project` mount；editor save 写到项目
`defaultScene`，不是 repo 固定路径；无 project 的 save 行为必须显式失败或走明确的 legacy test path，不能静默写
`resources/scenes/editor_default.scene`。

## 当前代码事实

这些事实基于 2026-06-16 仓库状态，执行前仍应再核实：

| 事实 | 当前位置 |
|---|---|
| `ApplicationDesc` 只有 `configPath` / `enableRendering` / `renderPathFactory`，无 projectPath | `engine/application/application.h` |
| `Application::Create` 直接 `LoadEngineConfig(desc.configPath)`；缺失 config 由 `LoadEngineConfig` 返回默认配置 | `engine/application/application.cpp`、`engine/core/config/engine_config.cpp` |
| `RunEditor()` default 构造 `ApplicationDesc` 后只设置 render path factory，没有项目入口 | `editor-app/app/editor_app.cpp` |
| editor save path 硬编码为 `resources/scenes/editor_default.scene` | `editor-app/app/editor_render_path.cpp` |
| VFS 支持 `Mount` / `Resolve` / `ReadText` / `ReadBinary`，含 traversal 防护，但没有写 API | `engine/core/io/vfs.h` |
| `Guid` / `TypedGuid` / `ParseGuid` / `FormatGuid` / v4 生成函数已存在 | `engine/core/identity/*` |
| `engine_config` 的 key=value helper 在 `.cpp` anonymous namespace，Project parser 若要复用需抽出共享 helper | `engine/core/config/engine_config.cpp` |
| `docs/architecture/04-editor/11-editor.md`、`docs/architecture/05-infrastructure/29-tools-cli.md` 有 planned `.ductproject` 说法 | docs planned prose |

## 架构决策

1. **持久格式名定为 `.ductproj`。**
   旧 docs 中 `.ductproject` 是 planned prose 漂移，不是实现契约。执行本 batch 时同步更新相关 planned 文档，避免两个
   扩展名并存。

2. **Project parser 首选落在 `duct_core/config`。**
   Project 清单解析要复用 `engine_config` 的手写 key=value 解析风格；editor、runtime、tools 都依赖 `duct_core`，
   不应为了读 project 被迫依赖 application 层。独立 `duct_project` target 是备选，只有当 Project 开始承载
   editor/project-manager 语义、导致 `duct_core` 过重时再拆。

3. **Project identity 必须是强类型稳定 GUID，不用路径 hash。**
   在 `engine/core/identity/project_id.h` 增加 `ProjectId = TypedGuid<ProjectIdTag>` 及
   `GenerateProjectIdV4()` / `ParseProjectId()` helper。`LoadProject()` 遇到缺失、null、非法 GUID 必须返回
   `Err`，不能现场生成 fallback；项目 ID 是持久身份，不是缓存 key。

4. **`.ductproj` 是版本化 key=value 格式，不引入 TOML 库。**
   继续使用项目已有手写配置解析路线。为避免复制 parser 细节，把 `Trim`、`StripComment`、
   quoted-string parsing、line diagnostics 等从 `engine_config.cpp` 抽到 `engine/core/config/config_parse.*`
   或等价 internal helper，再由 engine/project 两个 parser 共用。

5. **每个项目自带 `engine.toml`。**
   `.ductproj` 中的 `engine_config` 默认值为 `engine.toml`，路径相对 `.ductproj` 所在目录。`projectPath` 模式下，
   缺失 project engine config 是 fatal `Err`，不沿用 legacy `LoadEngineConfig` 的“缺文件返回默认配置”行为；
   legacy no-project `ApplicationDesc.configPath` 模式可以保持现状。

6. **content root 以 Project 为准，挂载到 VFS `/project`。**
   `contentRoot` 相对 project root 解析，必须存在且是目录，必须防止 traversal 逃出 project root。`Application::Create`
   在创建 runtime state 后执行 `vfs.Mount({"/project", project.contentRoot, priority})`，后续资源路径可以稳定使用
   `/project/...`。

7. **editor save 使用 `defaultScene`，不是 contentRoot 拼接常量。**
   `Project.defaultScene` 是相对 content root 的项目内路径，例如 `scenes/editor_default.scene`。读取/定位可通过
   `/project/<defaultScene>` 走 VFS resolve；保存因为 VFS 暂无写 API，必须使用 Project path resolver 得到物理路径并做
   traversal 校验，然后继续使用现有文件写入设施。不要在本 batch 假装 VFS 已支持 writable mount；也不要绕过校验直接
   `contentRoot / defaultScene`。

8. **Application 公开 Project view 给 render/editor 层。**
   `EngineContext` 增加只读 `const config::Project* project` 或等价 view。`Application::Impl` 持有
   `std::optional<config::Project>`，`BuildEngineContext()` 把指针传出去。editor render path 用这个 view 取得默认场景。

9. **需要最小 launch 接缝，不做 project manager UI。**
   当前 `RunEditor()` 没有 projectPath 来源，因此本 batch 要增加最小 CLI/launch desc 接缝，例如
   `RunEditor(EditorLaunchDesc{.projectPath = ...})` 与 `editor-app main --project <path>`。runtime-app 可按同样方式传
   `ApplicationDesc.projectPath`。不做项目模板、最近项目列表、运行时切换项目或 UI 选择器。

10. **无 project 的 editor save 不再静默写 repo 路径。**
    若 editor 没有 `EngineContext.project`，save 应返回显式 `Err(InvalidData, "Project is required to save scene")`
    或只在专门的 legacy/unit-test hook 中使用测试路径。不要保留 `resources/scenes/editor_default.scene` 作为隐式默认。

## `.ductproj` 格式草案

文件名示例：`samples/basic/basic.ductproj`

```ini
[project]
version = 1
id = "8f657739-57db-4fc8-b0a8-46fd018ae5e8"
name = "Basic Sample"
content_root = "content"
default_scene = "scenes/editor_default.scene"
engine_config = "engine.toml"
```

规则：

- `version` 必填，当前只接受 `1`；未知版本返回 `Err(UnsupportedVersion)` 或当前项目等价 error code。
- `id` 必填、非 null、可由 `ParseProjectId()` 解析。
- `name` 必填，trim 后不能为空。
- `content_root` 必填，相对 project root 解析；绝对路径默认拒绝，除非 owner 后续明确允许外部内容根。
- `default_scene` 必填，相对 content root，禁止绝对路径和 `..` traversal。
- `engine_config` 可选，默认 `engine.toml`，相对 project root，禁止 traversal。
- unknown key 返回 `Err`，不要 warn 后忽略；格式版本早期应严格，防止拼错字段静默生效失败。

## Public API 草案

新增 `engine/core/identity/project_id.h`：

```cpp
namespace duct::core {

struct ProjectIdTag;
using ProjectId = TypedGuid<ProjectIdTag>;
using ProjectIdHash = TypedGuidHash<ProjectIdTag>;

[[nodiscard]] inline auto GenerateProjectIdV4() -> ProjectId {
    return ProjectId(GenerateGuidV4());
}

[[nodiscard]] auto ParseProjectId(std::string_view text) -> Result<ProjectId>;

} // namespace duct::core
```

新增 `engine/core/config/project_config.h/.cpp`：

```cpp
namespace duct::config {

struct Project {
    core::ProjectId id = core::ProjectId::Null();
    std::string name;
    std::filesystem::path projectPath;
    std::filesystem::path projectRoot;
    std::filesystem::path contentRoot;
    std::filesystem::path defaultScene;
    std::filesystem::path engineConfigPath;
};

[[nodiscard]] auto LoadProject(const char* projectPath) -> Result<Project>;

[[nodiscard]] auto ResolveProjectContentPath(const Project& project,
                                             std::string_view relativePath)
    -> Result<std::filesystem::path>;

[[nodiscard]] auto ResolveProjectDefaultScenePath(const Project& project)
    -> Result<std::filesystem::path>;

} // namespace duct::config
```

`ResolveProjectContentPath` 是保存路径也要使用的 traversal 守卫。命名可以在执行时微调，但必须有“相对 content root
解析 + 不逃逸 content root”的集中实现。

`ApplicationDesc` 扩展：

```cpp
struct ApplicationDesc {
    const char* configPath = "config/engine.toml";
    const char* projectPath = nullptr;
    bool enableRendering = true;
    RenderPathFactory renderPathFactory;
};
```

语义：

- `projectPath == nullptr`：保持 legacy configPath 流程。
- `projectPath != nullptr`：忽略 `configPath` 或只把它当 explicit override 前必须报错确认；首选语义是加载
  `.ductproj` 中的 `engine_config`，避免两个 config 来源打架。

`EngineContext` 扩展：

```cpp
const config::Project* project = nullptr;
```

## 代码范围

| 文件 | 动作 | 要点 |
|---|---|---|
| `engine/core/identity/project_id.h` | 创建 | 强类型 ProjectId。 |
| `engine/core/config/config_parse.h/.cpp` | 创建 | 从 engine_config 抽出共享 key=value helper。 |
| `engine/core/config/engine_config.cpp` | 修改 | 使用共享 helper，行为保持兼容。 |
| `engine/core/config/project_config.h/.cpp` | 创建 | `.ductproj` parser、path resolver。 |
| `engine/core/CMakeLists.txt` | 修改 | 加入新 core config/identity 文件。 |
| `tests/unit/core/config/*` | 新增/修改 | project parser、path traversal、engine_config regression。 |
| `engine/application/application.h` | 修改 | `ApplicationDesc::projectPath`。 |
| `engine/application/engine_context.h` | 修改 | project readonly view。 |
| `engine/application/internal/application_internal.h` | 修改 | runtime state 或 impl 持有 `std::optional<Project>`。 |
| `engine/application/application.cpp` | 修改 | project load、project engine.toml load、VFS `/project` mount。 |
| `editor-app/app/editor_app.h/.cpp` | 修改 | 最小 `EditorLaunchDesc` / projectPath 入口。 |
| `editor-app/main.cpp` 或当前入口 | 修改 | 支持 `--project <path>`，错误显式返回。 |
| `runtime-app/main.cpp` | 可选修改 | 支持 `--project <path>`，与 editor 保持一致。 |
| `editor-app/app/editor_render_path.cpp` | 修改 | save path 从 `EngineContext.project->defaultScene` 解析。 |
| `docs/architecture/01-core/02-core-foundation.md` | 修改 | 记录 Project config / ProjectId。 |
| `docs/architecture/05-infrastructure/12-application.md` | 修改 | 记录 ApplicationDesc projectPath 和 VFS mount。 |
| `docs/architecture/04-editor/11-editor.md` | 修改 | `.ductproj` 命名与 defaultScene save。 |
| `docs/architecture/05-infrastructure/29-tools-cli.md` | 修改 | `.ductproj` 命名，移除 `.ductproject` 漂移。 |
| `docs/architecture/CODEBASE_REALITY.md` | 修改 | 更新 Project seam 当前状态。 |

## 测试要求

最少覆盖：

- `LoadProject` 成功解析完整 v1 `.ductproj`。
- missing file、missing required key、unknown key、bad version、bad GUID、null GUID 都返回 Err。
- `content_root` 不存在、不是目录、绝对路径、`..` traversal 都返回 Err。
- `default_scene` 绝对路径、`..` traversal 返回 Err；合法路径解析到 content root 内。
- `engine_config` 缺失在 project mode 下让 `Application::Create` 返回 Err。
- legacy no-project `ApplicationDesc.configPath` 行为保持现有兼容。
- VFS 挂载 `/project` 后可以 `Resolve("/project/<asset>")` 到 content root 内。
- editor save 在有 project 时写 `defaultScene`；无 project 时显式 Err，不写 repo hardcoded path。
- engine_config helper 抽出后原 engine config parser regression 测试继续通过。

## 验证命令

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_core_config
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_application
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure -R "duct_test_core_config|duct_test_application|duct_test_editor"
python -m archmap.cli check
python -m archmap.cli generate
python -m archmap.cli check --generated
pytest tools/archmap/tests
git diff --check
```

如果本地 test target 名称不同，执行前用 `rg -n "duct_add_gtest"` 或 CMake target 列表确认，不要编造 target。

## 范围外

- project manager UI、项目模板、最近项目列表。
- 运行时切换 project。
- per-project registry 隔离；本批内容隔离靠 VFS `/project` mount。
- writable VFS / overlay filesystem；editor save 走 project path resolver + 现有文件写入。
- asset database / import pipeline 重设计。
- 自动创建 `.ductproj` 或自动生成 ProjectId；创建项目的工具是后续工作。

## 停止条件

遇到以下情况停止并回报，不要用 fallback 跑通：

- 想把 Project parser 放到 `duct_application` private，导致 editor/tools 无法复用。
- 想引入 TOML/第三方 parser 来解析 `.ductproj`。
- 想缺失 ProjectId 时用路径 hash 或现场生成 GUID。
- 想在 project mode 下让缺失 `engine.toml` 静默回落默认配置。
- 想继续保留 editor save 的 `resources/scenes/editor_default.scene` 隐式默认。
- 想通过简单 `contentRoot / defaultScene` 写文件而没有 traversal/root 校验。
- 想把 VFS 描述成可写 API，但没有同时实现 writable VFS foundation。

## Commit slicing 建议

1. `feat(core): add project id and manifest parser`
2. `refactor(core): share config parsing helpers`
3. `feat(app): load project manifests and mount content root`
4. `feat(editor): save default scene through project manifest`
5. `docs(project): document duct project manifest seam`
