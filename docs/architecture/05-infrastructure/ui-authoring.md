---
id: ui-authoring
layer: 12
title: UI Authoring
status: v0
path: engine/tools/ui_authoring/
group: tools
cmake_targets: [duct_ui_authoring]
depends_on: [core]
standards:
  layer-discipline: implements
  result-error-handling: implements
  stable-guid-identity: implements
  versioned-persistent-format: implements
  components-pure-data: n/a
---

# L12: UI Authoring

## 职责

`duct_ui_authoring` 是 UI Authoring Workbench 的工具层资产模型与 `.ductwidget`
读写/验证基础。它服务 UI Artist / Technical Artist 的 authoring workflow，但不拥有
Workbench 窗口、ImGui frame loop、DGUI preview renderer 或 editor-app 产品集成。

当前第一批只承诺 Button Component `.ductwidget` v1：创建默认 Button Component、保存/读取
versioned JSON 文档、校验持久身份、发布状态、Button variant 和 state coverage。

## 依赖

- `duct_core`：`Result<T>` / `ErrorCode`、`AssetId`、`GenerateAssetIdV4()`、GUID parse/format。

本模块不依赖 `duct_dgui`、`duct_editor_widgets`、`duct_editor_surfaces`、`duct_imgui_backend`、
`editor-app/**` 或 `labs/**`。DGUI 只是 Workbench preview 的消费端，不是 authoring 数据模型 owner。

## 当前 v0

- `CreateDefaultButtonComponentDocument(name)` 铸造稳定 `AssetId`，创建 Draft Button Component。
- `.ductwidget` v1 顶层字段为 `schemaVersion`、`documentKind`、`assetId`、`name`、
  `publishState`、`component`。
- 当前只支持 `documentKind = Component` 与 `component.type = Button`。
- Button 支持 `Primary` / `Secondary` / `Danger` / `Ghost` variant，以及 `Idle` / `Hovered` /
  `Pressed` / `Disabled` / `Selected` / `Focused` state coverage。
- `ParseDuctWidget()` 拒绝空文件、非 object root、未知 schema version、非 Component、
  null / invalid `AssetId`、未知 publish state / variant / state。
- `ValidateUiAuthoringDocument()` 对 null `AssetId`、缺 name、缺 label、重复 state、
  缺 Idle / Disabled 报 Error；缺 Focused 报 Warning。
- `WriteDuctWidget()` 在写出前运行 validation，有 Error 时拒绝写出。

## 设计决策

- **AssetId 是持久身份**：`.ductwidget` 不使用路径 hash、运行时 handle、ImGui id 或 row index
  作为资产身份。
- **authoring model 不下沉到 DGUI**：DGUI 仍是 visual foundation；它只负责 preview 绘制所需的
  per-frame UI，不保存 authoring document。
- **JSON parser 不引入 nlohmann 到 engine**：仓库边界禁止 `engine/**` include
  `nlohmann/json.hpp`。本模块使用窄范围 `.ductwidget` v1 parser/writer，外部 JSON 工具依赖仍只留在
  tool-side targets。
- **第一批不承诺 Surface/Handoff**：Surface Composer、Style Kit 完整编辑、Mock Data、Binding、
  Engineering Handoff Contract 都是后续批次。
