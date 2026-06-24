---
id: editor-project
layer: 12
title: Editor Project
status: v0
path: engine/tools/editor_project/
group: tools
cmake_targets: [duct_editor_project]
depends_on: [core, serialization, scene, editor-framework, ecs]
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
默认 scene/engine.toml/default_layout.ini、写出 .ductproj manifest。属于 editor/tools 层
（不下沉到 core config；core 只拥有 manifest contract，template 生成是 tools 职责）。

## 依赖

- `duct_core`：`config::Project`、`GenerateProjectIdV4`、`SaveProjectManifest`/`WriteProjectManifestAtomic`。
- `duct_scene`：`SceneSerializer`、`SceneWorld`（生成默认空 scene）。
- `duct_serialization`：scene 序列化传递依赖。
- `duct_editor_framework`：`EditorLayoutManager::WriteProjectRecommendedDefaultLayout`
  （default_layout.ini 内容的唯一 owner，本模块调用它不自己生成 .ini 内容）。

不依赖 `duct_editor_documents`（模板服务创建磁盘 scene 文件，不是运行时 Document）。

## 当前 v0

- `CreateProjectFromTemplate(desc)`：铸造 ProjectId → 构造 config::Project → 生成目录树
  （Content/Scenes、Config、.duct/editor）→ 写空 scene → 写 engine.toml → 调 PR 5b
  WriteProjectRecommendedDefaultLayout → 调 PR 6a WriteProjectManifestAtomic（最后一步）。
- Transactional best-effort cleanup：manifest 未写成功时删除本调用创建的文件/目录；
  目标目录预先存在且非空时返回 Err 不写入。
- 返回的 config::Project 可被 `LoadProject` 读回（round-trip 等价）。

## 设计决策

- **ProjectId 铸造在此模块**：调 `GenerateProjectIdV4()`，不下沉到 core config（core 只校验非空）。
- **manifest 是最后一步**：manifest 写成功前 project dir 视为"未识别"；写成功后 project 才算合法落盘。
- **default_layout.ini 内容来自 PR 5b**：本模块调 `WriteProjectRecommendedDefaultLayout`，不自己
  生成 .ini 内容（PR 5b 是唯一内容源，防 drift）。
- **不修改 core**：writer 在 PR 6a（core config），本模块只调用。
