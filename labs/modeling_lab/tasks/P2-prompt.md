# P2 交给 Codex 的提示词

在仓库根目录打开 Codex，粘贴下面整段。

```text
你是实现者，不是设计者。按文件执行，不做文件之外的任何事。

按顺序读：
1. labs/modeling_lab/README.md
2. labs/modeling_lab/DECISIONS.md（重点 D11、D12、D15、D24、D31、D55、D62、D64、D67、D83–D86）
3. labs/modeling_lab/STATUS.md（第 15 条是新路线图）
4. labs/modeling_lab/reference/README.md
5. labs/modeling_lab/tasks/P2-edit.md —— 你的任务

任务：在 labs/modeling_lab/r3/ 上按 P2-edit.md 实现：§1 层级隔离结构改造、§2 进出 Modeling、§3 点线面选择、
§4 组件变换、§5 删除与消融。

背景：用户发现 Object 下能点中面，Object 与 Modeling 状态串台。根因是 12 个文件各自判断层级、面选区不知道属于哪个层级。
§1 是结构改造：先做 §1，让已有 7 条测试全部通过，再做 §2 以后。§1 的"禁止判断层级"会被测试 grep 检查。

硬规则：
1. 只写 labs/modeling_lab/r3/ 和 labs/modeling_lab/STATUS.md。不许改其他文件，不许 git commit。
2. 外观唯一来源是 labs/modeling_lab/reference/。不许自己画图标；CSS 只能在 style/r3-additions.css 里新增。
   组件高亮颜色按 P2 §3 的色值。
3. 不加任何 P2 没写的功能。
4. 测试只用 page.mouse / page.keyboard；page.evaluate 只许读状态。不许放宽阈值、不许扩大白名单，已有测试的预期数字不许改。
   因字段改名或层级规则修改的旧断言，必须在 r3/ISSUES.md 逐条写明改了哪条、依据 P2 哪一节。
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
  node tests/isolation.cjs
  node tests/components.cjs

结束前：
- 在 r3/README.md 加「P2 人工检查清单」（≤ 10 步）。
- STATUS.md「交接记录」加一行 P2。

最终回复只写 4 段：
1. 改动 / 新建文件清单和行数
2. 九条测试最后一次运行的完整原始输出，不许总结
3. r3/ISSUES.md 本轮新增条目（含修改了哪些旧断言）
4. 没做到的 P2 条目，没有就写「无」
不许写"用户验收通过"。
```
