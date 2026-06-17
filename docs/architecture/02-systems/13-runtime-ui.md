---
id: runtime-ui
layer: 9
title: Runtime UI
status: planned
group: runtime
cmake_targets: []
depends_on: [rendering-rhi, ecs]
standards:
  layer-discipline: implements
  result-error-handling: implements
  stable-guid-identity: n/a
  versioned-persistent-format: n/a
  components-pure-data: n/a
---

# L9: Runtime UI System (ImGui)

## 职责

提供游戏内用户界面：HUD、菜单、对话框、背包、血条等。**与编辑器共享 ImGui 渲染后端**——即时模式，快速迭代，开发效率优先。

Runtime UI 是游戏与玩家之间的"视觉语言层"。它不仅负责呈现数据（血量、弹药、任务），还承载游戏的"手感"——动画曲线、颜色渐变、布局响应、字体可读性——这些细节决定了产品的品质感。本模块的设计必须在即时模式的开发效率与产品级 UI 体验之间找到平衡点。

## 依赖

- `03a-rendering-rhi.md` — ImGui 的 Vulkan 后端，UI 作为独立 Render Pass；UI 渲染管线集成到 Frame Graph
- `04-ecs.md` — UI 状态通过 ECS Component 管理，ImGui 只负责绘制；数据绑定走 ECS Query
- `02-core-foundation.md` — Math（布局计算）、ImGui 后端初始化、字体加载、CVar（UI 调试开关）
- `01-platform.md` — 输入事件（ImGui 通过 EventBus 优先消费）、窗口尺寸（DPI 感知布局）、剪贴板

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

### Screen-Space Canvas 细节

Screen-Space Canvas 支持多个层叠绘制层（Layer），通过 `ImDrawList` 通道分割实现分图层渲染：

| Layer | 优先级 | 典型内容 |
|-------|--------|---------|
| **Background** | 0 | 全屏模糊、暗角、背景渐变 |
| **WorldOverlay** | 1 | 3D→2D 投影元素（名字板、伤害数字） |
| **HUD** | 2 | 血条、准星、小地图、弹药 |
| **Menu** | 3 | 主菜单、设置、背包界面 |
| **Modal** | 4 | 对话框、确认弹窗、工具提示 |
| **Debug** | 5 | FPS 计数器、CVar 控制台、性能图表 |

每一层可以用独立的 `ImDrawList` 或 `ImGui::Begin()` 窗口承载，Layer 机制保证渲染覆盖顺序。Debug 层在 CVar `ui.show_debug_overlay` 为 true 时绘制，Release 构建中完全编译排除。

### World-Space Canvas 策略

3D 空间 UI（如浮在 NPC 头顶的名字、可交互物体的提示图标）不在 ImGui 中实现。替代方案：

1. **Debug Draw**：简单的线段/圆形/文字，通过 Debug Draw 管线渲染
2. **Billboard Quad**：带纹理的面片，由 ECS 的 `UIBillboardComponent` 驱动，走场景渲染管线
3. **Render-to-Texture**：复杂 UI（如全息投影面板）先渲染到离屏纹理，再贴在 3D 面片上

World-Space 元素用 `WorldToScreenProjection(camera, worldPos)` 映射到 2D 坐标后，可以混入 Screen-Space Canvas 的 WorldOverlay 层。

---

## 模块划分

### 1. Font System

文字渲染是 UI 系统最基础的子系统。本模块在 ImGui 字体图集之上构建多层抽象：多字体回退链、SDF 渲染、动态图集增长、样式管理。

#### 多字体回退链（Font Fallback Chain）

游戏 UI 需要同时显示拉丁字符、CJK 表意文字、emoji 及其他 Unicode 区段。单字体无法覆盖全部，必须建立回退链：

```
字体查询流程:
  1. Primary Font（基础 UI 字体，如 Inter/Noto Sans，覆盖 Latin-1）
  2. CJK Fallback（如 Noto Sans SC，覆盖中文简体）
  3. CJK Fallback（如 Noto Sans JP，覆盖日文）
  4. Emoji Fallback（如 Noto Color Emoji / Segoe UI Emoji）
  5. Symbol Fallback（如 FontAwesome / Material Icons，图标字体）
  6. Last Resort（如 Noto Sans，覆盖剩余 Unicode 区段）

ImGui 内部机制:
  - 通过 ImFontAtlas::AddFontFromFileTTF() 加载多个字体
  - ImFontConfig::GlyphOffset / MergeMode 控制字符合并
  - 查询时遍历 ImFont* 列表，找到首个包含目标 glyph 的字体
```

**配置示例**（`ui_fonts.toml`）：

```toml
[font.fallback_chain]
primary = "assets/fonts/Inter-Regular.ttf"
size = 16.0
oversample_h = 2
oversample_v = 2

[[font.fallback_chain.cjk]]
path = "assets/fonts/NotoSansSC-Regular.ttf"
ranges = ["CJK_Unified_Ideographs", "CJK_Extension_A"]
size_scale = 1.0  # 与 primary 相同字号

[[font.fallback_chain.emoji]]
path = "assets/fonts/NotoColorEmoji.ttf"
ranges = ["Emoticons", "Dingbats"]
size_scale = 1.0

[[font.fallback_chain.icons]]
path = "assets/fonts/fa-solid-900.ttf"
ranges = ["0xE000-0xF8FF"]  # Private Use Area for icon glyphs
size_scale = 1.0
```

#### SDF 字体渲染

Signed-Distance-Field（有符号距离场）字体是产品级 UI 的标准方案：

| 特性 | SDF 字体 | 传统位图字体 |
|------|----------|------------|
| **缩放质量** | 任意缩放无锯齿 | 放大后模糊/像素化 |
| **内存占用** | 单一大图（~512-1024）存所有字号 | 每字号需要独立图集 |
| **特效支持** | 原生支持描边、投影、发光 | 需额外 passes |
| **渲染开销** | 一次 sample，shader 内计算 | 直接采样，更简单 |
| **构建成本** | 需要预生成 SDF 纹理 | 即时栅格化 |

```cpp
// SDF 字体加载
ImFontConfig cfg;
cfg.FontBuilderFlags = ImGuiFreeTypeBuilderFlags_ForceAutoHint;
// 生成 SDF 数据（需要 FreeType 后端）
cfg.RasterizerMultiply = 1.0f;           // SDF 对比度
cfg.GlyphOffset = ImVec2(0, 1);          // SDF 微调偏移

auto* sdfFont = atlas.AddFontFromFileTTF(
    "assets/fonts/Inter-Bold.ttf",
    64.0f,  // SDF 源分辨率（高分辨率生成，小分辨率渲染）
    &cfg
);
```

**SDF Shader 修改**：ImGui 默认 shader 只做纹理采样。启用 SDF 后需替换 fragment shader：

```glsl
// SDF 采样逻辑（内置于 imgui SDF 分支或自行 patch）
float distance = texture(u_tex, uv).r;  // R 通道存储距离值
float alpha = smoothstep(threshold - smoothing, threshold + smoothing, distance);
// 描边：在更低阈值处采样另一种颜色
float outline = smoothstep(outlineThreshold - smoothing, outlineThreshold + smoothing, distance);
outputColor = mix(outlineColor, textColor, alpha);
```

#### 动态字体图集

ImGui 默认字体图集在启动时构建。对于 CJK 文本，预加载全部字符会导致图集过大（数 MB）。动态图集方案在运行时按需添加 glyph：

```
DynamicFontAtlas 状态机:
  [Initial] → 加载 primary + 常用 CJK（~3000 字符）
      ↓
  [Active] → 每帧检查未命中 glyph
      ↓ glyph 缺失
  [Expanding] → 锁定增量区 → 栅格化缺失 glyph → 上传纹理
      ↓ 完成
  [Active] → 继续接受新请求

图集增长策略:
  - 初始大小: 2048×2048 RGBA
  - 增长到 4096×4096 后不再扩大
  - 超出后: 创建第二张图集纹理（ImGui 支持多纹理）
  - 每帧最大新增 glyph 数: 50（防止卡帧）
  - 异步栅格化: 在 Job 线程做 FreeType 渲染，主线程仅上传
```

**配置参数**：

| CVar | 默认值 | 说明 |
|------|--------|------|
| `ui.font.atlas_size` | 2048 | 初始图集尺寸 |
| `ui.font.atlas_max_size` | 4096 | 最大图集尺寸 |
| `ui.font.glyphs_per_frame` | 50 | 每帧最大新增 glyph |
| `ui.font.async_raster` | true | 异步栅格化开关 |

#### 字体样式管理

游戏 UI 通常需要有限字体样式集，通过预定义 Semantic Font（语义字体）管理：

```cpp
enum class UIFontStyle {
    // 语义字体 — 不绑定具体字体文件
    Body,              // 正文：15px Regular
    BodySmall,         // 小正文：12px Regular
    Heading,           // 标题：24px Bold
    HeadingLarge,      // 大标题：36px Bold
    Monospace,         // 等宽：14px（控制台、数值显示）
    DamageNumber,      // 伤害数字：28px Bold + Outline
    DialogText,        // 对话文本：18px Regular
    HUDNumber,         // HUD 数值：32px Bold（弹药、得分）
    ButtonLabel,       // 按钮标签：16px Medium
    Tooltip,           // 工具提示：13px Regular
};

// 获取字体
ImFont* font = UIFontManager::Get(ui::UIFontStyle::Body);
```

每个 `UIFontStyle` 内部映射到字体回退链，包含实际字号、粗细、SDF 参数。样式配置热重载：修改 TOML → 重建图集 → 界面即时刷新。

---

### 2. Layout System

布局系统是 Runtime UI 在 ImGui 即时模式基础上的主要增强层——ImGui 本身不做自动布局，所有位置手动指定。

#### Anchor-based 布局

提供锚点系统，让 UI 元素相对于屏幕或父区域定位：

| 锚点 | 坐标基准 | 示例用途 |
|------|---------|---------|
| `TopLeft` | 左上角 | HUD 血条（左上固定） |
| `TopCenter` | 顶部居中 | 得分、回合提示 |
| `TopRight` | 右上角 | 小地图、弹药数 |
| `CenterLeft` | 左侧居中 | 竖排技能栏 |
| `Center` | 屏幕正中心 | 准星 |
| `CenterRight` | 右侧居中 | 竖排 Buff 列表 |
| `BottomLeft` | 左下角 | 聊天框 |
| `BottomCenter` | 底部居中 | 技能冷却条 |
| `BottomRight` | 右下角 | 操作提示 |
| `Stretch` | 拉伸填充父区域 | 全屏菜单背景 |
| `Custom` | 自定义锚点比例 (0-1, 0-1) | 灵活定位 |

```cpp
// 布局声明示例
UI::SetAnchor(Anchor::TopLeft, offset(20, 20))
UI::SetAnchor(Anchor::BottomRight, offset(-20, -20))
UI::SetAnchor(Anchor::Center)

// Relative positioning — 相对于上一元素的相对偏移
UI::SetAnchor(Anchor::Relative, offset(0, 30))  // 在上一个 widget 下方 30px

// 锚点矩形约束
UI::SetBounds(minSize(100, 50), maxSize(1920, 1080));
```

**实现细节**：锚点系统在 ImGui 底层是 `ImGui::SetCursorPos()` 的封装。`UI::SetAnchor()` 计算当前 `ImGuiWindow` 内的光标位置：

```
Anchor 计算逻辑:
  anchorPos = 父区域原点 + 父区域尺寸 * anchor.ratio + anchor.offset
  ImGui::SetCursorPos(anchorPos)
```

#### AutoScale — 分辨率无关缩放

游戏需要适配 720p 到 4K 的各种分辨率。AutoScale 以设计分辨率为基准自动缩放所有 UI：

```
缩放策略:
  1. 基准分辨率: 1920×1080 (RefWidth x RefHeight)
  2. 计算缩放因子:
     scaleX = currentWidth / refWidth
     scaleY = currentHeight / refHeight
     scale = min(scaleX, scaleY)  // 保持宽高比，避免裁剪
  3. ImGui::GetIO().FontGlobalScale = scale  // 统一缩放字体
  4. 所有 SetCursorPos / SetWindowSize 乘以 scale

多分辨率适配策略:
  - 16:9 基准 → 所有 UI 位置按比例缩放
  - 16:10 / 4:3 → HUD 元素沿边缘排布，不会切出屏幕
  - 超宽 21:9 / 32:9 → HUD 锁定在 16:9 安全区内，边缘区域留空
  - 竖屏模式 → 重新布局（通过 event 触发）
```

```cpp
UI::SetDesignResolution(1920, 1080);
UI::AutoScale();   // 每帧开始时调用，设置全局缩放

// 获取缩放后的坐标和尺寸
float scaledX = UI::ScaleX(100);   // 100 → 在当前分辨率下的实际像素
ImVec2 scaledSize = UI::ScaleSize(200, 50);
```

#### 安全区处理（Safe Area）

手机刘海、显示器过扫描、TV overscan 区域不应放置重要 UI：

```
SafeArea 定义:
  outerRect: 完整屏幕（物理像素）
  safeRect: 安全区内（减去刘海、状态栏、导航栏）
  actionSafeRect: UI 交互安全区（更保守，用于按钮）
  titleSafeRect: 文本显示安全区（最保守，用于标题）

检测来源:
  - SDL3: SDL_GetDisplaySafeAreaInsets()
  - 编辑器: 手动配置（模拟不同设备）
  - 桌面平台: 通常 safeRect == outerRect（无边距）
  - 移动平台: 取 OS 报告的 safe area insets

布局约束:
  - HUD 元素必须在 safeRect 内
  - 准星始终居中（无视安全区——这是唯一的例外）
  - 对话框必须在 actionSafeRect 内
  - 全屏背景填充 outerRect
```

```cpp
// 安全区查询
SafeAreaInsets insets = UI::GetSafeAreaInsets();
// insets.left, insets.top, insets.right, insets.bottom (逻辑像素)

// 安全区条件布局
if (insets.top > 0) {
    // 移动设备上有刘海 → 将 HUD 下移
    UI::SetAnchor(Anchor::TopLeft, offset(20, 20 + insets.top));
}
```

#### 布局失效与重算

即时模式下，布局在每帧重建，天然无需失效追踪。但为性能优化，提供手动失效机制用于缓存布局结果：

```
LayoutCache 策略:
  - 缓存 key: (windowSize, safeAreaInsets, designResolution, UIScale)
  - 当 key 变化时 → 失效整个缓存 → 下一帧重建所有布局
  - 缓存内容: 各 UI 区域的 ImVec2 位置和尺寸
  - 仅在配置型布局使用（主菜单、设置面板），实时 HUD 不缓存
```

---

### 3. UI Event System

ImGui 内置的 `IsItemClicked()` / `IsItemHovered()` 等查询足以应付简单场景。但在复杂 UI 中，需要事件冒泡、捕获、焦点管理。本模块在 ImGui 基础上构建事件抽象。

#### 事件类型体系

```
UIEvent (variant):
  // 指针事件
  PointerDown { position, button, mods }
  PointerUp { position, button, mods }
  PointerMove { position, delta }
  PointerEnter { widgetID }
  PointerExit { widgetID }
  Scroll { delta, position }

  // 焦点事件
  FocusGained { widgetID }
  FocusLost { widgetID }

  // 键盘事件
  KeyDown { key, mods }
  KeyUp { key, mods }
  TextInput { text }

  // 高级事件
  Click { position, button, clickCount }   // 完整点击（按下+释放）
  DoubleClick { position, button }
  LongPress { position, button, duration } // 长按（>0.5s）
  HoverStart { widgetID }
  HoverEnd { widgetID }
  DragStart { widgetID, position, button }
  DragMove { widgetID, position, delta }
  DragEnd { widgetID, position }
  Drop { sourceWidgetID, targetWidgetID, payload }

  // 游戏 UI 事件
  Submit { widgetID }         // 表单提交确认
  Cancel { widgetID }         // 取消/Escape
  ValueChanged { widgetID, value }  // 滑块/输入框值变化
  SelectionChanged { widgetID, selectedItems }
  ContextMenu { widgetID, position }
```

#### 事件冒泡（Event Bubbling）

仿照 Web DOM 的事件传播模型：

```
事件冒泡路径:
  1. Capture Phase (自上而下): Root → ... → Target (可选，默认不启用)
  2. Target Phase: 事件到达目标 widget
  3. Bubble Phase (自下而上): Target → Parent → ... → Root

每个阶段，widget 可调用:
  - event.StopPropagation()  // 阻止继续冒泡
  - event.StopImmediatePropagation()  // 阻止同 widget 的其他 handler
  - event.PreventDefault()   // 阻止默认行为（如拖拽文本选中）

实现映射:
  Widget 树不是显式维护的数据结构。冒泡路径由 ImGui 的 ID Stack 推导：
  ImGui::GetID("MainMenu") → ImGui::GetID("Settings") → ImGui::GetID("VolumeSlider")
  └──────── Root ────────┘  └─────── Parent ──────────┘  └────── Target ──────┘
```

#### 输入捕获（Input Capture）

在拖拽操作中，鼠标移动事件必须锁定到拖拽发起方的 widget，而非光标下方的其他 widget：

```
Drag Capture 状态机:
  [Idle] → PointerDown on draggable widget → [Pending]
  [Pending] → PointerMove > dragThreshold (5px) → [Capturing]
  [Pending] → PointerUp without movement → 转为 Click 事件
  [Capturing] → 所有 PointerMove 发给捕获方 → PointerUp → [Idle]

捕获期间:
  - 光标样式由捕获方控制（如变为抓取手型）
  - 鼠标事件不传播给其他 widget
  - Capture 跨帧保持（鼠标可能移出窗口）
```

#### 焦点管理

```
Focus 规则:
  - 同时只有一个 Focused widget
  - Tab 键按 Z-order 切换焦点（或自定义导航顺序）
  - 文本框获得焦点时 → IME 激活；失去焦点时 → IME 关闭
  - Modal 弹窗打开时 → 焦点锁定在弹窗内（Tab 循环在弹窗元素内）
  - 游戏手柄 → DPad 导航焦点（左/右/上/下移动焦点矩形）

焦点可视化:
  - 键盘导航时显示焦点矩形（虚线框）
  - 鼠标点击时不显示焦点矩形（仅在键盘导航时启用）
  - 样式: FocusRectColor, FocusRectThickness
```

#### 右键上下文菜单

```
ContextMenu 触发:
  1. 右键按下 → 检查光标下是否有绑定了 ContextMenu 的 widget
  2. 有 → 触发 ContextMenu 事件 → 打开对应的菜单面板
  3. 无 → 事件继续传播（可能触发空白区域的上下文菜单）
  4. 菜单打开后：所有点击检测菜单项；点击菜单外 → 关闭菜单
```

---

### 4. Animation / Tweening System

ImGui 不提供动画，轻量补充：

```
AnimFloat: 每帧 current = lerp(current, target, 1-exp(-speed*dt))
  - 血条平滑变化、淡入淡出、弹窗弹出

AnimVec2:  位置/大小过渡
FadeInOut: 透明度过渡
SlideIn:   从屏幕外滑入
```

#### Tween 库 — 缓动函数

基于 `EaseFunc` 统一接口的可组合缓动函数库：

```
EaseFunc 类型（float → float, 输入 [0,1] → 输出 [0,1]）:

基础类:
  EaseLinear:       f(t) = t
  EaseQuadIn:       f(t) = t²
  EaseQuadOut:      f(t) = t * (2 - t)
  EaseQuadInOut:    f(t) = t < 0.5 ? 2t² : -1 + (4-2t)t
  EaseCubicIn/Out/InOut
  EaseQuartIn/Out/InOut
  EaseQuintIn/Out/InOut

弹性/回弹类（用于 UI 弹出效果）:
  EaseElasticIn:    指数衰减 + 正弦振荡（开始弹）
  EaseElasticOut:   指数衰减 + 正弦振荡（结束弹）← 最常用于弹窗
  EaseElasticInOut
  EaseBackIn:       f(t) = t³ - t * sin(t * π)  → 回退后前进
  EaseBackOut:      f(t) = 1 + (t-1)³ + (t-1) * sin((t-1) * π) → 超调回弹
  EaseBounceIn/Out/InOut:  弹跳效果（渐近衰减）

特殊类:
  EaseStep(steps):  阶梯函数（离散切换）
  EaseSmoothStep:   GLSL smoothstep
  EaseCustom(curve):  贝塞尔曲线自定义 (cubic-bezier)
```

**使用示例**：

```cpp
// AnimFloat 与 EaseFunc 组合
AnimFloat scaleAnim(0.0f, 1.0f, EaseBackOut, duration=0.35f);
// 弹窗出现: scale 从 0 到 1，带 overshoot 回弹

AnimFloat fadeAnim(0.0f, 1.0f, EaseQuadOut, duration=0.2f);
// 淡入: alpha 从 0 到 1，先快后慢

AnimVec2 slideAnim(screenRight, targetPos, EaseElasticOut, duration=0.5f);
// 滑入: 从屏幕外弹入

// HUD 呼吸效果（循环）
float breathe = 1.0f + 0.05f * sin(engineTime * 3.0f);
// 少量正弦叠加在静态元素上（如关键道具图标）
```

#### Timeline-based UI 动画

复杂 UI 需要编排多个动画的时序：

```
UIAnimation 类型:

  Tween<T>(target, from, to, easeFun, duration)
    → 驱动 AnimFloat / AnimVec2 / AnimColor

  Parallel(anim1, anim2, ...)
    → 所有子动画同时播放
    → 示例：弹窗打开 = Parallel(ScaleUp, FadeIn)

  Sequence(anim1, anim2, ...)
    → 子动画依次播放
    → 示例：列表项入场 = Sequence(
          Delay(0.05 * i),       // 每个 item 延迟 50ms
          Parallel(SlideIn, FadeIn)
        )

  Delay(duration)
    → 空等待

  Callback(fn)
    → 在时间点执行回调（如播放音效）
    → 示例：弹窗峰值时播放 swoosh 音效

  Repeat(anim, count)
    → 重复播放（count = -1 无限循环）
```

```cpp
// 弹窗打开动画（产品级）
auto popupAnim = UI::Animation::Parallel({
    UI::Animation::Tween(scaleAnim, 0.0f, 1.0f, EaseBackOut, 0.35f),
    UI::Animation::Tween(fadeAnim, 0.0f, 1.0f, EaseQuadOut, 0.25f),
    UI::Animation::Callback([] { Audio::Play("ui_popup_open"); }, 0.1f) // 100ms后播音效
});

// 背包物品列表逐项入场
auto inventoryAnim = UI::Animation::Sequence();
for (int i = 0; i < items.size(); i++) {
    inventoryAnim.Add(UI::Animation::Sequence({
        UI::Animation::Delay(0.03f * i),
        UI::Animation::Parallel({
            UI::Animation::Tween(itemScale[i], 0.0f, 1.0f, EaseBackOut, 0.2f),
            UI::Animation::Tween(itemAlpha[i], 0.0f, 1.0f, EaseQuadOut, 0.15f),
        })
    }));
}
```

#### 动画状态机

```
Animation 状态:
  [Idle] → Play() → [Playing]
  [Playing] → 每帧 Tick(dt) → duration 耗尽 → [Finished]
  [Playing] → Pause() → [Paused]
  [Paused] → Resume() → [Playing]
  [Playing] → Stop() → [Idle]（重置到初始值）
  [Finished] → Stop() → [Idle]

中断处理:
  - 弹窗打开动画进行中 → 用户关闭弹窗
  - 调用 Stop() → 动画立即重置 → 弹窗消失
  - 若需关闭动画，先 Stop()，再 Play(closeAnimation)
  - 中断策略：当前值作为新动画的 from 值（保证无跳变）

混合（Crossfade）:
  - 两个动画重叠时：blendFactor = 当前动画进度
  - 输出 = lerp(currentAnim.value, nextAnim.value, blendFactor)
```

---

### 5. UI Data Binding

ECS 数据绑定是连接"ECS 数据"与"ImGui 绘制"的桥梁。当前做法是 System 手动读取组件并调用 UI 函数。为提升开发效率和降低出错率，提供声明式绑定层。

```
绑定方向:
  OneWay:    ECS Component → UI Widget（只读）
             示例：health 组件 → 血条显示
             ECS 变化 → UI 自动更新

  TwoWay:    ECS Component ↔ UI Widget（读写）
             示例：设置面板的音量滑块
             UI 拖拽 → 写回 ECS → ECS 变化 → 其他 UI 同步

  OneShot:   ECS Component → UI Widget（初始化一次）
             示例：NPC 对话文本
             仅在 Widget 创建时读取，后续文本变化不更新

  FromEvent: UI Event → ECS Component（只写）
             示例：按钮点击 → 触发 ECS 事件
             UI 交互 → 写回 ECS，不关心 UI 显示
```

#### 脏标记追踪

仅当数据真正变化时才触发 UI 更新：

```
DirtyTracker 策略:

  Component-level:
    struct Health { float current, max; uint32_t version; };
    // version 随每次修改递增
    // Binding 层比较本地缓存的 version → 检测变化

  Field-level (精细):
    // 使用 FieldHash: 对字段值进行 hash
    // 仅当 hash 变化时标记 dirty
    // 开销更大，但避免不必要的 UI 重建

  Manual:
    // System 显式调用
    UIBinding::MarkDirty<Health>(entity);
    // 适用于批量修改后统一刷新

绑定刷新时机:
  - 默认：System 执行后，Render 前（批量刷新所有 dirty binding）
  - 关键绑定（如血条）：System 内立即刷新（synchronous）
  - 非关键绑定：延迟到 UI Pass（asynchronous，合并多次变动）
```

#### 绑定声明

```cpp
// C++ 侧 — 声明式绑定
class HUDSystem : public System {
    void OnUpdate() override {
        // OneWay 绑定：ECS 数据 → UI 展示
        UI::Bind<Health>(player)
            .ToWidget("HealthBar")
            .Transform([](const Health& h) { return h.current / h.max; });

        // TwoWay 绑定：双向同步
        UI::Bind<SettingsData>(settingsEntity)
            .ToWidget("MasterVolume")
            .Field(&SettingsData::masterVolume);

        // FromEvent 绑定：按钮点击 → ECS
        UI::BindEvent("SaveButton", UIEvent::Click)
            .ToSystem<SaveSystem>(&SaveSystem::SaveGame);
    }
};
```

---

### 6. UI 组件封装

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

#### Widget Library 扩展 — 游戏专用组件详解

##### Minimap（小地图）

```
UI::Minimap 实现要点:

  输入参数:
    worldPos: float2           // 小地图中心对应的世界坐标
    worldSize: float2          // 小地图覆盖的世界范围（如 200m×200m）
    rect: ImVec2[2]            // 小地图在屏幕上的矩形区域
    entities: MinimapEntity[]  // 要显示的世界实体列表
    fogOfWar: optional<FogOfWarTexture>  // 战争迷雾纹理

  MinimapEntity 结构:
    worldPos: float3
    icon: ImTextureID          // 图标纹理（通过图集获取）
    color: uint32_t            // 图标着色
    size: float                // 图标大小（世界单位）
    rotation: float            // 图标旋转（弧度）
    priority: int              // 排序优先级（高值为 top）
    tooltip: string_view       // 悬停提示
    blinkInterval: float       // 闪烁间隔（0 = 不闪烁）

  渲染管线:
    1. WorldToMinimap: entity.worldPos → minimap 本地坐标
       minimapX = (entity.x - worldPos.x + worldSize.x/2) / worldSize.x * rect.width
       minimapY = (entity.y - worldPos.y + worldSize.y/2) / worldSize.y * rect.height
    2. 裁剪: 超出 worldSize 范围的 entity 不绘制
    3. 排序: 按 priority 排序（玩家永远在最上层）
    4. Z-Order: Player(100) > Enemies(50) > Items(30) > Terrain(0)
    5. 渲染: 先画背景（地图底色/网格），再画地形特征（如有），最后画 entity icons
    6. Fog overlay: 用混合模式叠加战争迷雾
    7. Player Arrow: 在 minimap 中心画玩家朝向箭头

  优化:
    - 图标图集打包（Atlas Packing）：所有 minimap 图标在一张纹理中
    - Entity Culling: 只处理在 minimap 可视范围内的 entity
    - 静态地形可预渲染到离屏纹理（Render-to-Texture），每帧仅 blit
```

##### Damage Numbers（伤害数字）

```
UI::DamageNumber 对象池设计:

  DamageNumber 实例:
    worldPos3D: float3
    value: int32
    color: uint32_t           // 基础颜色（伤害=红，治疗=绿，暴击=金）
    alpha: float = 1.0
    velocity: float2          // 飘动方向和速度（世界空间）
    lifetime: float           // 总寿命（秒）
    age: float                // 当前年龄（秒）
    scale: float = 1.0
    fontStyle: UIFontStyle    // 默认 DamageNumber

  对象池（Object Pool）:
    poolSize: 512             // 预分配数量
    activeCount: 0
    分配: 从 freeList 取空闲实例
    回收: lifetime 耗尽 → 放回 freeList → alpha=0（跳过渲染）

  生命周期 / 动画曲线:
    Phase 1: Spawn (0~0.1s)
      - scale: 0.0 → 1.2 (pop in, EaseBackOut)
      - alpha: 0.0 → 1.0
      - 播放 SFX: "ui_damage_number"

    Phase 2: Float (0.1s ~ 0.7 * lifetime)
      - position: 向上飘移（velocity * dt）
      - scale: 1.2 → 1.0（缓慢缩小）
      - alpha: 保持 1.0

    Phase 3: FadeOut (0.7 * lifetime ~ lifetime)
      - alpha: 1.0 → 0.0 (EaseQuadIn)
      - position: 继续上漂但减速
      - scale: 1.0 → 0.8

  特殊效果:
    CritDamage:
      - scale * 1.5, color = Gold
      - spawn 时播放粒子爆发
      - 旋转: ±5° 随机微倾

    ComboMultiplier:
      - scale 随连击数增长（有小上限）
      - 颜色渐变: white → orange → gold

  批处理优化:
    - 所有 DamageNumber 收集到一个 buffer
    - 批量投影: WorldToScreen（SIMD 加速，一次投影多个）
    - 统一 DrawList 提交（合成一个 ImDrawCmd）
    - 文本合批: ImGui 已处理
```

##### Dialog System（对话系统）

```
UI::DialogBox 扩展为完整对话系统:

  对话状态机:
    [Hidden] → Show() → [Typewriting]
    [Typewriting] → 文本逐字显示 → [Waiting]
    [Waiting] → 玩家确认（点击/按键） → [
        hasChoices → [Choosing]
        noChoices → [Typewriting]（下一段文本）
    ]
    [Choosing] → 玩家选择 → [Typewriting]（对应分支文本）
    [Typewriting] → 最后一段文本结束 → [Hidden]（Close 动画）

  Typewriter Effect（打字机效果）:
    visibleChars: int32         // 当前可见字符数
    charsPerSecond: float       // 默认 60 字/秒
    holdChars: ".,!?;:"         // 这些字符后短暂停顿
    holdDuration: 0.15f         // 标点停顿时长

    实现:
      1. 每帧 accumulated += dt * charsPerSecond
      2. visibleChars = min(totalChars, (int)accumulated)
      3. 渲染: 前 visibleChars 个字符用正常 alpha
               第 visibleChars+1 个字符用 alpha=0.3（闪烁光标效果）
      4. 用户提前点击 → 跳过打字机 → visibleChars = totalChars

  Branching Choices（分支选项）:
    选择结构:
      choice:
        text: string            // 选项文本
        condition: ScriptExpr   // 显示条件（技能检查、物品检查）
        action: ScriptExpr      // 选择后的脚本执行
        next: DialogNode        // 下一段对话

    渲染:
      - 选项以列表形式在文本下方显示
      - 当前高亮选项有背景色（手柄/键盘导航）
      - 不可用的选项灰色显示（条件不满足）
      - 支持 1-9 数字快捷键选择

  对话历史:
    - 保留最近 N 段对话文本（可上滚查看）
    - 每条历史 item: { speaker, text, time }
    - 渲染在半透明滚动区域内
```

---

### 7. UI 本地化集成

UI 文本必须通过本地化系统，不能硬编码字符串。

#### 本地化字符串绑定

```cpp
// 硬编码（禁止）:
UI::Button("Start Game", size);

// 本地化（正确）:
UI::Button(LOC("ui.main_menu.start"), size);
// LOC() 宏从 LocalizationManager 查询当前语言的翻译

// 带参数的本地化:
UI::Text(LOC_FMT("ui.inventory.gold_count", goldAmount));
// 对应翻译条目: "Gold: {0}" → "金币: {0}"
```

#### 字体切换策略

```
CJK 文本渲染要求:
  - 英文/拉丁语言 → 使用 Primary Font（Inter）
  - 中文 → 使用 CJK Fallback 字体（Noto Sans SC）
  - 日语 → 使用 CJK Fallback 字体（Noto Sans JP）
  - 混合文本（如 "Player 玩家 プレイヤー"）→ 回退链自动处理

语言切换流程:
  1. 用户在设置中切换语言
  2. LocalizationManager::SetLanguage(newLang)
  3. UIFontManager::OnLanguageChanged(newLang)
     - 若有该语言定制的 UI 字体 → 加载对应字体
     - 若无需定制 → 使用默认字体（已覆盖 CJK）
  4. 触发全局 UI 刷新（下次 Tick 起生效）
```

#### 文本方向 (LTR / RTL)

```
RTL 支持（Phase 1 规划，Phase 0 不做）:

  检测:
    LocalizationManager::GetTextDirection(lang) → LTR | RTL

  布局影响:
    - Anchor: TopLeft ↔ TopRight 语义互换
    - 文本对齐: left ↔ right
    - 列表/树: 项目顺序镜像
    - 图标在文本的相对侧翻转

  ImGui RTL 支持:
    - ImGui 本身不原生支持 RTL
    - 通过 GlobalScale(-1, 1) 或自定义渲染层实现
    - 初期建议：RTL 语言使用独立的 UI 布局配置文件
```

---

### 8. UI 渲染管线

#### Frame Graph 集成

```
Frame Graph:
  [SceneColor Pass]
  [PostProcess Passes]
  [Runtime UI Pass]          ← ImGui::Render()（始终执行）
  [Editor UI Pass]           ← 编辑器模式条件叠加
  [Final Blit]
```

运行时 UI Pass 工作在 SceneColor 之后。这有两个含义：
1. UI 可以读取 SceneColor 做背景模糊（如毛玻璃菜单背景）
2. UI 可以在 PostProcess 之前或之后插入（Motion Blur 不应模糊 UI）

#### UI Pass 内部流程

```
Runtime UI Pass 详细流程:
  1. BeginFrame:
     - ImGui::NewFrame()
     - 应用 UI::AutoScale()
     - 处理 UIEvent queue → 分发到绑定的 widget handler

  2. Draw (分层):
     for layer in LayerOrder:
       for widget in layer:
         if widget.visible:
           widget.Draw()         // 调用 ImGui 绘制函数
           // ImGui 内部累积 vertex/index 数据

  3. PostProcess:
     - 全局 UI 特效（如全屏暗角、受伤闪烁）
     - 渲染到纹理（如有：Render-to-Texture widget）

  4. EndFrame:
     - ImGui::Render() → 生成最终 DrawData
     - 提交到 Frame Graph 的 UI Pass 节点

  5. GPU Execute (Frame Graph 执行):
     - 绑定 RenderTarget（Swapchain image 或中间 RT）
     - 上传 ImGui 纹理（如字体图集有更新）
     - vkCmdDrawIndexed() 执行 ImGui 生成的 draw commands
```

#### 批处理优化

ImGui 已经内置合批，但引擎侧仍可做额外优化：

```
ImGui 内置合批:
  - 按纹理分组 draw calls
  - 同一纹理的多个 ImDrawCmd 合为一个
  - 字体图集为单个纹理 → 所有文本在一个 draw call

额外优化:

  Atlas Packing (图集打包):
    - 将多个小图标纹理合并到一张大纹理
    - 减小纹理切换（VkPipeline barrier）
    - 工具链: duct-atlas-packer（离线工具）

  Draw Call Merging (引擎侧):
    - 排序所有 ImDrawCmd 以减少状态切换
    - 合并相邻同材质 ImDrawCmd

  UI Render-to-Texture (离屏渲染):
    - 缓存复杂不变化的 UI（如完整技能树）
    - 仅在变化时重新渲染到纹理
    - 每帧仅 blit 该纹理（省去重复的 UI 绘制逻辑）

  ClipRect 优化:
    - 完全不可见的 widget 跳过所有子 widget 绘制
    - ImGui 已有 clip rect culling，但粒度较粗
    - 引擎侧做 coarse culling：检查 widget bounds 是否与屏幕有交集
```

#### Render-to-Texture 策略

某些复杂 UI 不需要每帧重建：

```
RTTCache 策略:

  缓存触发条件:
    - widget.Dirty() = false（数据未变化）
    - widget.Position() 未变化
    - 缓存纹理尺寸足够

  缓存失效:
    - 数据变化（ECS dirty flag）
    - 窗口 resize
    - 语言切换
    - 主题变更

  适用场景:
    ✅ 技能树（静态，偶尔变化）
    ✅ 世界地图（静态，拖动时重新渲染）
    ✅ 设置面板（静态，值变化时局部更新）
    ❌ HUD（每帧变化）
    ❌ 对话文本（每段文字不同）
    ❌ 动画中的 widget（每帧变化）

  实现:
    1. 创建离屏 RHI texture（尺寸 = widget bounds）
    2. 独立的 render target / render pass contract
    3. 独立的 ImGui context（可选，简单方案复用主 context）
    4. 渲染到离屏 image
    5. 存储 BindGroup（sampler + image）
    6. 主 UI Pass 中 blit 到屏幕
```

---

### 9. 与脚本交互

```lua
UI.Text("Score: " .. Game.score)
if UI.Button("Attack", 200, 50) then DoAttack() end
UI.HealthBar(function() return player.hp / player.maxHp end)
```

#### Lua Binding 设计

脚本侧暴露的 UI API 保持最小化、声明式——脚本只描述 UI 的"是什么"，不关心"怎么画"：

```lua
-- 声明式 UI 构建（推荐）
ui.create("HealthBar", {
    anchor = "TopLeft",
    offset = {20, 20},
    width = 300, height = 20,
    value = function() return player.health / player.maxHealth end,
    color = {1.0, 0.2, 0.2, 1.0},
})

-- 按钮绑定
ui.create("Button", {
    anchor = "Center",
    text = LOC("ui.main_menu.start"),
    onClick = function() Scene.Load("level_01") end,
})

-- 数据绑定（自动更新）
ui.bind("GoldLabel", "text", function() return tostring(Inventory.gold) end)

-- 条件可见性
ui.create("DamageNumber", {
    visible = function() return Combat.damage_taken > 0 end,
    value = function() return Combat.damage_taken end,
    source = Combat.last_hit_world_pos,
})
```

**绑定原则**：
- Lua 侧只做声明和简单计算，不执行每帧绘制逻辑
- UI 动画、布局、渲染完全在 C++ 侧
- 回调函数中的逻辑应轻量（设置状态），复杂逻辑触发 C++ System
- 每帧调用的 getter function 必须 O(1)（避免 Lua 侧重计算）

---

### 10. 保留模式升级路径

若将来 UI 复杂度超出 ImGui 能力范围（如 AAA 级 UI 系统、数百个同时显示的 widget、复杂的布局嵌套），提供清晰的升级策略。

#### 升级触发器

以下情况考虑引入保留模式 UI：

| 触发条件 | 说明 |
|---------|------|
| **Widget 数量 > 500** | ImGui 每帧重建所有 widget，500+ widget 在低端设备可能掉帧 |
| **深层嵌套布局** | ImGui 无原生 layout engine，深层嵌套的手动布局维护成本高 |
| **跨帧状态管理复杂化** | 大量 UI 状态分散在 ECS 组件中，缺乏统一的"UI 状态树" |
| **样式/主题系统需求** | 需要全局样式表、主题切换，ImGui 的 `PushStyleColor` 方案不够结构化 |
| **多平台 UI 差异大** | 桌面 + 移动 + 主机需要完全不同的布局文件 |
| **无障碍需求** | Screen reader、焦点导航在保留模式下更易实现 |

#### 保留模式架构（与 ImGui 共存）

```
保留模式 UI 核心概念:

  Widget Tree（不可变每帧）:
    - 树形结构，每个 Widget 有 parent/children
    - 每帧 Diff：比较新旧 Widget Tree → 仅更新变化的节点
    - 布局计算：一次性自顶向下布局（measure → layout），非每帧手动计算

  Widget 类型:
    Container Widgets:
      Box, FlexRow, FlexColumn, Grid, ScrollArea, Canvas

    Primitive Widgets:
      Text, Image, Button, Slider, Checkbox, RadioGroup,
      InputField, ProgressBar, ColorPicker

    Composite Widgets:
      ListView, TreeView, TabPanel, Accordion, Carousel,
      DragDropTarget, PopupMenu, Tooltip, Dialog

  Style Sheets (类 CSS):
    WButton {
      bg-color: #2a2a2a;
      border-radius: 4px;
      padding: 8px 16px;
      font: ui.button_label;
      transition: bg-color 0.15s EaseQuadOut;
    }
    WButton:hover { bg-color: #3a3a3a; }
    WButton:pressed { bg-color: #4a4a4a; scale: 0.97; }

    WHUD.HealthBar {
      height: 20px;
      border: 1px solid #ffffff40;
    }
    WHUD.HealthBar .fill {
      bg-color: #ff3333;
      transition: width 0.3s EaseQuadOut;  // 血条变化动画自动
    }
```

#### 共存策略

```
双渲染路径:

  即时模式 (ImGui Path) — 保留:
    - 编辑器 UI（复杂度集中在少数面板）
    - Debug UI（FPS counter, CVar console, profiler overlay）
    - 快速原型 UI（开发期验证玩法）
    - Quick & Dirty 一次性 UI

  保留模式 (Retained Path) — 新增:
    - 产品级 HUD
    - 菜单系统（主菜单、设置、存档选择）
    - 背包/商店/技能树
    - 对话系统
    - 加载画面

  统一入口:
    UIManager::Render(uiMode):
      if uiMode == Immediate: ImGuiBackend::Render()
      if uiMode == Retained:  WidgetTreeBackend::Render()
      if uiMode == Hybrid:    { ImGuiBackend::Render(); WidgetTreeBackend::Render(); }

  渲染顺序: 保留模式 → 即时模式（即时模式在最上层，便于 Debug 覆盖）
```

#### 迁移路径

```
Phase 1: 保留模式框架搭建
  - Widget 基类和 tree 结构
  - 基础 Container/Primitive 实现
  - Style Sheet 解析器
  - 与 ImGui 共存渲染

Phase 2: 首批迁移
  - 主菜单 → 保留模式
  - 设置面板 → 保留模式
  - 同时保留 ImGui 版本（A/B 切换对比）

Phase 3: 运行时 UI 全面迁移
  - HUD / 背包 / 技能树 → 保留模式
  - 对话系统 → 保留模式
  - ImGui 退化为 Debug UI 和编辑器 UI
```

---

### 11. 无障碍（Accessibility）Hooks

游戏无障碍不再是"锦上添花"——在美国 CVAA 法规下，通讯类游戏有法律义务。即使不是硬性要求，良好无障碍设计让更多玩家受益。

#### 屏幕阅读器集成

```
Accessibility Bridge:
  接口（抽象）:
    IAccessibilityBridge:
      Announce(text: string)           // TTS 朗读文本
      DescribeWidget(widgetID, desc)   // 描述当前焦点 widget
      NotifyChange(widgetID, newValue) // 通知 widget 值变化（滑块、进度条）

  后端适配:
    Windows:   Windows UI Automation (UIA) 或 DirectAccessibility
    Linux:     AT-SPI2 (Assistive Technology Service Provider Interface)
    Fallback:  内置 TTS（通过 SDL3 audio 输出）

  集成点:
    - 文本 widget: 内容变化时自动 Announce
    - 按钮获得焦点: 朗读按钮标签 + 描述
    - 滑块值变化: 朗读 "音量 50%"
    - 通知弹出: 朗读通知文本
    - 对话系统: 逐段朗读 NPC 对话（打字机效果期间可选静音）
```

#### 焦点导航

```
键盘/手柄焦点导航:

  导航模式:
    Tab 顺序: 按 z-order 或显式 tabIndex 排序
    方向导航: 上/下/左/右在 widget 间移动
    分组导航: 大型 UI 分区（如背包的格子），先切换分区再切换内项

  Focus Visual:
    - 焦点指示器: 围绕 widget 的高对比度矩形框
    - 仅在键盘/手柄导航时可见（鼠标导航不显示）
    - 样式: outline: 2px solid #FFCC00, 带 box-shadow 发光

  焦点陷阱（Focus Trap）:
    - Modal 弹窗: Tab 循环限定在弹窗内
    - 输入文本框: 焦点在文本时，部分按键不触发全局快捷键
```

#### 高对比度模式

```
HighContrast 策略:

  触发:
    - OS 高对比度设置检测（Windows: SPI_GETHIGHCONTRAST）
    - 手动开关 CVar: ui.high_contrast

  变化:
    - 背景色 → 纯黑/白（非透明）
    - 文字色 → 纯白/黑（保证对比度 >= 7:1 或至少 4.5:1）
    - 边框显式绘制（正常模式下通过颜色差异暗示的边界）
    - 透明度效果 → 完全 opaque
    - 阴影/发光 → 替换为轮廓线

  实现:
    - 通过 StyleSheet 的 `@media (high-contrast)` 查询
    - 类似 CSS media query，覆盖 widget 样式
```

#### 其他无障碍功能

```
色盲模式:
  - 类型: Deuteranopia, Protanopia, Tritanopia
  - 实现: 全屏后处理 shader 做色域映射
  - UI 图标附加形状区分（不依赖颜色）

字幕 (Subtitles):
  - 对话系统自动输出字幕文本
  - 环境音效描述（[远处犬吠]、[玻璃破碎]）
  - 说话者标识（NPC 名字 + 颜色）

操作辅助:
  - 长按替代连打（QTE 事件）
  - 反应时间延长（QTE 窗口加倍）
  - 重复按键率可调
```

---

## 接口（供上层调用的完整 API 摘要）

```cpp
namespace duct::ui {

// ═══════════════════════════════════════════
// 生命周期
// ═══════════════════════════════════════════

UIManager::Init(desc: UIDesc) → Result<UIManager>
  UIDesc:
    renderBackend: IRenderBackend*  // Vulkan backend for ImGui
    window: WindowHandle            // for input and DPI queries
    fontConfig: FontConfig          // font fallback chain and atlas settings
    designResolution: int2          // Default: (1920, 1080)
    locale: string                  // Initial language for localization

UIManager::Shutdown() → void
UIManager::BeginFrame() → void      // Must be called each frame before any UI::* calls
UIManager::EndFrame() → void        // Generates draw data for Frame Graph

// ═══════════════════════════════════════════
// 布局
// ═══════════════════════════════════════════

UI::SetAnchor(anchor: Anchor, offset: int2 = {0, 0})
UI::SetBounds(minSize: int2, maxSize: int2)
UI::AutoScale(refWidth: uint32 = 1920, refHeight: uint32 = 1080)
UI::SetDesignResolution(width: uint32, height: uint32)
UI::ScaleX(value: float) → float
UI::ScaleY(value: float) → float
UI::ScaleSize(w: float, h: float) → ImVec2
UI::GetSafeAreaInsets() → SafeAreaInsets
UI::GetScreenRect() → ImVec4            // 当前窗口/屏幕逻辑尺寸

// ═══════════════════════════════════════════
// 字体
// ═══════════════════════════════════════════

UIFontManager::Get(style: UIFontStyle) → ImFont*
UIFontManager::LoadFontConfig(path: string) → Result<void>
UIFontManager::ReloadFonts() → Result<void>
UIFontManager::OnLanguageChanged(lang: string) → void

// ═══════════════════════════════════════════
// Canvas
// ═══════════════════════════════════════════

UI::BeginCanvas(canvas: CanvasType)     // ScreenSpace / WorldSpace
UI::EndCanvas()
UI::SetCanvasLayer(layer: UILayer)      // Control render ordering

// ═══════════════════════════════════════════
// 组件封装 — HUD
// ═══════════════════════════════════════════

UI::HealthBar(percent: float, color: uint32_t, size: ImVec2)
UI::ManaBar(percent: float, size: ImVec2)
UI::StaminaBar(percent: float, size: ImVec2)
UI::Crosshair(style: CrosshairStyle, size: float, color: uint32_t)
UI::Crosshair(style: CrosshairStyle, size, color)
UI::Minimap(worldPos: float2, worldSize: float2, rect: ImVec4, entities: MinimapEntity[])
UI::DamageNumber(worldPos3D: float3, value: int32, color: uint32_t)

// ═══════════════════════════════════════════
// 组件封装 — 菜单 & 对话框
// ═══════════════════════════════════════════

UI::MainMenu(items: MenuItem[]) → int32  // Returns selected index or -1
UI::SettingsPanel(title: string, callback: UISettingsCallback)
UI::DialogBox(title: string, text: string, buttons: DialogButton[]) → int32
UI::DialogShow(text: string, speaker: string)   // Typewriter effect dialog
UI::DialogSetChoices(choices: DialogChoice[])
UI::DialogGetSelectedChoice() → int32

// ═══════════════════════════════════════════
// 组件封装 — 数据驱动
// ═══════════════════════════════════════════

UI::InventoryGrid(slots: InventorySlot[], onSelect, onDrag)
UI::SkillBar(skills: SkillDef[], cooldowns: float[], onUse)
UI::QuestTracker(quests: QuestEntry[])
UI::BuffList(buffs: BuffEntry[])

// ═══════════════════════════════════════════
// 动画
// ═══════════════════════════════════════════

AnimFloat(target: float, easing: EaseFunc, duration: float)
  .Current() → float
  .IsFinished() → bool
  .Play() / .Pause() / .Resume() / .Stop()

AnimVec2(target: ImVec2, easing: EaseFunc, duration: float)
  .Current() → ImVec2
  .Play() / .Stop()

UI::Animation::Parallel(animations...) → UIAnimation
UI::Animation::Sequence(animations...) → UIAnimation
UI::Animation::Tween(target, from, to, easing, duration) → UIAnimation
UI::Animation::Delay(duration: float) → UIAnimation
UI::Animation::Callback(fn, atTime: float) → UIAnimation

// ═══════════════════════════════════════════
// 数据绑定
// ═══════════════════════════════════════════

UI::Bind<T>(entity: Entity)
  .ToWidget(name: string)
  .Transform(fn: (T) → DisplayValue) → BindingHandle

UI::BindEvent(widgetName: string, event: UIEvent::Type)
  .ToSystem(system, handler) → BindingHandle

UIBinding::MarkDirty<T>(entity: Entity)
UIBinding::RefreshAll()

// ═══════════════════════════════════════════
// 本地化
// ═══════════════════════════════════════════

UI::LocText(key: string, ...args)                // Localized text with format args
UI::LocButton(key: string, size: ImVec2) → bool  // Localized button label

// ═══════════════════════════════════════════
// 无障碍
// ═══════════════════════════════════════════

UIAccessibility::Announce(text: string)
UIAccessibility::SetFocusRect(widgetBounds: ImVec4)
UIAccessibility::SetHighContrast(enabled: bool)
UIAccessibility::GetHighContrast() → bool
UIAccessibility::SetColorBlindMode(mode: ColorBlindMode)
UIAccessibility::GetSubtitleEnabled() → bool
UIAccessibility::ShowSubtitle(speaker: string, text: string)

} // namespace duct::ui
```

---

## 设计决策

| 决策 | 理由 |
|------|------|
| **运行时 UI 使用 ImGui（即时模式）** | 与编辑器共享渲染后端，零学习成本；即时模式开发效率高，天然支持热重载；GPU 承载能力远超独立游戏的 UI 复杂度 |
| **SDF 字体渲染** | 任意缩放无锯齿；单一图集支持所有字号；原生支持描边、投影、发光等特效；伤害数字、HUD 大号文字受益最大 |
| **多字体回退链** | 单一字体无法覆盖 Latin + CJK + Emoji；ImGui 支持多 ImFont 遍历查找 glyph；回退链顺序保证文本正确渲染 |
| **动态字体图集** | CJK 字符数万，全部预加载图集过大；按需加载避免启动延迟和内存浪费；异步栅格化防止主线程卡帧 |
| **Anchor-based 布局系统** | ImGui 无自动布局；锚点系统提供声明式定位；分辨率变化时自动适配；安全区处理保证移动端可用性 |
| **AutoScale 基于设计分辨率** | 1920×1080 基准，统一缩放因子避免 UI 在不同分辨率下变形；保持宽高比的 min 缩放防止裁剪 |
| **UI Event 冒泡模型** | 仿 Web DOM 的成熟模型；解决复杂 UI 中事件传播的问题；Input Capture 解决拖拽等跨 widget 操作 |
| **Tween 库 + Timeline 动画** | 补足 ImGui 无动画的短板；缓动函数覆盖所有 UI 动画场景；Parallel/Sequence 编排复杂动画序列 |
| **ECS 数据绑定（声明式）** | 替代手动逐字段复制；脏标记追踪减少不必要的 UI 更新；OneWay/TwoWay/OneShot 覆盖所有绑定场景 |
| **DamageNumber 对象池** | 避免帧内分配；预分配 512 实例；SIMD 批量投影减少 CPU 开销；统一 DrawList 提交减少 GPU 命令 |
| **对话系统 Typewriter 效果** | 经典 RPG 表达方式；逐字显示 + 标点停顿增强文本节奏感；玩家可跳过（可见性优先） |
| **保留模式共存策略** | ImGui 用于编辑器/Debug/原型；保留模式用于产品级 UI；统一 UIManager 入口，渲染层不耦合 |
| **ImGui 优先消费输入事件** | EventBus 优先级 0；UI 交互优先级高于游戏逻辑；自然的"UI first"输入模型 |
| **UI 本地化走 LOC() 宏** | 强制所有 UI 文本通过本地化系统；编译期即可检测硬编码字符串；热切换语言即时生效 |
| **无障碍作为基础设施而非插件** | 从架构层支持 Announce/HighContrast/FocusNav；后续只需平台适配，无需重构 UI 代码 |

---

## 性能目标

| 指标 | 目标值 | 测试条件 |
|------|-------|---------|
| **UI Pass GPU 时间** | < 1ms | 1920×1080, 100 widgets |
| **UI 线程 CPU 时间** | < 2ms (BeginFrame + EndFrame) | 含 10 个 DamageNumber + 打字机效果 |
| **字体图集加载** | < 500ms | CJK 基础集 (~3000 glyphs) |
| **单帧新增 glyph** | < 0.1ms/glyph | 异步栅格化，同步上传 |
| **AnimFloat Tick** | < 0.01ms / 100 instances | MoveSystem 级别轻量 |
| **DamageNumber 投影** | < 0.05ms / 100 instances | SIMD 批量 WorldToScreen |

---

## 后续升级路径

若将来 UI 复杂度超出 ImGui 能力范围：
1. 当前 ImGui 方案保留做原型/Debug UI
2. 新增保留模式 UI（原设计文档的保留模式方案）
3. 两者共存——游戏逻辑不感知渲染后端

### 具体时间线

| Phase | 内容 |
|-------|------|
| **Phase 0** (当前) | ImGui 运行时 UI 基础框架、HUD、菜单、对话框、AnimFloat |
| **Phase 1** | SDF 字体、字体回退链、动态图集、Tween 库、Timeline 动画 |
| **Phase 2** | ECS 数据绑定、完整 Widget Library（Minimap, DamageNumber, Dialog, Inventory） |
| **Phase 3** | 保留模式框架搭建（Widget Tree + StyleSheet）；ImGui + Retained 共存 |
| **Phase 4** | 无障碍集成（ScreenReader、HighContrast）、RTL 文本支持 |
| **Phase 5** | 保留模式 UI 全面迁移（产品级 HUD、菜单）；ImGui 仅保留编辑器/Debug 用途 |

---

## 被依赖

- `11-editor.md` — 编辑器模式下共享 ImGui 上下文（仅 ImGui 上下文级别，非模块依赖）
- `10-scripting.md` — 脚本驱动 UI
- `27-localization.md` — 本地化文本
