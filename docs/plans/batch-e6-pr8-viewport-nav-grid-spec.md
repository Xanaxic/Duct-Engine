<!-- markdownlint-configure-file {"MD024": false, "MD031": false, "MD032": false, "MD036": false, "MD040": false, "MD060": false} -->

# batch-e6-pr8 — E6.6 ViewportNavigationTool + E6.7 ViewportOverlay Grid（可执行 spec）

> 文档性质：可分发给次级模型执行的任务计划（execution spec）。
> 创建日期：2026-06-23
> 上游：`docs/plans/batch-e6-editor-platform-foundation-plan.md` §13（E6.6）、§14（E6.7）、§21.1（editor_settings.json）、§25 PR 8。
> 本 PR 在 §25 序列里是 **PR 8**，依赖 **PR 7a**（滚轮查询 + chord axis）、**PR 7b**（action map + 默认绑定）、**PR 3**（theme grid 颜色 role）。
> 它实现标准 editor fly camera + grid floor overlay。速率不硬编码，持久化到 `editor_settings.json`。
> **本 PR 做 ViewportNavigationTool + camera tuning 持久化 + grid overlay，不做 mouse picking / selection outline / multi-viewport。**

---

## 0. 范围

### 0.1 范围内

- `EditorViewportCameraState`（瞬时 transform，runtime，不序列化）——保持现状形态。
- `EditorViewportCameraTuning`（用户手感偏好，持久化到 `editor_settings.json`）——新增。
- `ViewportNavigationTool`：RMB fly camera + WASD/QE + Shift boost + RMB+滚轮调速（几何级数，clamp，写回 settings）。
- FOV 由 viewport 滚动条手动调节（UI 控件直接 setter，不入 action map、不占滚轮）。
- `EditorDebugDrawList` + grid overlay pass（XZ floor，major/minor，坐标轴，theme 颜色）。
- `editor_settings.json` 读写（含 camera tuning）。
- 相机 clamp 单测 + 滚轮调速几何级数单测 + tuning round-trip 单测 + grid GPU smoke。

### 0.2 范围外

- ❌ 不做 mouse picking / selection outline——E9（plan §26）。
- ❌ 不做 ImGui Multi-Viewport / detached OS window——E7（§22.8）。
- ❌ 不做 ViewGizmo（viewport 右上角 orientation widget）——那是 PR 9 的 draw-only seam。
- ❌ 不把 FOV 放进 action map / 滚轮——FOV 由 viewport 滚动条手动调（§2.1 / §12 修订）。
- ❌ 不把 camera transform 序列化——camera 是 editor runtime state（§13.5）。
- ❌ 不让 grid 创建 SceneWorld entity / 进 SceneSerializer——grid 是 editor-only visualization（§14.5）。

---

## 1. 执行协议

### 1.1 必读

1. `AGENTS.md` —— Non-Negotiable Rules、Code Conventions。
2. `docs/architecture/CODEBASE_REALITY.md` —— 确认 editor viewport camera / scene renderer 现状。
3. `docs/plans/batch-e6-editor-platform-foundation-plan.md` §13（navigation 全文 + §13.2 state/tuning 分离修订）、
   §14（grid 全文）、§21.1（editor_settings.json）、§22.8（multi-viewport 风险）、§25 PR 8 gate。
4. 现状核对（只读）：
   - `editor-app/app/editor_viewport_camera.h:18`（`EditorViewportCameraState` 当前只有 position/yaw/pitch/fov/near/far，**无** tuning）。
   - `engine/scene_renderer/`（overlay pass 接入点）。
   - `engine/ui/imgui_theme/`（PR 3 的 `GridMinor` / `GridMajor` / `ViewportBg` color role）。
   - PR 7a 的 `Input::GetMouseWheelDelta` + PI-2 修饰键查询。
   - PR 7b 的 action map（`duct.action.viewport.*`）。

### 1.2 完成后报告

- 被改文件清单（navigation tool + camera tuning + grid overlay + editor_settings.json + 测试）。
- 声明：速率不硬编码（tuning 持久化到 editor_settings.json）；FOV 不走滚轮/action map；grid 是 editor-only。
- §7 验收清单逐条勾选。

---

## 2. Camera State 与 Tuning 分离（plan §13.2 修订）

### 2.1 瞬时 transform（runtime，不序列化，保持现状形态）

```cpp
struct EditorViewportCameraState {
    math::float3 position{0.0F, 2.0F, -6.0F};
    float yawRadians = 0.0F;
    float pitchRadians = 0.0F;
    float verticalFovRadians = math::DegreesToRadians(60.0F);  // 由 viewport 滚动条调（非滚轮）
    float nearPlane = 0.1F;
    float farPlane = 1000.0F;
};
```

> 代码现状：当前 `EditorViewportCameraState`（`editor_viewport_camera.h:18`）只有 position/yaw/pitch/fov/near/far，
> **尚无** tuning 字段——它们至今只活在本 plan，navigation tool 未落地。本 PR 是新增 `EditorViewportCameraTuning` 并保持 state 现状形态。

### 2.2 用户手感偏好（持久化到 editor_settings.json）

```cpp
struct EditorViewportCameraTuning {
    float moveSpeed = 5.0F;          // 基础飞行速度；RMB+滚轮实时调并写回 settings
    float boostMultiplier = 4.0F;    // Shift 按住的临时冲刺倍率（与 moveSpeed 独立）
    float mouseSensitivity = 0.0025F;// 转向灵敏度
    float minMoveSpeed = 0.05F;      // 滚轮调速下限
    float maxMoveSpeed = 500.0F;     // 滚轮调速上限
    float speedAdjustFactor = 1.15F; // 每滚轮格的几何乘法因子
};
```

> 调速用**几何级数**而非线性步进：滚轮一格 `moveSpeed *= (dy>0 ? factor : 1/factor)`，再 clamp 到 `[min,max]`。
> 速度跨度大（0.05→500），线性在两端都难用，故用乘法因子。这是 `fovStepRadians` 被 `speedAdjustFactor` 取代、
> 而非改名的原因。FOV 仍可保留独立的线性 step，但那是 viewport 滚动条 UI 的事，不在 camera tuning 里。

### 2.3 与 §6.5.1 的一致性

原 §13.2 把瞬时 transform 与用户手感参数混在一个 struct，且 moveSpeed/boost/sensitivity/fovStep 全是硬编码字面量——
这与 §6.5.1"theme 必须 data-driven token、不能 hardcode"自相矛盾。手感参数比配色更需要用户调，故拆成两结构 + tuning 进 settings。

### 2.4 editor_settings.json 持久化契约（P2 修订：补 schema/path/atomic/recovery）

> 原 spec 只写"持久化到 editor_settings.json + 无文件用默认初值"，没定义 schema/路径/原子写/损坏恢复。
> 落盘就是 public contract，不定义会让执行者各自造格式。

**路径**（与 PR 5b layout.ini / PR 6c user paths 同层，global user；E6 不做 per-project camera tuning）：

```text
<UserConfig>/Duct/Editor/editor_settings.json
```

**Schema v1**：

```json
{
  "version": 1,
  "viewportCamera": {
    "moveSpeed": 5.0,
    "boostMultiplier": 4.0,
    "mouseSensitivity": 0.0025,
    "minMoveSpeed": 0.05,
    "maxMoveSpeed": 500.0,
    "speedAdjustFactor": 1.15
  }
}
```

**Reader/Writer API**（P1 修订：固定 owner，不写"或"）：

```text
Owner: duct_editor_framework（editor_settings 子目录 / namespace，不新建独立 target）。
Public API: LoadEditorSettings / SaveEditorSettingsAtomic。
Persistence scope: global user only in E6（不做 per-project camera tuning）。
```

```cpp
[[nodiscard]] auto LoadEditorSettings(const std::filesystem::path& path)
    -> Result<EditorSettings>;   // 含 EditorViewportCameraTuning + version
[[nodiscard]] auto SaveEditorSettingsAtomic(const EditorSettings& s,
                                             const std::filesystem::path& path)
    -> Result<void>;
```

**处理规则**：

```text
缺字段：用 struct 内置默认初值补齐（不返回 Err）。
旧 version：按 version 升级策略 migrate；无法 migrate 的字段用默认值，写 recovery diagnostic。
多余字段：忽略（forward-compatible），不返回 Err。
corrupted JSON（parse 失败）：返回 Err + diagnostic；调用方回退到全默认 EditorSettings；
  首次写出时产生可见 diagnostic "editor_settings.json 损坏，已用默认值重建"（§18 Recovery）。
无文件（首启）：用全默认 EditorSettings，不报 Err；首次写出时产生 diagnostic "已生成默认 editor_settings.json"。
写回：atomic（临时文件 -> rename），失败返回 Err。
```

**owner 关系**：`editor_settings.json` 是 global user 偏好，不进项目仓库；与 PR 5b layout.ini（dock 状态）、
PR 6c session（per-project）并列，各自独立文件，不混并。camera tuning 在此文件；FOV 不在此文件（per-camera runtime）。

---

## 3. Navigation 行为（plan §13.3）

```text
RMB down inside Viewport        -> enter navigation mode
RMB drag                        -> mouse dx -> yaw, mouse dy -> pitch
RMB + W/S/A/D                   -> move forward/back/left/right
RMB + Q/E                       -> move down/up
RMB + Shift                     -> speed boost（临时冲刺，松开复原）
RMB + Mouse wheel in Viewport   -> 实时调基础 moveSpeed（几何级数，clamp 后写回 editor_settings.json）
RMB up                          -> exit navigation mode
```

> FOV 不再由滚轮调：FOV 改由 viewport 上的滚动条手动调，是 UI 控件直接 setter，
> 不进 navigation tool、不入 action map。滚轮在 RMB 飞行期间专用于调速；非 RMB 时滚轮不被相机消费。

---

## 4. Clamp（plan §13.4）

```text
pitch:        [-89°, +89°]
FOV:          [20°, 90°]            （由 viewport 滚动条调；clamp 仍生效）
nearPlane:    > 0
farPlane:     > nearPlane
moveSpeed:    clamp 到 [tuning.minMoveSpeed, tuning.maxMoveSpeed]，且 finite positive
boostMultiplier: finite，>= 1
```

---

## 5. 规则（plan §13.5）

```text
Camera transform（position/yaw/pitch/fov）是 editor runtime state。
Camera 不进入 SceneWorld。
Camera transform 不序列化。
Camera tuning（moveSpeed/boost/sensitivity 等）是用户偏好，持久化到 editor_settings.json，不硬编码。
滚轮调出的 moveSpeed clamp 后写回 settings；下次启动从 settings 读，无 settings 用内置默认初值。
Navigation 激活时消费对应事件。
ImGui text input 捕获时阻止 navigation。
ViewportPanel rect 是唯一激活区域。
```

---

## 6. Grid Overlay（plan §14，E6.7）

### 6.1 Debug Draw 数据模型

```cpp
struct EditorDebugLineVertex {
    math::float3 position;
    math::float4 color;
};

class EditorDebugDrawList {
public:
    void AddLine(math::float3 a, math::float3 b, math::float4 color);
    void AddGridXZ(float spacing, std::int32_t halfLineCount);
    void Clear();
};
```

### 6.2 推荐渲染路径

```text
Scene geometry pass
Editor overlay grid pass      （用 EditorDebugDrawList）
Tonemap pass
ViewportColor -> ImGui::Image
```

### 6.3 Grid 内容

```text
XZ floor grid / Major / minor lines / World origin highlight / X axis line / Z axis line / Optional small axis marker.
```

### 6.4 Grid 颜色

来自 theme role（PR 3）：`EditorColorRole::GridMinor` / `GridMajor` / `GizmoX` / `GizmoZ`（坐标轴）。

### 6.5 规则

```text
Grid 是 editor-only visualization。
Grid 不创建 SceneWorld entity。
Grid 不进 SceneSerializer。
Grid 颜色来自 theme role。
Overlay path 未来服务 physics collider / light icon / camera frustum / navmesh / selection outline。
```

---

## 7. 验收清单（plan §25 PR 8 gate）

- [ ] `EditorViewportCameraTuning` 已实现，持久化到 `editor_settings.json`。
- [ ] `ViewportNavigationTool` 实现 RMB fly camera + WASD/QE + Shift boost。
- [ ] RMB+滚轮实时调基础 moveSpeed（几何级数，clamp 到 `[min,max]`）。
- [ ] 调出的 moveSpeed 写回 `editor_settings.json`；重启后速度保留。
- [ ] 无 `editor_settings.json` 时用内置默认初值（首启不报 Err，首次写出产生可见 diagnostic）。
- [ ] FOV 由 viewport 滚动条手动调，不走滚轮 / 不入 action map。
- [ ] 相机 clamp 单测绿（pitch / FOV / near / far / moveSpeed / boost）。
- [ ] 滚轮调速几何级数 + clamp 单测绿。
- [ ] `EditorViewportCameraTuning` 经 `editor_settings.json` round-trip（调速→写回→重读）单测绿。
- [ ] grid overlay 产生可见 draw path 的 GPU smoke。
- [ ] grid 颜色来自 theme role（`GridMinor` / `GridMajor`）。
- [ ] grid 不创建 SceneWorld entity / 不进 SceneSerializer。
- [ ] Camera 不进入 SceneWorld / camera transform 不序列化。
- [ ] ImGui text input 捕获时阻止 navigation。
- [ ] **editor_settings.json 契约（§2.4）**：schema v1 + 路径 + atomic write + corrupted/缺字段/旧版本/多余字段 recovery 规则全部落地。
- [ ] **验收命令分两跑**（GPU smoke 不能算进 non-GPU preset 全绿）：
  - [ ] `.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure`（单测全绿）
  - [ ] `.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-vcpkg-gpu --output-on-failure -R <grid_gpu_smoke_name>`（grid GPU smoke 绿）
  - 若 GPU 不可用：必须在报告里列为**未执行项**，不能把 GPU smoke 算绿。

---

## 8. 测试要求（plan §19.1 / §19.3）

> 测试 target：新增 `duct_test_editor_viewport`（覆盖 camera tuning + clamp + 滚轮调速几何级数 +
> editor_settings.json round-trip）。grid overlay GPU smoke 走 GPU 测试 preset（`debug-vcpkg-gpu`），
> 非 GPU 测试不覆盖 draw path。

```text
单测：
  EditorViewportCameraTuning 滚轮调速几何级数 + clamp 到 [min,max]
    dy>0: moveSpeed *= factor -> clamp -> 不超 max
    dy<0: moveSpeed /= factor -> clamp -> 不低于 min
    多格累加 -> 几何级数正确
  camera clamp
    pitch 超出 [-89°,89°] -> clamp
    FOV 超出 [20°,90°] -> clamp
    nearPlane <= 0 -> clamp 到 > 0
    farPlane <= nearPlane -> clamp
    moveSpeed non-finite / <= 0 -> clamp 到 min
  editor_settings.json round-trip
    tuning 写入 -> 读回 -> 字段等值
    无文件 -> 用内置默认初值

GPU smoke：
  grid overlay 产生可见 draw path（EditorDebugDrawList 非空，overlay pass 执行）
```

---

## 9. 反捷径护栏（本 PR 专属）

1. **不许硬编码 moveSpeed / boost / sensitivity。** §13.2 修订：手感参数必须进 `EditorViewportCameraTuning` 并持久化到
   `editor_settings.json`。硬编码与 §6.5.1 "data-driven" 自相矛盾。`RMB+滚轮调出的 moveSpeed` 必须写回 settings。
2. **不许用线性步进修速度。** §13.2：速度跨度 0.05→500，线性在两端难用。必须用几何级数（`*= factor`）+ clamp。
3. **不许让滚轮调 FOV。** §2.1 / §12 修订：FOV 由 viewport 滚动条手动调，不入 action map、不占滚轮。
   滚轮在 RMB 飞行期间专用于调速。混了会让"飞行时调速度"和"调视野"互相抢滚轮。
4. **不许把 camera transform 序列化。** §13.5：camera 是 editor runtime state，不序列化、不进 SceneWorld。
   序列化的是 tuning（用户偏好），不是 transform。
5. **不许让 grid 创建 SceneWorld entity / 进 SceneSerializer。** §14.5：grid 是 editor-only visualization。
   把 grid 塞进 scene 会让 editor-only 对象污染持久化数据。
6. **不许让 grid 颜色散写常量。** §14.5：grid 颜色来自 theme role（PR 3 `GridMinor` / `GridMajor`）。
   散写是 §22.3 主题割裂风险。
7. **不许启用 Multi-Viewport。** §22.8：平台层/RHI 多窗口能力不足，E6 继续关闭 `ViewportsEnable`。

---

## 10. 完成定义（DoD）

1. `ViewportNavigationTool` 落地，RMB fly camera + WASD/QE + Shift boost + RMB+滚轮调速工作。
2. `EditorViewportCameraTuning` 持久化到 `editor_settings.json`，调速重启后保留。
3. FOV 由 viewport 滚动条调，不占滚轮 / 不入 action map。
4. grid overlay 可见，颜色来自 theme role，不污染 scene 持久化。
5. §7 验收清单全绿。
6. 后续提示：PR 9 在此 viewport 基础上接 gizmo + ViewGizmo；E9 接 mouse picking / selection outline；
   E7 接 multi-viewport。
