# E6 完成标准核实（§24，PR 10b audit）

> 本文件由 `docs/architecture/CODEBASE_REALITY.md` 第七部分整体归档（2026-09-18）。
> 核实日期：2026-06-24。核实方法：逐条对照代码/CMake targets/头文件实际存在，不假装全绿。
> 内容保留归档时原文；结论只代表核实日期，不代表当前 HEAD。

## 前置 foundation（§24 P0–P4）

| 项 | 结论 | 证据 |
|----|------|------|
| P0 ICommand 从 SceneWorld 解耦，命令吃 ICommandContext | 🟢 GREEN | `editor_command_context.h`；`CommandStack::Execute(ICommandContext&)`；`SetTrivialReflectedPropertyCommand` 迁到 `duct_editor_documents` |
| P1a config 层 SaveProjectManifest / WriteProjectManifestAtomic | 🟢 GREEN | `engine/core/config/project_config.h` + `project_config.cpp` 已存在；校验非空 ProjectId |
| P1b editor/tools 层 CreateProjectFromTemplate，调 P1a writer | 🟢 GREEN | `engine/tools/editor_project/`，`duct_editor_project` 已建；create→load round-trip 测试绿 |
| P2 editor_widgets/editor_ui re-layering 完成 | 🟢 GREEN | `duct_editor_widgets` 不含 ECS/Scene；`duct_editor_framework` 不依赖 `duct_imgui_backend` target；archmap check 绿 |
| P3 Selection 多选化 + SceneEntityId | 🟢 GREEN | `edit_context.h` 中 `Selection` 含多选 add/remove/primary；`unit/editor_framework` 多选测试 |
| P4 gizmo transform helper 接收 parentWorld | 🟢 GREEN | `GizmoToolBase::ComputeLocalFromWorld(parentWorld)`；`SetTransformCommand` 接受 parentWorld；`unit/editor_tools` 等值测试 |

## 功能与门槛（§24）

| 项 | 结论 | 证据 / 备注 |
|----|------|-------------|
| EditorGraphite theme（纯 Duct token/runtime API） | 🟢 GREEN | `duct_ui_theme`；`MakeEditorGraphiteSource` / `MakeThemeSource` / `ResolveThemeTokens`；`unit/ui_theme` 测试；无 preview override、无 native style 写入 |
| Workbench 成为 editor 内部服务 owner | 🟢 GREEN | `editor_workbench.h/.cpp` 作为 composition root；document/command/viewport/chrome/settings owner 已拆出；EditorRenderPath 瘦身并委托 close request |
| Main menu 与命令执行为单一产品路径 | 🟢 GREEN | app-private `EditorProductMainMenu` 返回 typed intent；`CommandRouter` 通过 `CommandRegistry` 执行稳定命令；无第二个 menu registry |
| Dock layout deterministic default + reset + dock 状态唯一所有者 | 🟢 GREEN | `Workbench` owns Frozen Registry + `editor::workspace::Session`；`editor_workspace.json`；typed intent atomic commit |
| Dock 固定拓扑与可预测 Target 合同 | 🟡 PARTIAL | Session 与四 roots 已在产品路径；Tool Station 永久最左、exact schema v4、Pane/Local `24 x 24`、Outer/Bottom coverage `32 x 32`、全部同中心 `40 x 40` hit rect、固定槽位、窄宿主整组缺席，以及 Outer Side 与 Bottom coverage 的原子联动均已实现并通过聚焦自动测试；仅正式 Editor 的 100% / 125% / 150% 可见交互人工 Gate 仍待签收 |
| ProjectSession 持有 config::Project | 🟢 GREEN | `ProjectSession::project`（`optional<config::Project>`，不拆字段） |
| Scene document + DocumentId 派生自源路径 + exactly-one invariant | 🟢 GREEN | product path: `SceneDocument` + `SceneDocumentSource`；framework identity: `DocumentId` AssetId / project-relative / external absolute / transient；`DocumentRegistry` |
| Save/dirty/undo/redo 通过 document boundary 工作 | 🟢 GREEN | `SceneDocument::Save()`/`IsDirty()`；`CommandStack` 与 document 绑定 |
| Input actions + context 优先级 + frame API | 🟢 GREEN | `InputSystem::ResolveFrame`；contexts Global/Workspace/.../TextEditing；`unit/editor_framework` 测试 |
| InputChord 文本 round-trip | 🟢 GREEN | `EditorInputChord` format/parse；`unit/editor_framework` round-trip 测试 |
| keymap.json IO / 可编辑快捷键 | 🔴 GAP（DEFERRED）| §12.7 明确推迟；E6 范围外 |
| RMB + mouse editor camera | 🟢 GREEN | `ViewportNavigationTool` |
| WASD/QE/Shift + RMB+滚轮调速持久化 | 🟢 GREEN | `Settings`→`ViewportCameraTuning`；调速先保留内存，NormalExit/RuntimeFailure shutdown统一atomic commit，StartupFailed discard；round-trip 测试 |
| Viewport camera tuning | 🟢 GREEN | `ViewportCameraTuning`；旧临时 FOV overlay 不再属于 UI foundation |
| editor_settings.toml schema/path/atomic/recovery | 🟢 GREEN | `Settings` |
| Grid floor + theme 颜色 | 🟢 CLOSED E8 | `duct_render_overlays::AnalyticGridPass` + shader package + scene-depth overlay seam 已落地；`ViewportController` 生成 theme-derived config，EditorRenderPath 安装 overlay pass，旧 `editor_grid_overlay` CPU 产品路径已删除 |
| Viewport selection silhouette | 🟡 MANUAL PARTIAL | `EditContext.selection` → stable SceneEntityId snapshot → Extract 前复制进 `ViewRequest.objectMask` → Forward IndexedObjectMask（Opaque StaticMesh）→ post-tonemap ViewportColor 已接通；Vulkan/D3D12 shader packages、sampled-depth resource contract、phase order、空选择/coverage filter/callback execution 测试通过。点击 picking 仍是 CPU，Gizmo 仍是 DGUI；真实 Editor 已人工确认选中对象出现可见轮廓；遮挡边未单独观察，resize 稳定性由本次启动回归覆盖 |
| Gizmo transform result seam + 带父实体正确 + document-scoped transaction | 🟡 FOUNDATION | `Gizmo` 暴露 Duct-owned result；`duct_editor_tools` Translate/Rotate/Scale + `GizmoToolBase`；native gizmo service 仍待后续 DGUI slice |
| Gizmo 拖拽生成一次 undo command + undo/redo 恢复 | 🟢 GREEN | `SetTransformCommand` Apply/Revert 正确；gizmo drag path 通过 transaction commit 一次命令；工具切换/关闭显式 cancel 活跃 transaction |
| 第三方 UI headers adapter-contained（§19.4 compile-boundary） | 🟢 GREEN | native headers 仅存在 `duct_imgui_backend` / `duct_dgui` private implementation；高层 target 无 native include/link |
| 未实现 panel 占位 | 🔴 REMOVED | 未认证占位 panel 已清理；Console/Content Browser/Graph/Sequencer 尚未接入；Profiler 只有 Preview shared surface，正式 sample-query/capture product owner 尚未接入；后续必须经产品 owner / certified widgets 路线明确后再接回 |
| 测试覆盖（targeted gates） | 🟢 GREEN | 单测已覆盖 input/config/document/tool/theme/project/panel/render overlay 等 contracts；更完整 screenshot/image-diff gate 仍是后续 |
| watchdog ctest 全绿（默认非 GPU gate） | 🟢 GREEN | `debug-msvc-ninja-no-benchmark`：3518 / 3518 个启用测试通过；74 个 GPU / 后端专项测试按 preset 明确禁用，严格 GPU gate 仍须单独运行 |
| archmap check --generated 全绿 | 🟢 GREEN | `archmap check`、`archmap generate` 与 `archmap check --generated` 均通过；生成物与核实日期时 front-matter 一致 |
| CODEBASE_REALITY 更新 | 🟢 GREEN | 核实日期时已同步 Dock / Floating Tool Window 产品路径、自动合同与剩余人工 Gate |

## §24 GAP 汇总（E6 closeout 项）

E8 已关闭 E6 内部遗留的 grid render GPU pass 缺口；剩余 deferred 项（keymap IO、多场景 tab
和更完整 dirty document switch UX）仍需按功能批次补齐；不得用
silent fallback 或临时 UI 约定冒充已实现。
