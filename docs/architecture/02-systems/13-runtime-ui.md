# L9: Runtime UI System (ImGui)

## 职责

提供游戏内用户界面：HUD、菜单、对话框、背包、血条等。**与编辑器共享 ImGui 渲染后端**——即时模式，快速迭代，开发效率优先。

## 依赖

- `03a-rendering-rhi.md` — ImGui 的 Vulkan 后端，UI 作为独立 Render Pass
- `04-ecs.md` — UI 状态通过 ECS Component 管理，ImGui 只负责绘制
- `02-core-foundation.md` — Math（布局计算）、ImGui 后端初始化、字体加载

---

## 设计决策：为什么运行时也用 ImGui

| 考量 | 分析 |
|------|------|
| **开发速度** | 编辑器已用 ImGui，运行时复用同一套代码、同一套 Widget——零学习成本 |
| **性能** | GPU 对 Draw Call 的承载远超一般 UI 复杂度；ImGui 内部已有合批；UI 可先渲染到纹理再叠加 |
| **热重载** | 即时模式天然无状态——修改代码立即生效，无需重建 Widget 树 |
| **动画** | AnimFloat / im-tween 可补充；或 ECS 驱动属性变化 + ImGui 绘制 |
| **规模** | 独立游戏级 UI 复杂度 ImGui 完全胜任。AAA 级再考虑升级 |

**结论**：编辑器 = ImGui，运行时 UI = 同一套 ImGui，分层渲染。独立运行时（无编辑器）时，Runtime UI 自行初始化 ImGui 上下文；仅在编辑器模式下与 Editor 共享上下文。

---

## 架构

```
┌─────────────────────────────────────────────┐
│              ImGui Context                  │
│                                              │
│  编辑器模式：Editor 初始化 ImGui，Runtime UI  │
│  附加到同一上下文                             │
│  独立运行时：Runtime UI 自行初始化 ImGui 上下文 │
│                                              │
│  ┌────────────────┐  ┌───────────────────┐  │
│  │ Editor Layer   │  │ Runtime UI Layer   │  │
│  │ (编辑器面板)    │  │ (HUD/菜单/对话框)   │  │
│  │ [仅编辑器模式]  │  │                    │  │
│  └────────────────┘  └───────────────────┘  │
│                                              │
│          ▼ 合批后渲染到 UI Pass              │
│  ┌──────────────────────────────────────┐   │
│  │   ImGui Vulkan Backend               │   │
│  └──────────────────────────────────────┘   │
└─────────────────────────────────────────────┘
         ⬆ 读写数据
┌─────────────────────────────────────────────┐
│              ECS World                       │
│  UI State (健康状况、道具、对话文本)          │
└─────────────────────────────────────────────┘
```

**核心原则**：ECS 持有数据，ImGui 只负责"画"。数据流：ECS → ImGui 绘制（每帧读最新状态）。ImGui 交互 → 回调 → 写 ECS。

---

## Canvas 概念

虽用 ImGui，仍提供 Canvas 抽象管理不同渲染空间：

| Canvas 类型 | ImGui 实现 |
|------------|-----------|
| **Screen Space** | `ImGui::GetForegroundDrawList()` 直接画 |
| **World Space** | ImGui 不支持。用 Debug Draw 实现 3D 空间 UI |

编辑器 Play Mode 下：Editor UI 简化/隐藏，Runtime UI 全屏。

---

## UI 组件封装

基于 ImGui 封装游戏常用组件——不替换 ImGui，只提供游戏语义的便利函数：

### HUD

```
UI::HealthBar(percent, color)       → ImGui::ProgressBar + 颜色映射
UI::Crosshair(style, size)          → ImDrawList 画十字
UI::Minimap(worldPos, worldSize, rect, entities) → 自绘地图
UI::DamageNumber(worldPos3D, value, color) → 3D→2D 投影 + AnimFloat 飘字
```

### 菜单

```
UI::MainMenu(items)                 → ImGui::BeginMainMenuBar()
UI::SettingsPanel(title, callback)  → ImGui::Begin + 表单控件
UI::DialogBox(title, text, buttons) → ImGui::OpenPopup + BeginPopupModal
```

### 数据驱动

```
UI::InventoryGrid(slots, onSelect, onDrag)  → ImDrawList 网格 + 图标
UI::SkillBar(skills, cooldowns, onUse)       → 图标 + 冷却遮罩
```

---

## 布局辅助

```
UI::SetAnchor(Anchor::TopLeft, offset)
UI::SetAnchor(Anchor::Center)
UI::SetAnchor(Anchor::BottomRight, offset(20,20))

UI::AutoScale(refWidth=1920, refHeight=1080)  // 按设计分辨率缩放
```

---

## UI 动画

ImGui 不提供动画，轻量补充：

```
AnimFloat: 每帧 current = lerp(current, target, 1-exp(-speed*dt))
  - 血条平滑变化、淡入淡出、弹窗弹出

AnimVec2:  位置/大小过渡
FadeInOut: 透明度过渡
SlideIn:   从屏幕外滑入
```

---

## ECS 数据绑定

```cpp
System "RenderHUD":
  healthPct = player.health.current / player.health.max;
  UI::HealthBar(healthPct, color);

  manaPct = player.mana.current / player.mana.max;
  UI::ManaBar(manaPct);

  for (quest in player.questLog.active):
      UI::QuestTrackerEntry(quest);
```

---

## 渲染集成

```
Frame Graph:
  [SceneColor Pass]
  [PostProcess Passes]
  [Runtime UI Pass]          ← ImGui::Render()（始终执行）
  [Editor UI Pass]           ← 编辑器模式条件叠加
  [Final Blit]
```

---

## 与脚本交互

```lua
UI.Text("Score: " .. Game.score)
if UI.Button("Attack", 200, 50) then DoAttack() end
UI.HealthBar(function() return player.hp / player.maxHp end)
```

---

## 后续升级路径

若将来 UI 复杂度超出 ImGui 能力范围：
1. 当前 ImGui 方案保留做原型/Debug UI
2. 新增保留模式 UI（原设计文档的保留模式方案）
3. 两者共存——游戏逻辑不感知渲染后端

---

## 被依赖

- `11-editor.md` — 编辑器模式下共享 ImGui 上下文（仅 ImGui 上下文级别，非模块依赖）
- `10-scripting.md` — 脚本驱动 UI
- `27-localization.md` — 本地化文本
