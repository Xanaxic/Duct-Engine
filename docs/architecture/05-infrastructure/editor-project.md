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
  versioned-persistent-format: n/a
  components-pure-data: n/a
---

# L12: Editor Project

## 职责

Editor project template service —— 从默认模板创建新项目：铸造 ProjectId、生成目录树/
默认 scene/engine.toml、写出 .ductproj manifest。属于 editor/tools 层
（不下沉到 core config；core 只拥有 manifest contract，template 生成是 tools 职责）。

## 依赖

- `duct_core`：`config::Project`、`GenerateProjectIdV4`、`SaveProjectManifest`/`WriteProjectManifestAtomic`。
- `duct_scene`：`SceneSerializer`、`SceneWorld`（生成默认空 scene）。
- `duct_serialization`：scene 序列化传递依赖。
不依赖 `duct_editor_documents`（模板服务创建磁盘 scene 文件，不是运行时 Document）。

## 当前 v0

- `CreateProjectFromTemplate(desc)`：铸造 ProjectId → 构造 config::Project → 生成目录树
  （Content/Scenes、Config、.duct/editor）→ 写空 scene → 写 engine.toml →
  调 WriteProjectManifestAtomic（最后一步）。
- 不再离线生成 `.duct/editor/default_layout.ini`。Workspace 首次打开时由真实
  `EditorShell` / `EditorLayoutManager` 在真实 dockspace 上应用内置默认布局。
- Transactional best-effort cleanup：manifest 未写成功时删除本调用创建的文件/目录；
  目标目录预先存在且非空时返回 Err 不写入。
- 返回的 config::Project 可被 `LoadProject` 读回（round-trip 等价）。

## 设计决策

- **ProjectId 铸造在此模块**：调 `GenerateProjectIdV4()`，不下沉到 core config（core 只校验非空）。
- **manifest 是最后一步**：manifest 写成功前 project dir 视为"未识别"；写成功后 project 才算合法落盘。
- **default_layout.ini 不由模板服务生成**：避免用 transient ImGui context 序列化空/错误布局。
  默认布局属于 Workspace Shell 的运行时 layout path。
- **不修改 core**：writer 在 PR 6a（core config），本模块只调用。
