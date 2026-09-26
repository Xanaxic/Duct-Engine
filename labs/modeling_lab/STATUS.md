# STATUS — 进度与交接

> 每次工作结束前更新本文件。接手者读完 README.md 后直接看这里。

## 当前阶段

设计已锁定；R3 故事 1 原型代码在 `r3/`，等待用户人工检查。

## 已完成

- 2026-09-26：与用户讨论并锁定心智模型、建模语言、第一版 12 个动词（见 DECISIONS.md）。
  落地 README / DECISIONS / 01 / 02 / 03；04 布局为提议稿；05 用户故事为占位。
- 2026-09-26：用户审过 01–03。锁定 Toolbox 布局（D41, D43–D45）、Primitive 加 Wedge（D36）、
  网格合法性三道防线与 n-gon（D50–D54，写入 02 末节）。04 重写。
- 2026-09-26：写完 05 三个用户故事初稿，发现问题 F1–F10（见 05 文末），等用户逐条拍板。
  其中 F7 = Q3，F8 = Q2，F10 = Q1。
- 2026-09-26：用户全部同意 F1–F10 → 写入 D37–D39、D55–D56、D60–D64；动词增至 13 个（Opening）。
  已同步修订 02 / 03 / 04 / 05。Q1–Q3 关闭。
- 2026-09-26：D40 锁定。用户让 GPT 做了 `prototype/duct_modeling_r2.html`（单文件，未提交），
  Claude 审阅结论：外壳可作视觉参考；三个用户故事均走不通（Hollow/Sew/Spin 未实现、Bevel 仅盒体全边、
  材质仅按物体）；185 KB 压缩单文件不可接手；测试脚本未入库；UI 有中文。建议 R3 只做故事 1。
  Q5 快捷键核对完成。
- 2026-09-26：用户拍板 Q5 → D65–D70（右键飞行、`Esc` 取消、方案 A、`Alt+E`）。02 / 04 已改。
- 2026-09-26：按 `tasks/R3-story-1.md` 实现 `r3/` 的故事 1；几何与 Playwright 脚本本地通过，人工检查待用户执行。
- 2026-09-26：按 `tasks/R3.1-shell-and-feel.md` 接入 R2 外壳、图标和 CSS，修复视口显示及 B1–B5；
  几何、双分辨率故事和区域像素对照脚本本地通过，人工视觉检查待执行；冲突见 `r3/ISSUES.md`。

## 下一步（按顺序）

1. ~~用户审阅 01–03~~（完成）。
2. ~~D40 锁定~~；D42 尺度参照仍待定（Q4）。
3. ~~写 05 用户故事并拍板 F1–F10~~（完成）。
4. ~~原型范围~~ → 已写 `tasks/R3-story-1.md`（只做故事 1，浏览器 ES modules + 本地 Three.js）。
5. ~~R3 交付 + 复验~~ → `r3-review/REPORT.md`（opencode/deepseek）：几何与生命周期基本 PASS；
   外壳没照 R2、视口橙边穿透、Block 负向法线、门难拖、LAST OPERATION 不隐藏 / 要失焦、Toolbox 分组错。
6. **当前：`tasks/R3.1-shell-and-feel.md` + `tasks/R3.1-prompt.md`**。用户反馈 UI 与 R2 完全不一致、图标被简化 →
   已把 R2 图标（97 个）/ CSS / 外壳标记 / logo 逐字抽到 `reference/`，R3.1 强制原样使用，并加图标集合 + 像素差异测试。
   交付后用 opencode 按 R3.1 §4 复验。

7. ~~R3.1 交付 + 复验~~ → `r3.1-review/REPORT.md`：图标逐字相同、CSS 规则 493/493 相同、B1–B5 修好、双分辨率故事 1 通过；
   但 CSS 级联顺序被打乱（12 个选择器计算值不同）、图标占位丢 class（modebar 右移 7 px）、shell-parity 用可见性过滤放水。
8. **当前：`tasks/R3.2-shell-polish.md`**（P1–P8 机械修补 + 修 shell-parity 放水、加内部元素与选中态对照）。

## 未决问题

| # | 问题 | 来源 |
|---|---|---|
| ~~Q1~~ | ~~选择是否进 undo~~ → D64 | 02 |
| ~~Q2~~ | ~~Block 中 `Tab` 冲突~~ → D62 | 03 |
| ~~Q3~~ | ~~Spin 默认轴~~ → D61 | 03 |
| Q4 | 玩家尺度参照的具体数值（身高、跳高、门宽、台阶）与样式 | 01 / D42 |
| Q7 | Opening 遇到非矩形或不连通的两面投影重叠时，矩形洞口应如何约束；R3 只覆盖盒体及带共线点的墙面 | R3 §4.3 / r3/ISSUES.md |
| ~~Q5~~ | ~~快捷键冲突~~ → D65–D70（核对记录保留在下表） | 02 |

**Q5 核对结果**（编辑器唯一绑定表：`engine/ui/editor_framework/editor_builtin_actions.cpp`）

| 02 的键 | 编辑器现状 | 冲突 |
|---|---|---|
| `G/R/S` 模态变换 | `Q/W/E/R` = Select/Move/Rotate/Scale 工具；`R` = Scale | **冲突**：`R` 含义相反 |
| `E` Extrude | `E` = Rotate 工具 | **冲突** |
| 动词中右键 = 取消 | 右键按住 = 飞行导航 | **冲突** |
| `Ctrl+Shift+Z` 重做 | 只有 `Ctrl+Y` | 不冲突，可两个都绑 |
| `Shift` 精细 / `Ctrl` 临时吸附 | 编辑器提示文字含义相同（未实现） | 一致 |
| `Tab` `F` `/` `1-3` `B` `I` `L` `Ctrl+B/R/L/A/I` `Alt+点击` | 未绑定 | 空闲 |
| `Shift+点击` 加选 | 编辑器视口 / 层级不读修饰键，无多选 | 不冲突，但嵌入编辑器时是 D11 的缺口 |
| ~~Q6~~ | ~~调整面板位置、Toolbox 形态~~ → 已由 D43 解决；尺度参照开关位置并入 Q4 | 04 |

## 交接记录

| 日期 | 谁 | 做了什么 |
|---|---|---|
| 2026-09-26 | Claude (Opus) | 讨论 + 首批设计文档 |
| 2026-09-26 | GPT | `prototype/duct_modeling_r2.html` + 测试报告（测试脚本未入库）；未更新 STATUS |
| 2026-09-26 | Codex (实现者) | 新建 `r3/` 故事 1 原型、几何及真实输入测试；未提交；人工检查未进行 |
| 2026-09-26 | opencode (deepseek-v4.1-flash) | R3 复验 → `r3-review/REPORT.md` + 截图 |
| 2026-09-26 | Claude (Opus) | 核对复验截图，写 `tasks/R3.1-shell-and-feel.md` |
| 2026-09-26 | Claude (Opus) | 抽取 `reference/`（R2 图标、CSS、外壳、logo）；R3.1 §1 改为机械照搬 + 像素对照 |
| 2026-09-26 | Codex (实现者) | R3.1 外壳与手感修补；三条本地测试通过；记录 R2/R3.1 对照冲突，未提交，人工视觉检查待执行 |
| 2026-09-26 | opencode (deepseek-v4.1-flash) | R3.1 复验 → `r3.1-review/REPORT.md` |
| 2026-09-26 | Claude (Opus) | 核对截图，写 `tasks/R3.2-shell-polish.md` |
