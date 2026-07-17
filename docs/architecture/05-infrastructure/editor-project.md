---
id: editor-project
layer: 12
title: Editor Project
status: v0
path: engine/tools/editor_project/
group: tools
cmake_targets: [duct_editor_project]
depends_on: [core, serialization, scene, ecs]
standards:
  layer-discipline: implements
  result-error-handling: implements
  stable-guid-identity: implements
  versioned-persistent-format: implements
  components-pure-data: n/a
---

# L12: Editor Project

## 职责

Editor project tooling service —— 从默认模板创建新项目：铸造 ProjectId、生成目录树/
默认 scene/engine.toml、写出 .ductproj manifest；维护 Project Manager 产品入口使用的
ProjectIndex 数据模型和 atomic IO。属于 editor/tools 层（不下沉到 core config；
core 只拥有 manifest contract，template 生成和 editor project index 是 tools 职责）。

## 依赖

- `duct_core`：`config::Project`、`ProjectId`、`GenerateProjectIdV4`、
  `LoadProject(path)`、`SaveProjectManifest`/`WriteProjectManifestAtomic`、
  `WriteTextFileAtomic`、`RenameDirectoryNoReplace`。
- `duct_scene`：`SceneSerializer`、`SceneWorld`（生成默认空 scene）。
- `duct_serialization`：scene 序列化传递依赖。
不依赖 `duct_editor_documents`（模板服务创建磁盘 scene 文件，不是运行时 Document）。

## 当前 v0

- `CreateProjectFromTemplate(desc)`：先校验父目录、目标策略和全部最终输出路径；目标不存在时，在同父目录
  的 owned sibling staging 内生成 Content/Scenes、Config、.duct/editor、空 scene、engine.toml 和
  `.ductproj`，完整 `LoadProject(path)` 验证后通过 atomic no-replace directory rename 一次提交。
- `ValidateProjectName(name)`：Project Manager 与模板创建共用的 portable UTF-8 项目名合同；拒绝
  空名称、`.` / `..`、首尾空格、尾点、控制/路径非法字符、Windows device names 和无效 UTF-8。
  创建事务仍会重新校验，并通过 Core path codec 把名称转换成 native path component。
- `EditorProjectIndex` / `EditorProjectIndexEntry`：以稳定 `ProjectId` 为 key 保存 Project Manager recent
  project 数据，包含显示名、project file/root path、engine version、last opened/last seen、
  favorite、valid/missing/corrupt 状态和 diagnostic。
- `LoadProjectIndex(path)`：缺失 index 文件返回空 index；格式损坏、未知字段、缺失必填字段或
  不支持的版本返回显式 Err，不 silent fallback。
- `SaveProjectIndexAtomic(index, path)`：写 versioned text format，并通过 `WriteTextFileAtomic`
  落盘。`UpsertProjectIndexEntry` 在写入内存 index 前 canonicalize 已存在的 project file/root
  path；`SetProjectIndexEntryState` 只更新 Valid / Missing / Corrupt 状态和 diagnostic；
  `RemoveProjectIndexEntry` 只移除 index entry，不触碰磁盘 project 文件，且 ProjectId 不存在时返回
  `FileNotFound` 而不是 no-op success。save path 会拒绝无效 entry state，不能把未知 enum 值序列化成
  fallback 文本。
- ProjectIndex v1 的 project file/root 字段保持原 schema，但文本编码明确为 UTF-8：load 通过
  `PathFromUtf8` 进入 native path，save 通过 `PathToGenericUtf8` 输出 forward-slash UTF-8；无效 UTF-8
  作为 corrupt v1 data 返回显式错误，ProjectId identity 不受路径编码影响。
- 不再离线生成 `.duct/editor/default_layout.ini`。Workspace 首次打开时由真实
  `EditorShell` / `EditorLayoutManager` 在真实 dockspace 上应用内置默认布局。
- 严格事务策略 `RequireMissingTarget` 以 rename 为唯一 commit point；commit 前失败只清理本调用拥有的
  staging，cleanup 失败作为 primary error 的 related error 返回。正式 Project Manager Create 显式使用
  该策略。
- `AllowExistingEmptyLegacy` 暂时兼容预存在空目录：发出 legacy non-atomic diagnostic，不删除调用方根目录
  或 ACL；失败时只删除本调用的已知文件和空目录。预存在非空目录仍返回 Err，不写入。
- 返回的 config::Project 可被 `LoadProject` 读回（round-trip 等价）。

## 设计决策

- **ProjectId 铸造在此模块**：调 `GenerateProjectIdV4()`，不下沉到 core config（core 只校验非空）。
- **ProjectIndex identity 是 ProjectId**：路径只是位置字段；不使用 path hash 作为项目身份。
- **ProjectIndex 是可恢复缓存，不是项目启动真源**：损坏 index load 返回 `Err`；正式
  Project Manager product session 将其映射为 `IndexError`，并只允许用户确认后的显式 reset 覆盖
  损坏文件。Open/Create 不会借成功路径自动修复损坏 index。项目是否可进入 workspace 仍由
  `.ductproj` load/create 与 bootstrap revalidation 决定。
- **Handoff 恢复按 ProjectId 回写**：bootstrap revalidation 失败时，新的 Manager session 在首次内容
  投影前将 Missing/Corrupt 状态写回原 recent entry；FileNotFound 映射 Missing，InvalidPath、
  FileCorrupted、InvalidData 和 SchemaVersionMismatch 映射 Corrupt。ProjectId 而不是失败路径决定更新
  哪条 entry；index save 失败作为原 handoff error 的 related error 保留。
- **rename 是唯一提交点**：manifest 在 owned staging 内最后写入，且必须通过完整 `LoadProject()` 验证；
  只有同文件系统 atomic no-replace directory rename 成功后，最终项目目录才对产品路径可见。提交后不再
  执行 fallible filesystem 操作。
- **ProjectIndex 已进入正式项目入口**：正式 Project Manager 已接入 Create/Open/Import/Scan、
  recent rows、Remove、Reveal 和 corrupt-index explicit reset。Scan 只能把成功 `LoadProject()` 且拥有
  稳定 `ProjectId` 的 `.ductproj` 写入 index；坏 manifest 进入 scan diagnostics，不允许用路径或临时
  id 伪造项目身份。Favorite/Refresh controller API 已实现，但尚未进入当前 surface intent contract。
- **模板能力按真实服务边界暴露**：正式 catalog 只提供 `empty-project`，并调用
  `CreateProjectFromTemplate()`；Duplicate、Rename、Save as Template、Custom Template persistence、
  Template Folder、Delete Template 和 Check for Updates 不属于当前 v0。preview fixture 可展示这些
  状态，但不代表正式 product capability。
- **项目启动由 app/bootstrap 拥有**：本模块返回 project/config/index 结果，不拥有 Application quit、
  Manager teardown、Workspace 创建或运行时项目切换。当前产品只支持顺序 Manager → Workspace handoff，
  不支持 Workspace 内热切换或 per-project registry 隔离。
- **default_layout.ini 不由模板服务生成**：避免用 transient ImGui context 序列化空/错误布局。
  默认布局属于 Workspace Shell 的运行时 layout path。
- **跨平台提交原语属于 core IO**：`RenameDirectoryNoReplace` 在 Windows/Linux 提供原子且不覆盖目标的
  目录 rename；不允许退化成存在性检查加普通 rename。`LoadProject(filesystem::path)` 是内部 native-path
  主入口，窄字符 overload 仅为 UTF-8 兼容 adapter；Manager 的 Open/Import/Scan/Refresh 均直接传递
  native path，不再执行 path → narrow string → path round-trip。
