# STATUS — 进度与交接

> 每次工作结束前更新本文件。接手者读完 README.md 后直接看这里。

## 当前阶段

当前原型为 [`studio/`](studio/README.md)，与本目录 README 的入口一致。最新交付记录为
2026-09-28 的 Studio 更新（见下方第 23 条）；实际操作和已知限制见 Studio README。
旧 `r3/`、P1/P2/A1 任务及下面的推进过程保留为历史记录，不作为当前 Studio 的实施指令。
本次只同步入口登记，不新增运行、测试或人工验收结论。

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

## 原型推进记录（按时间）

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
8. **当前：`tasks/R3.2-shell-polish.md`**（P1–P8 机械修补 + V1–V3 视口观感 + 修 shell-parity 放水、加内部元素与选中态对照、新增 viewport-look 测试）。

9. ~~R3.2 交付 + 复验~~ → `r3.2-review/REPORT.md`：外壳判定为照搬 R2（图标 / CSS 顺序 / 内部元素 / 选中态全等），视口达标，
   四条测试通过且未放水。Claude 看图额外发现：16 cm 次网格线在全视口过密，远处有摩尔纹（待用户定）。
10. ~~用户人工走故事 1~~ → **不可用**：Hollow 厚度随鼠标进视口乱变（规格 §4.2 本身错误）、Toolbox 上左键不能确认；
    Opening 预览框飘出墙面、无引导、无快捷键；按钮无按下 / 进行中反馈。结论：自动测试不能代替手感验证。
    → 锁定 D71–D76（动词手感规则）。网格次线过密待一起修。
11. 用户选 A（一次一个动词、每个由用户亲手试），实现交给 Codex。新增 D77（空选区按 F 不动）。
12. ~~R3.3 交付 + 复验~~ → `r3.3-review/REPORT.md`：五条测试通过；新手照清单与盲做都能完成 Hollow。
    剩 3 个问题：动词进行中点灰按钮无原因反馈（U2 部分）；点空白后第一次 Ctrl+Z 只恢复选择、看似撤销失效；
    已 Hollow 的盒子选中时 Hollow 提示 `select one or more boxes`（文案错）。
    opencode 自动复验不稳定，暂停；改由用户亲手测。
13. ~~用户亲手试 R3.3~~ → 手柄不明显、鼠标调不了厚度；Opening 转视角后预览框错位（叠加层不随相机重画）。
    → 锁定 D78–D81（调整中 / 已完成两态、叠加层每帧重投影、撤销提示），D71–D73 追加修订。
14. ~~R3.4~~ → 用户亲手试：「还行」。已提交。
15. 用户指出：几轮都在修 bug，基础操作（变换、多选、点线面、快捷键）一个都不能用。原因是 R3 范围只定了故事 1，
    顺序排反了。**新路线图（用户认可方向）**：
    - 阶段 1 能摆：物体变换（数据层）、Q/W/E/R 工具与手柄、Shift 多选、框选、删除、`/` 专注、Object 层级快捷键
    - 阶段 2 能改：Tab 进 Modeling、点线面 1/2/3、悬停预高亮、循环 / 环 / 相连选择、G/R/S 模态变换、删除 / 消融
    - 阶段 3 能造：Extrude、Inset、Bevel、Loop Cut（故事 2）→ Bridge、Sew、Merge、Spin（故事 3）
    - 阶段 4 补齐：Primitive 四种、Clip、Opening 引导
    - 阶段 5 收尾：尺度参照、X-Ray、Mesh Health、Tris
    规矩：每轮必须带一个用户能亲手用上的新能力，bug 跟着新能力一起修；用户点头才进下一轮。
16. ~~P1 交付~~（Codex）。ISSUES 9 条中「专注时滚轮绕转」源于 01 的笔误 → 用户选 A：锁定 D82，Claude 直接改 `src/input.js`
    （中键绕转、Shift+中键平移、专注时滚轮推拉），`overlay-follow.cjs` 平移步骤改为 Shift+中键并新增绕转断言。
17. ~~用户亲手试 P1~~ → Codex 按用户试用修了 Object 悬停与视口焦点；七条测试通过；已提交。
    用户发现 Object / Modeling 状态串台风险 → Claude 定 D83–D86（输入按层级路由、选区分存、撤销带层级、只读当前层级）。
    用户授权：交互细节由 Claude 按心流直接拍板。
18. ~~P2 层级隔离 + 能改~~ → 九条本地脚本通过；交互手感与视觉仍待用户人工检查，处理记录见 `r3/ISSUES.md`。
    Claude 复核 ISSUES：循环选 / 环选语义做反 → D87，Claude 直接修 `component-select.js`，测试改为钉死具体边；
    退出专注只恢复目标点不恢复位置 → D88，Claude 修 `arrange.js`；D89、D90 确认 Codex 的处理。
19. ~~用户亲手试 P2~~ → 用户失去掌控感：分不清什么做了、什么能触发。实现者换为 Astra。
    Claude 写 `WHAT-WORKS.md`（功能 → 触发方式 → 状态，含 X1–X7 已知问题；X1 中文输入法下快捷键全失效已实测）。
20. **当前：`tasks/A1-see-what-you-edit.md` + `tasks/A1-prompt.md`（Astra，一项一项交付、用户逐项确认）**。
    顺序：输入法 → 编辑框架 → 循环预览 → 删除菜单位置 → 去网页味 → 视口体积感。P3 等 A1 完成后再做。

21. **2026-09-27 用户全权交给 Claude：直接写代码，交付最终成品**（不再转手给其他模型）。
    - 已提交基线 `d7aabf94`：Astra 的编辑框架 / Toolbox 修复 / 变换反馈，10 条测试全过。
    - **下一步（按顺序，Claude 自己做）**：
      1. 快捷键改用 `event.code`（中文输入法下失效，X1）。需要改的位置：`handlers/global.js:89`、`handlers/modeling.js:77`、
         `handlers/object.js:66`、`component-transform.js:105`；数字输入仍用 `event.key`
      2. 循环 / 环选悬停预览 + 可循环拓扑的演示网格（X3）
      3. 删除菜单放在鼠标右下方、不挡选区，数字键选项（X4）
      4. 去网页味：R2 深色 tooltip 替换 `title`、自绘下拉框、去掉数字框箭头、按钮按下态（X5、X6）
      5. 视口体积感：补光、描边、接触阴影（X7）
      6. P3 动词：Extrude、Inset、Bevel、Loop Cut，然后 Bridge、Sew、Merge、Spin
    - 每完成一项：跑全部测试 → 更新 `WHAT-WORKS.md` → 提交。

22. **2026-09-27 交付 `studio/`**：用户授权后 Claude 从零重建，不沿用 R3 代码。
    - 自研网格内核：extrude、inset、bevel、loop cut、merge、delete、dissolve，以及 hollow、opening（门会切掉门槛）。
    - 视口：跟随相机的灯光、GTAO、选中轮廓、自适应网格、常驻编辑线框、按住 Alt 预览循环选。
    - 按物理键匹配快捷键（中文输入法下可用）；工具键 Q W E T，自由变换 G R S。
    - 使用 Duct 真实配色、字体和图标；操作面板可以重跑上一次操作。
    - 测试：kernel 19 项、accept 21 项全部通过。已知限制见 `studio/README.md`。

23. **2026-09-28 studio v3**（用户全权授权、睡前需求）：命令注册表统一驱动 Toolbox / 右键菜单 / 主菜单 / 快捷键；
    右键单击 = 上下文菜单、右键拖动 = 飞行；Blender 式 header（方向、轴心、吸附、软选择、着色、X-Ray、Overlays）；
    统计信息移入视口 HUD；原点可见可编辑（D 编辑轴心、Set Origin）；Split（撤销 Join）、Mirror 复制 / 翻转、To Floor；
    新增 Terrain + 雕刻笔刷（raise / lower / smooth / flatten / noise，内外圈、力度）、Clip、Knife、Spin、Sew、UV（world / face / fit / transform）；
    保存 / 打开 .duct.json、自动保存恢复、OBJ 导出、拖放打开。全部测试通过（9 套，共 125 项）。详见 `studio/README.md`、`studio/PLAN-v3.md`。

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
| 2026-09-26 | Codex (实现者) | R3.2 P1–P8、V1–V3 与测试修正；四条本地脚本通过，未提交；人工视觉检查未进行。 |
| 2026-09-26 | Codex (实现者) | 按用户截图收近细网格并修地平线轴线扩散；右键改为原地转头，验证 WASD 与 F 聚焦；未提交。 |
| 2026-09-26 | opencode (deepseek-v4.1-flash) | R3.2 复验 → `r3.2-review/REPORT.md` |
| 2026-09-26 | Claude (Opus) | 用户试用 R3 不可用 → 锁定 D71–D77，写 R3.3（只做 Hollow） |
| 2026-09-26 | opencode (deepseek-v4.1-flash) | 新手可用性探查 → `r3-usability/REPORT.md`（结论：新手无法独立完成故事 1）；U1–U5 并入 R3.3，Opening 相关留下一轮 |
| 2026-09-27 | Codex (实现者) | R3.3 公共手感、Hollow 手柄与预览、F/网格/状态栏小修；新增 Hollow 真实输入测试与人工检查清单，未提交；用户人工检查待执行。 |
| 2026-09-27 | Claude (Opus) | 用户试 R3.3 → D78–D81，写 R3.4 |
| 2026-09-27 | Codex (实现者) | R3.4 Hollow 调整中 / 已完成两态、叠加层每帧重投影及 M1–M3；六条本地测试通过，未提交；用户人工检查待执行。 |
| 2026-09-27 | Codex (实现者) | P1 能摆：局部网格与物体变换、Object 多选/框选、变换手柄、Inspector、复制删除专注与快捷键；七条本地测试通过，未提交；用户人工检查待执行。 |
| 2026-09-27 | Claude (Opus) | D82 相机键位；直接修 `input.js` 滚轮 / 中键；补 overlay-follow 断言 |
| 2026-09-27 | Claude (Opus) | D83–D86 层级隔离；写 P2 |
| 2026-09-27 | Codex (实现者) | P2 输入路由、分层选区/历史、Modeling 点线面选择与组件变换、删除/消融；九条本地脚本通过；用户人工检查待执行。 |
| 2026-09-27 | Claude (Opus) | P2 复核：D87 修循环 / 环选语义，D88 修退出专注相机，D89–D90 确认 |
| 2026-09-27 | Codex | 按用户反馈修 Modeling 可见点边、拾取、手柄、变换反馈与输入归属；原九条回归及双分辨率 usability 检查通过，待用户重试；未提交。 |
| 2026-09-27 | Claude (Opus) | 写 WHAT-WORKS.md 与 A1（交给 Astra） |
| 2026-09-27 | Claude (Opus) | 重建 `studio/` 并交付 |
| 2026-09-28 | Claude (Opus) | studio v3：命令注册表、右键菜单、header、雕刻、Clip / Knife / Spin / Sew、UV、保存读取 |
