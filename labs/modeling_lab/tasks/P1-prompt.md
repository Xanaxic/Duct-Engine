# P1 交给 Codex 的提示词

在仓库根目录打开 Codex，粘贴下面整段。

```text
你是实现者，不是设计者。按文件执行，不做文件之外的任何事。

按顺序读：
1. labs/modeling_lab/README.md
2. labs/modeling_lab/DECISIONS.md（重点 D11、D13–D17、D23、D62、D64–D67、D77–D81）
3. labs/modeling_lab/STATUS.md（第 15 条是新路线图）
4. labs/modeling_lab/reference/README.md
5. labs/modeling_lab/tasks/P1-arrange.md —— 你的任务

任务：在 labs/modeling_lab/r3/ 上按 P1-arrange.md 实现阶段 1「能摆」：§1 物体变换数据层、§2 选择、
§3 变换工具、§4 Inspector 可编辑、§5 删除 / 复制 / 专注、§6 快捷键。只做 Object 层级，Modeling 层级不许改。

背景：用户说几轮都在修 bug，移动、旋转、缩放、多选、快捷键都不能用。本轮必须让这些基础操作真正可用。
§1 是底层改动（顶点改为局部坐标），先做 §1 并让原有测试全部通过，再做后面的。

硬规则：
1. 只写 labs/modeling_lab/r3/ 和 labs/modeling_lab/STATUS.md。不许改其他文件，不许 git commit。
2. 外观唯一来源是 labs/modeling_lab/reference/。不许自己画图标；CSS 只能在 style/r3-additions.css 里新增。
   手柄是 three.js 三维物体，颜色按 P1 §3 的色值。
3. 不加任何 P1 没写的功能。
4. 测试只用 page.mouse / page.keyboard；page.evaluate 只许读状态。不许放宽阈值、不许扩大白名单，已有测试的预期数字不许改。
   与 P1 冲突而修改的旧断言，必须在 r3/ISSUES.md 逐条写明改了哪条、依据哪一节。
5. 界面文字全部英文。除 src/icons.js 外，每个文件 ≤ 400 行、每行 ≤ 140 字符。
6. 没写到的行为不许发明，写进 r3/ISSUES.md（章节 | 问题 | 处理），继续。

本地执行并确保全部通过：
  cd labs/modeling_lab/r3
  node tests/geometry.mjs
  node tests/story1.cjs
  node tests/shell-parity.cjs
  node tests/viewport-look.cjs
  node tests/hollow-feel.cjs
  node tests/overlay-follow.cjs
  node tests/arrange.cjs

结束前：
- 在 r3/README.md 加「P1 人工检查清单」（≤ 10 步）。
- STATUS.md「交接记录」加一行 P1。

最终回复只写 4 段：
1. 改动 / 新建文件清单和行数
2. 七条测试最后一次运行的完整原始输出，不许总结
3. r3/ISSUES.md 本轮新增条目（含修改了哪些旧断言）
4. 没做到的 P1 条目，没有就写「无」
不许写"用户验收通过"。
```
