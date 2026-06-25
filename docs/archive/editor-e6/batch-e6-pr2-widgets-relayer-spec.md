<!-- markdownlint-configure-file {"MD024": false, "MD031": false, "MD032": false, "MD036": false, "MD040": false, "MD060": false} -->

# batch-e6-pr2 — P2 editor_widgets / editor_ui re-layering 迁移（可执行 spec）

> 文档性质：可分发给次级模型执行的任务计划（execution spec）。
> 创建日期：2026-06-23
> 上游：`docs/plans/batch-e6-editor-platform-foundation-plan.md` §3.0 P2、§4（分层 + 迁移注记）、§20.3（依赖建议）、§25 PR 2。
> 本 PR 在 §25 序列里是 **PR 2**，是 §3.0 前置 foundation 的第二项，不依赖任何其它 PR（与 PR 1 并行）。
> 它把 `editor_ui -> editor_widgets` 的旧依赖边**翻转**成 `editor_widgets -> editor_ui`，
> 并解掉 `ViewportPanel` 对 `imgui_backend` 类型的隐藏耦合。这是显式依赖方向翻转迁移，不是现状描述。
> **本 PR 只做依赖方向翻转 + backend 类型解耦，不改 panel 逻辑、不引入第三方库、不动 ImGui 本体依赖。**

---

## 0. 范围

### 0.1 范围内

- 解掉 `ViewportPanel` 对 `duct_imgui_backend` 的 backend 类型耦合：
  - 在 `editor_framework` 定义 opaque `EditorTextureId`（editor 抽象）。
  - `ViewportPanel::Draw` 改吃 `EditorTextureId`，不再 `#include imgui_texture_registry.h`。
  - 由 `editor_app` / `imgui_backend` 在边界处把 `imgui_backend::UiTextureId` 转成 `EditorTextureId`。
- 翻转 `editor_ui -> editor_widgets` 旧边为 `editor_widgets -> editor_ui` 新边。
- 迁移 property widget 等归属到正确层。
- 每步跑 `archmap check` / `archmap generate` / `archmap check --generated` 确认无反向依赖、无环。
- 更新 `git diff --check` 干净。

### 0.2 范围外

- ❌ 不引入 ImGuizmo / ImViewGizmo / icon font（那是 PR 3 / PR 9）。
- ❌ 不实现 theme / panel registry / EditorHost（那是 PR 3 / PR 4 / PR 5）。
- ❌ 不改 ViewportPanel 的 immediate UI 绘制逻辑（仍调 `ImGui::Begin/Image/IsItemHovered/End`）。
- ❌ 不让 `editor_framework` 显式依赖 `duct_imgui_backend` target（方案 C 被否决，见 §2）。
- ❌ 不改 editor_ui 使其依赖 ECS/Scene（editor_ui 必须保持不依赖 ECS/Scene）。

---

## 1. 执行协议

### 1.1 必读

1. `AGENTS.md` —— Non-Negotiable Rules 第 2 条（层级纪律）、Code Conventions。
2. `docs/architecture/CODEBASE_REALITY.md` —— 确认 editor 各 target 真实依赖。
3. `docs/plans/batch-e6-editor-platform-foundation-plan.md` §3.0 P2（迁移全文 + 隐藏耦合）、
   §4（分层目标图 + 迁移注记）、§20.3（P2 完成后目标依赖）、§22.10（跳过 P2 的后果）。
4. 现状核对（只读，确认当前真实依赖方向 + 隐藏耦合）：
   - `engine/ui/editor_ui/CMakeLists.txt`（当前 PUBLIC 依赖 `duct_editor_widgets`——旧边）。
   - `engine/ui/editor_widgets/CMakeLists.txt`（几乎为空 21 LOC 占位；当前 PUBLIC 依赖 `duct_imgui_backend`）。
   - `engine/ui/editor_framework/viewport_panel.h`（直接 `#include imgui_backend/imgui_texture_registry.h`）。
   - `engine/ui/editor_framework/viewport_panel.cpp`（`Draw(imgui_backend::UiTextureId)` + 调 ImGui 本体）。
   - `engine/ui/editor_framework/CMakeLists.txt`（不直接依赖 `duct_imgui_backend`，靠旧 transitive path 拿到）。
   - `tools/archmap/` 用法（`archmap check` / `archmap generate` / `archmap check --generated`）。

### 1.2 完成后报告

- 被改文件清单（CMake / header / cpp / archmap 生成物）。
- 声明：`editor_ui -> editor_widgets` 旧边已删；`editor_widgets -> editor_ui` 新边已连；无环。
- `editor_framework` 不再 include `imgui_backend` header、不依赖 `duct_imgui_backend` target。
- `archmap check` + `generate` + `check --generated` 全绿截图/输出。
- §5 验收清单逐条勾选。

---

## 2. ViewportPanel backend 类型解耦（commit 1）

### 2.1 问题

`ViewportPanel` 在 `editor_framework`，其 public header `viewport_panel.h` 直接 `#include imgui_backend/imgui_texture_registry.h`，
`Draw(imgui_backend::UiTextureId)` 暴露 backend 类型。但 `duct_editor_framework` CMake 不直接依赖 `duct_imgui_backend`，
靠旧 transitive path（`editor_ui -> editor_widgets -> imgui_backend`）间接拿到。P2 删掉旧边后，此 transitive 断裂，framework 编译失败。

### 2.2 方案选择（采用方案 B）

```text
方案 A：把 ViewportPanel 整体移到 editor_widgets。—— 备选，若要让 framework 完全摆脱 imgui 本体。
方案 B：在 editor_framework 定义 opaque EditorTextureId，Draw 改吃它，由 editor_app/imgui_backend 边界转换。✅ 采用
方案 C：让 framework 显式依赖 imgui_backend。—— 否决，会把 backend 类型焊进 framework。
```

### 2.3 方案 B 实现

```cpp
// engine/ui/editor_framework/editor_texture_id.h（新增，opaque editor 抽象）
namespace duct::editor_framework {
// 生命周期契约（P1 修订）：
//   EditorTextureId 是 editor-frame / backend texture registry scoped opaque handle。
//   不可持久化（不进 layout/session/document）、不可跨 backend 比较、不可做算术、不可当稳定资源身份。
//   仅在当前 ImGui frame 内有效，由 editor_app/imgui_backend 在边界处从 imgui_backend::UiTextureId 转换而来。
struct EditorTextureId {
    std::uint64_t value = 0;  // opaque
    [[nodiscard]] auto IsValid() const noexcept -> bool { return value != 0; }
    bool operator==(const EditorTextureId&) const = default;
};
} // namespace duct::editor_framework
```

- `ViewportPanel::Draw` 签名从 `Draw(imgui_backend::UiTextureId)` 改为 `Draw(EditorTextureId)`。
- `viewport_panel.h` 删掉 `#include imgui_backend/imgui_texture_registry.h`，改 include `editor_texture_id.h`。
- `editor_app`（或 `imgui_backend` 边界处）负责把 `imgui_backend::UiTextureId` 转成 `EditorTextureId` 再传给 panel。

### 2.4 ImGui 本体 vs duct_imgui_backend target（必须区分）

解掉 backend **类型**耦合后，`ViewportPanel.cpp` 仍直接调 `ImGui::Begin/Image/IsItemHovered/End`（`viewport_panel.cpp:21-37`）。
所以 framework 仍需 imgui **本体**，这与依赖 `duct_imgui_backend` **target** 是两回事：

```text
允许：editor_framework PRIVATE 依赖 imgui（仅画 immediate UI）；
      editor_widgets 按需依赖 imgui；
      editor_app / imgui_backend 负责 backend texture id 转换。
禁止：editor_framework include duct_imgui_backend header；
      editor_framework 暴露 imgui_backend::* 类型；
      editor_framework 依赖 duct_imgui_backend target。
```

---

## 3. 依赖方向翻转（commit 2）

### 3.1 现状（旧边）

```text
imgui_backend -> editor_widgets -> editor_ui -> editor_framework -> editor_panels -> editor_app
                  （editor_ui PUBLIC 依赖 editor_widgets——旧边）
```

### 3.2 目标（P2 完成后）

```text
editor_app
  -> editor_tools
  -> editor_widgets      （新边：widgets -> editor_ui）
  -> editor_framework
  -> editor_ui
  -> imgui_theme
  -> imgui_backend
  -> lower engine layers
```

关键反转：`editor_ui -> editor_widgets`（旧）翻转为 `editor_widgets -> editor_ui`（新）。

### 3.3 步骤

1. 删 `editor_ui -> editor_widgets` 旧边（`editor_ui/CMakeLists.txt` 去掉 PUBLIC 依赖 `duct_editor_widgets`）。
2. 连 `editor_widgets -> editor_ui` 新边（`editor_widgets/CMakeLists.txt` 加依赖 `duct_editor_ui`）。
3. property widget 等归属迁移到正确层（按 §20.3 目标依赖图）。
4. 每步 `archmap check` → `archmap generate` → `archmap check --generated`。
5. `git diff --check` 干净。

> 风险提示：现存 `editor_widgets` 几乎为空（21 LOC 占位），旧边尚不是已存在的环。
> 但若直接按目标方向连边而不先解旧边，会形成 `editor_widgets <-> editor_ui` 环。必须先删旧边再连新边。

---

## 4. 目标依赖（P2 完成后，plan §20.3）

> 下图是 **P2 迁移完成后的目标 end-state**（所有 PR 合入后），不是 PR2 独自产出的结果。
> 标注各边的 owning PR，避免 PR2 执行者误建其它 PR 的边：

```text
duct_imgui_theme                                        （PR 3 建）
  depends: duct_core, imgui

duct_editor_ui
  depends: duct_core, duct_imgui_theme                   （duct_imgui_theme 边由 PR 3 连；PR 2 只删 editor_ui->editor_widgets 旧边）

duct_editor_framework
  depends: duct_core, duct_editor_ui, duct_ecs, duct_scene
  private: imgui（仅 ViewportPanel.cpp 画 immediate UI）, duct_camera, duct_serialization, duct_resource
  forbidden: duct_imgui_backend（target 与 header 都禁）, duct_application
  note: duct_editor_ui 边是 PR 2 的新边（P2 翻转后 framework 依赖 ui）

duct_editor_widgets
  depends: duct_core, duct_imgui_theme, duct_editor_ui, duct_editor_framework, imgui
  private optional: ImGuizmo, ImViewGizmo, ImPlot（PR 9 引入）
  note: editor_widgets -> editor_ui 是 PR 2 的新边（翻转）；imgui_theme 边由 PR 3 连

duct_editor_panels
  depends: duct_editor_framework, duct_editor_documents, duct_camera, duct_scene, duct_ecs, duct_core
  note: duct_editor_documents 边由 **PR 1** 连（PR 1 建 documents target + panels 依赖）；
        PR 2 不碰此边——若 PR 2 先于 PR 1 合入，panels 暂不加 documents 依赖
```

**PR 2 实际改的边**（只有这三条）：
1. 删 `editor_ui -> editor_widgets`（旧边）
2. 连 `editor_widgets -> editor_ui`（新边）
3. framework 新增 `EditorTextureId` + `ViewportPanel` 改签名（backend 类型解耦，不改 CMake 依赖边）

其余边（`imgui_theme` / `documents` / `tools` 等）由各自 PR 连，PR 2 不碰。

---

## 5. 验收清单（plan §25 PR 2 gate）

- [ ] `ViewportPanel::Draw` 改吃 `EditorTextureId`，`viewport_panel.h` 不再 include `imgui_backend` header。
- [ ] `editor_framework` 不 include `duct_imgui_backend` header。
- [ ] `editor_framework` 不依赖 `duct_imgui_backend` target（可 PRIVATE 依赖 imgui 本体）。
- [ ] `editor_ui -> editor_widgets` 旧边已删。
- [ ] `editor_widgets -> editor_ui` 新边已连。
- [ ] `archmap check` + `archmap generate` + `archmap check --generated` 全绿，无反向依赖、无环。
- [ ] `git diff --check` 干净。
- [ ] `editor_ui` 仍不依赖 ECS/Scene。
- [ ] watchdog 包裹的 `ctest --preset debug-nmake-no-benchmark` 全绿。
- [ ] editor 行为等价（viewport 显示 / hierarchy / inspector 不回归）。

---

## 6. 反捷径护栏（本 PR 专属）

1. **不许用方案 C（让 framework 显式依赖 imgui_backend）。** 那会把 backend 类型焊进 framework，
   后续 PR 5 registry / PR 4 EditorHost 都会继承这个污染。必须用方案 B 的 opaque `EditorTextureId`。
2. **不许先连新边再删旧边。** 顺序必须是先删 `editor_ui -> editor_widgets` 旧边、再连 `editor_widgets -> editor_ui` 新边。
   反过来会瞬间成环，archmap check 直接红。
3. **不许混淆 ImGui 本体与 imgui_backend target。** framework PRIVATE 依赖 `imgui`（画 immediate UI）是允许的；
   依赖 `duct_imgui_backend`（target）是禁止的。两者分别表述，不能因为"framework 还在调 ImGui::Begin"就让它依赖 backend target。
4. **不许跳过 archmap 验证。** 每个依赖边改动都要跑 `archmap check` + `generate` + `check --generated`，
   不能只靠"编译过了"判断——transitive 依赖可能掩盖反向依赖。
5. **不许在本 PR 扩大范围到 panel registry / theme。** 本 PR 是纯 re-layering，功能面留给各自 PR。

---

## 7. 完成定义（DoD）

1. `ViewportPanel` backend 类型耦合已解，framework 不见 `imgui_backend` header/target。
2. `editor_widgets -> editor_ui` 方向已建立，旧反向边已删，无环。
3. archmap 三步全绿，`git diff --check` 干净。
4. editor 行为等价，测试全绿。
5. §5 验收清单全绿。
6. 后续提示：PR 9 在 `duct_editor_widgets` 引入 ImGuizmo adapter 时，依赖方向已就位。
