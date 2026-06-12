---
id: editor-app
layer: 12
title: Editor App
status: v0
path: editor-app/app/
group: infrastructure
cmake_targets: [duct_editor_app]
depends_on: [core, application, editor, imgui-backend]
standards:
  layer-discipline: implements
  result-error-handling: implements
  stable-guid-identity: n/a
  versioned-persistent-format: n/a
  components-pure-data: n/a
---

# L12: Editor App

## 职责

编辑器的 Application 层边界。
通过注入 `RenderPathFactory` 并将 `duct_editor_panels`
连入应用生命周期来包装 `duct_application`。

这是编辑器栈中**唯一**允许包含 `engine/application/` 头文件的库。
面板与控件**不得**依赖本库。

## 禁止包含

- `engine/application/internal/application_internal.h`（内部实现头，限 application.cpp / game_loop.cpp 使用）

## E0 状态

骨架占位。工厂注入将于后续批次（E2+）实现。
