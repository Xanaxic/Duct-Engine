<!-- markdownlint-configure-file {"MD024": false, "MD031": false, "MD032": false, "MD036": false, "MD040": false, "MD060": false} -->

# batch-e6-pr7a — 平台输入前置 PI-1/PI-2/PI-3 + InputChord 文本契约（可执行 spec）

> 文档性质：可分发给次级模型执行的任务计划（execution spec）。
> 创建日期：2026-06-23
> 上游：`docs/plans/batch-e6-editor-platform-foundation-plan.md` §12.0（平台输入前置）、§12.3（InputChord）、§12.3b（文本契约）、§25 PR 7a。
> 本 PR 在 §25 序列里是 **PR 7a**，不依赖任何其它 PR（与 PR 1–6 并行；是输入系统的地基，比 editor action map 低一层）。
> 它补上 `platform::Input` 尚不存在的查询能力 + 扩展 `InputChord` 以承载轴触发/前置按住 + 实现 chord 文本 round-trip。
> **本 PR 只动 platform 输入层 + framework chord 数据结构 + 文本 format/parse，不实现 action map / binding registry / context stack（PR 7b）。**

---

## 0. 范围

### 0.1 范围内

- **PI-1**：`platform::Input` 增加每帧滚轮累计（`BeginFrame` 清零，`ApplyEvent` 累加 `MouseWheelData.dy/dx`）+ `GetMouseWheelDelta()` 查询。
- **PI-2**：`platform::Input` 暴露修饰键状态查询（Ctrl/Alt/Shift/Cmd 是否按住）；editor 层据此构造 `EditorModifierMask`。
- **PI-3**：`InputChord` 扩展——新增 `InputTriggerKind`（Key/MouseButton/Axis）+ `InputAxisSource`（MouseWheelY/X）+ `heldMouseButton`（前置按住）。
- **§12.3b**：`FormatChord(chord) -> Result<std::string>` / `ParseChord(text) -> Result<InputChord>` 双向文本契约。
- 平台输入单测 + chord round-trip 单测。

### 0.2 范围外

- ❌ 不实现 `EditorActionRegistry` / `EditorBindingRegistry` / `EditorInputSystem` / context stack——那是 PR 7b。
- ❌ 不读写 `keymap.json` 文件——§12.7 推迟 seam；本 PR 只做 chord 数据契约 + 文本 round-trip。
- ❌ 不实现可编辑快捷键 UI / action→bindings 反查 / override 分层 / 冲突报告——§12.7 推迟。
- ❌ 不接 viewport navigation / gizmo——那是 PR 8 / PR 9。
- ❌ 不改 ImGui backend 的事件路由——本 PR 只补 platform 层查询能力 + framework chord 数据结构。

---

## 1. 执行协议

### 1.1 必读

1. `AGENTS.md` —— Non-Negotiable Rules、Code Conventions（namespace `duct::platform` / `duct::editor_framework`）。
2. `docs/architecture/CODEBASE_REALITY.md` —— 确认 platform input 现状。
3. `docs/plans/batch-e6-editor-platform-foundation-plan.md` §12.0（PI-1/PI-2/PI-3 全文）、§12.3（InputChord 修订）、
   §12.3b（文本契约）、§12.7（推迟 seam 边界）、§22.10（跳过前置的后果）、§25 PR 7a gate。
4. 现状核对（只读，逐一确认缺口）：
   - `engine/platform/event.h`（`MouseWheelData{dx,dy}` :61；`KeyData.mods` :44 带 SDL modifier bitmask）。
   - `engine/platform/input.h`（`Input` 类当前只暴露 key/mouse button/pos/delta；**无**滚轮累计；**无**修饰键查询；
     `MouseButton` 从 `Left = 1` 起无 0 哨兵 :93-99；`KeyCode::Unknown = 0` 存在 :14）。
   - `engine/ui/editor_framework/`（确认无现成 InputChord）。

### 1.2 完成后报告

- 被改文件清单（platform input + framework chord + 测试）。
- 声明：PI-1/PI-2/PI-3 缺口已补；chord 文本 round-trip 已落地；未实现 action map / keymap.json IO。
- §6 验收清单逐条勾选。

---

## 2. PI-1 滚轮 per-frame 查询（plan §12.0）

### 2.1 现状缺口

`event.h:61` 有 `MouseWheelData{dx,dy}` 事件，但 `Input` 类只暴露 key/mouse button/pos/delta，
没有把滚轮累计成 per-frame 可查状态。

### 2.2 动作

```cpp
namespace duct::platform {

class Input {
public:
    // 每帧开始清零
    void BeginFrame();
    // ApplyEvent 累加 MouseWheelData.dy/dx
    void ApplyEvent(const Event& event);

    // 新增：查询本帧滚轮增量
    [[nodiscard]] auto GetMouseWheelDelta() const noexcept -> float;  // dy
    [[nodiscard]] auto GetMouseWheelDeltaX() const noexcept -> float; // dx（若需要）
    // ...
};

} // namespace duct::platform
```

这是滚轮类 action（§12.4 RMB+WheelY 调速、§13.3 滚轮行为）的硬前置。

---

## 3. PI-2 修饰键查询 + 鼠标 button 边沿查询（plan §12.0，P0 修订：补鼠标边沿）

### 3.1 现状缺口

`event.h:44` `KeyData.mods` 带 SDL modifier bitmask，但 `Input` 没有修饰键查询接口。
且 `Input` 已有 `IsKeyDown` / `WasKeyPressed` / `WasKeyReleased`（键盘有边沿），但鼠标只有 `IsMouseButtonDown`，
**没有** `WasMouseButtonPressed` / `WasMouseButtonReleased`。PR 7b `EditorActionState` 要输出 pressed/released，
`InputChord` 支持 `MouseButton` trigger（RMB trigger、gizmo capture、tool activation），鼠标边沿缺数据源。

### 3.2 动作

```cpp
namespace duct::platform {

class Input {
public:
    // 新增：修饰键状态查询（是否当前按住）
    [[nodiscard]] auto IsCtrlDown() const noexcept -> bool;
    [[nodiscard]] auto IsShiftDown() const noexcept -> bool;
    [[nodiscard]] auto IsAltDown() const noexcept -> bool;
    // [[nodiscard]] auto IsCmdDown() const noexcept -> bool;  // macOS super，Windows/Linux 按需

    // 新增：鼠标 button 边沿查询（与键盘 WasKeyPressed/WasKeyReleased 同构）。
    // BeginFrame 记录上一帧 button 状态，ApplyEvent 更新当前状态，Was* 查帧间边沿。
    [[nodiscard]] auto WasMouseButtonPressed(MouseButton button) const noexcept -> bool;
    [[nodiscard]] auto WasMouseButtonReleased(MouseButton button) const noexcept -> bool;
    // ...
};

} // namespace duct::platform
```

editor 层据此构造 `EditorModifierMask`（Ctrl/Alt/Shift 是否按住），boost（Shift held）依赖它。
鼠标边沿供 PR 7b `EditorActionState.pressed/released` 的 MouseButton trigger 用。

### 3.3 EditorModifierMask 定义（本 PR 落地，InputChord 依赖它）

> `InputChord.modifiers`（§4.2）引用 `EditorModifierMask`，本 PR 必须定义它，否则 chord 编译不过。
> 它是 editor 对 SDL modifier bitmask 的抽象（plan §12.6 "SDL modifier bit 包装成 editor modifier abstraction"），
> 归属 `duct_editor_framework`（与 `InputChord` 同层，§5.1 `FormatChord` 也在 editor_framework namespace）。

```cpp
namespace duct::editor_framework {

// Editor 修饰键抽象：包装 platform::Input 的修饰键查询（PI-2），与 SDL modifier bitmask 解耦。
// InputChord.modifiers 用此类型；binding 解析时由 MakeEditorModifierMask(input) 构造当前状态。
struct EditorModifierMask {
    bool ctrl = false;
    bool shift = false;
    bool alt = false;
    // bool cmd = false;  // macOS super，Windows/Linux 按需（PI-2 查询按需补 IsCmdDown）

    [[nodiscard]] auto operator==(const EditorModifierMask&) const -> bool = default;
};

// 从 platform::Input 的修饰键查询（PI-2）构造当前修饰键状态。
[[nodiscard]] auto MakeEditorModifierMask(const platform::Input& input) noexcept -> EditorModifierMask;

} // namespace duct::editor_framework
```

落点：`engine/ui/editor_framework/editor_modifier_mask.h`（新增）。

---

## 4. PI-3 InputChord 扩展（plan §12.3 修订）

### 4.1 现状缺口

原 chord 只有 key + mouseButton + modifiers + requiresMouseInsideViewport，
无法表达"滚轮轴触发"，也无法表达"RMB 须按住"（RMB+W / RMB+Shift / RMB+WheelY 全需要后者）。

### 4.2 修订

```cpp
// 触发源：一个 chord 由恰好一种触发源激活。
enum class InputTriggerKind {
    Key,          // 键盘键按下
    MouseButton,  // 鼠标键按下
    Axis,         // 轴运动（如滚轮 dy）——配合 EditorActionKind::Axis
};

enum class InputAxisSource {
    None,
    MouseWheelY,  // 滚轮纵向（adjust_speed 用）
    MouseWheelX,
};

struct InputChord {
    InputTriggerKind trigger = InputTriggerKind::Key;

    // trigger==Key 时有效；Unknown=0 表示未设置。
    platform::KeyCode key = platform::KeyCode::Unknown;
    // trigger==MouseButton 时有效。用 optional 显式表达"不涉及鼠标键"（MouseButton 无 0 哨兵，:93-99）。
    std::optional<platform::MouseButton> mouseButton;
    // trigger==Axis 时有效；None 表示未设置。
    InputAxisSource axis = InputAxisSource::None;

    // 前置按住键（gate）：必须按住才使该 chord 生效，但它本身不是被触发源。
    // RMB+W：trigger=Key(W) + heldMouseButton=Right；RMB+WheelY：trigger=Axis(MouseWheelY) + heldMouseButton=Right。
    std::optional<platform::MouseButton> heldMouseButton;

    EditorModifierMask modifiers = {};
    bool requiresMouseInsideViewport = false;
};
```

> 拆出 `trigger`（被触发源：键/鼠标键/轴，三选一）与 `heldMouseButton`（前置按住，可选）的原因：
> RMB+W 里被触发的是 W、RMB 是前置，二者语义不同，混在一个字段会让 Resolve 无法区分"按下 RMB"和"按住 RMB 再按 W"。

---

## 5. §12.3b InputChord 文本序列化契约（E6 必做的 foundation seam）

> E6 **不**实现 keymap.json 文件 IO / 可编辑 UI / 反查 / override / 冲突报告（§12.7 推迟）。
> 但 chord ↔ 文本的双向 format/parse **必须在 E6 做**：它是唯一一个"不先做就会逼着未来重写 chord + binding API"的项。
> 一旦 binding 层定型而 chord 无法 round-trip 到 `"Ctrl+Shift+W"`，加 keymap.json 时整个输入数据结构要返工。

### 5.1 API

```cpp
namespace duct::editor_framework {

// chord <-> 稳定文本（keymap.json 的 value 形态）。E6 实现 + 测，但 E6 不读写 keymap 文件。
[[nodiscard]] auto FormatChord(const InputChord& chord) -> Result<std::string>;
[[nodiscard]] auto ParseChord(std::string_view text) -> Result<InputChord>;

} // namespace duct::editor_framework
```

### 5.2 文本语法（稳定契约）

```text
修饰键前缀 + 前置按住 + 触发源，"+" 分隔，大小写规范化。
  "Ctrl+S"               trigger=Key(S), mods=Ctrl
  "RMB+W"                trigger=Key(W), heldMouseButton=Right
  "RMB+Shift+W"          trigger=Key(W), heldMouseButton=Right, mods=Shift
  "RMB+WheelY"           trigger=Axis(MouseWheelY), heldMouseButton=Right
```

### 5.3 错误处理

解析失败（未知 token / 触发源缺失 / 多触发源）返回 `Err`，**不静默降级**（no-silent-fallback）。

### 5.4 特殊形态说明

`RMB+Shift`（speed_boost）：boost 是"按住 RMB 飞行期间按住 Shift 即冲刺"，是持续状态而非离散触发。
它由 ViewportNavigationTool 直接查 modifier 状态实现（§13.3，PR 8），不必塞进离散 chord 触发模型。
§12.4 列它只为表达默认手势，绑定层可建模为 `EditorActionKind::Continuous` + heldMouseButton=Right + mods=Shift
（trigger 取该 Continuous 的代表键）。实现细节在 PR 8；本 PR 只钉文本契约。

---

## 6. 验收清单（plan §25 PR 7a gate）

- [ ] PI-1：`Input::GetMouseWheelDelta()` 已实现；`BeginFrame` 清零 + `ApplyEvent` 累加。
- [ ] PI-2：`Input::IsCtrlDown/IsShiftDown/IsAltDown` 已实现。
- [ ] PI-3：`InputChord` 已扩展 `InputTriggerKind` / `InputAxisSource` / `heldMouseButton`。
- [ ] §12.3b：`FormatChord` / `ParseChord` 已实现。
- [ ] chord round-trip：默认绑定全集 format→parse→format 等值。
- [ ] `"RMB+WheelY"` / `"Ctrl+Shift+W"` 等代表样例双向正确。
- [ ] 非法文本（未知 token / 触发源缺失 / 多触发源）返回 `Err`。
- [ ] platform input 单测覆盖滚轮累计清零/多事件累加 + 修饰键 down/up（PI-1/PI-2）。
- [ ] 未实现 action map / binding registry / keymap.json IO（§12.7 推迟）。
- [ ] watchdog 包裹的 `ctest --preset debug-nmake-no-benchmark` 全绿。

---

## 7. 测试要求（plan §19.1）

> 测试 target：扩展现有 `duct_test_platform`（或等价 platform input 测试 target）覆盖 PI-1/PI-2；
> `duct_test_editor_framework` 覆盖 chord round-trip（`FormatChord`/`ParseChord` 在 editor_framework namespace）。
> 若 platform 无现成测试 target，新增 `duct_test_platform_input`。

```text
platform input 单测（PI-1/PI-2）：
  Input BeginFrame -> 滚轮 delta 清零
  ApplyEvent(MouseWheelData{0, +2}) -> GetMouseWheelDelta() == +2
  ApplyEvent 多事件累加 -> delta == sum
  下一帧 BeginFrame -> 清零
  IsCtrlDown/IsShiftDown/IsAltDown：按下事件后 true，松开后 false

InputChord 文本 round-trip（§12.3b）：
  默认绑定全集（§12.4）format -> parse -> format 等值
  "Ctrl+S"               <-> trigger=Key(S), mods=Ctrl
  "RMB+W"                <-> trigger=Key(W), heldMouseButton=Right
  "RMB+Shift+W"          <-> trigger=Key(W), heldMouseButton=Right, mods=Shift
  "RMB+WheelY"           <-> trigger=Axis(MouseWheelY), heldMouseButton=Right
  非法文本 -> ParseChord 返回 Err（不静默降级）：
    未知 token（"Foo+S"）
    触发源缺失（"Ctrl+"）
    多触发源（"S+WheelY" —— 一个 chord 只允许一种触发源）
```

---

## 8. 反捷径护栏（本 PR 专属）

1. **不许跳过 PI-1/PI-2 直接做 action map。** §12.4 RMB+WheelY 调速、§13.3 滚轮行为、任何 Axis action
   都拿不到滚轮量；§12.6 modifier 抽象、boost 都拿不到修饰键状态。跳过 = PR 7b / PR 8 踩空。
2. **不许把 `heldMouseButton` 塞回 `mouseButton` 兼任。** §12.3 PI-3 修订：RMB+W 里被触发的是 W、RMB 是前置，
   混在一个字段会让 Resolve 无法区分"按下 RMB"和"按住 RMB 再按 W"。必须拆 `trigger` + `heldMouseButton`。
3. **不许让 `ParseChord` 静默降级。** 未知 token / 触发源缺失 / 多触发源必须返回 `Err`。
   静默降级会让 keymap.json 写错时悄悄丢失绑定，排查困难。
4. **不许在本 PR 做 keymap.json IO / 可编辑快捷键。** §12.7 明确推迟：它们是纯加法 feature，
   不动 chord / binding 数据结构。现在做会把 feature 当 foundation 顶进里程碑（AGENTS.md 第 4 条）。
   本 PR 只交付"chord 数据契约 + 文本 round-trip"，这是零返工地基。
5. **不许用 `MouseButton` 默认 `{}` 当"无鼠标键"。** `platform::MouseButton` 从 `Left = 1` 起无 0 哨兵，
   默认 `{}` 落到 0 这个隐式非法值。用 `std::optional<MouseButton>` 显式表达。

---

## 9. 完成定义（DoD）

1. PI-1/PI-2/PI-3 缺口已补，platform input 查询能力齐全。
2. `InputChord` 已扩展轴触发 + 前置按住。
3. `FormatChord` / `ParseChord` round-trip 正确，非法文本返回 Err。
4. §6 验收清单全绿。
5. 后续提示：PR 7b 在此 chord 契约上交付 action registry + binding registry + 内置默认绑定 + 解析；
   PR 8 用 PI-1 滚轮查询 + chord axis 实现 RMB+WheelY 调速。
