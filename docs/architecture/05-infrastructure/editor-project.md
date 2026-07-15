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
  `SaveProjectManifest`/`WriteProjectManifestAtomic`、`WriteTextFileAtomic`。
- `duct_scene`：`SceneSerializer`、`SceneWorld`（生成默认空 scene）。
- `duct_serialization`：scene 序列化传递依赖。
不依赖 `duct_editor_documents`（模板服务创建磁盘 scene 文件，不是运行时 Document）。

## 当前 v0

- `CreateProjectFromTemplate(desc)`：铸造 ProjectId → 构造 config::Project → 生成目录树
  （Content/Scenes、Config、.duct/editor）→ 写空 scene → 写 engine.toml →
  调 WriteProjectManifestAtomic（最后一步）。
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
- 不再离线生成 `.duct/editor/default_layout.ini`。Workspace 首次打开时由真实
  `EditorShell` / `EditorLayoutManager` 在真实 dockspace 上应用内置默认布局。
- Transactional best-effort cleanup：manifest 未写成功时删除本调用创建的文件/目录；
  目标目录预先存在且非空时返回 Err 不写入。
- 返回的 config::Project 可被 `LoadProject` 读回（round-trip 等价）。

## 设计决策

- **ProjectId 铸造在此模块**：调 `GenerateProjectIdV4()`，不下沉到 core config（core 只校验非空）。
- **ProjectIndex identity 是 ProjectId**：路径只是位置字段；不使用 path hash 作为项目身份。
- **ProjectIndex 是可恢复缓存，不是项目启动真源**：损坏 index load 返回 `Err`；当前正式
  Project Manager surface 仍 mock-backed，尚未加载该 index。后续真实 workflow 接线必须把错误映射为
  `IndexError`，且 Open/Create 成功也不能自动覆盖损坏文件，必须保留给显式 repair/reset 流程。
  项目是否可进入 workspace 由 `.ductproj` load/create 成功决定。
- **manifest 是最后一步**：manifest 写成功前 project dir 视为"未识别"；写成功后 project 才算合法落盘。
- **ProjectIndex 是项目入口数据/IO 基础**：Create/Open/Import/Scan、recent rows、Favorite、
  Remove、Refresh、Reveal 和 corrupt-index explicit reset 的 controller/action 基础已实现并有测试，
  但尚未进入当前正式 Project Manager runtime path。后续接线时，Scan 只能把成功 `LoadProject()`
  且拥有稳定 `ProjectId` 的 `.ductproj` 写入 index；坏 manifest 进入 scan diagnostics，不允许用路径
  或临时 id 伪造项目身份。
- **default_layout.ini 不由模板服务生成**：避免用 transient ImGui context 序列化空/错误布局。
  默认布局属于 Workspace Shell 的运行时 layout path。
- **不修改 core**：writer 在 PR 6a（core config），本模块只调用。
