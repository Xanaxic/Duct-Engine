# R3.3 复验任务（给 opencode / deepseek）

你是审阅者。**不许修改** `labs/modeling_lab/r3/` 及仓库任何已有文件，只能写 `labs/modeling_lab/r3.3-review/`。
**每完成一节立刻追加写进 `r3.3-review/REPORT.md`，不许停在中间。走不通的如实写，不许绕过、不许穷举坐标。**

先读：`labs/modeling_lab/tasks/R3.3-hollow.md`（全部，含 §1.5 和 §3.5）、`labs/modeling_lab/DECISIONS.md` 的 D71–D77、
`labs/modeling_lab/r3/ISSUES.md`、`labs/modeling_lab/r3/README.md` 的「Hollow 人工检查清单」。

## 1. 跑五条测试，原样贴输出
```
cd labs/modeling_lab/r3
node tests/geometry.mjs
node tests/story1.cjs
node tests/shell-parity.cjs
node tests/viewport-look.cjs
node tests/hollow-feel.cjs
```

## 2. 测试是否放水（逐条 file:line）
- `hollow-feel.cjs` 是否覆盖 R3.3 §4 的**每一步**（1、2、3、4、4b、4c、5、6、6b、6c、6d、6e、6f、7、8）？缺哪步写哪步。
- 第 4 步是否断言厚度**正好 0.64**（不是"≠0"）？第 1 步是否真把鼠标移到了视口右边缘？
- 第 3 步手柄位置是否由相机矩阵投影得到（不许写死坐标）？
- ISSUES.md 里列出的"改了哪些旧断言"：逐条判断是否真的与 D71–D77 冲突，还是借机放宽。
- 其他四条测试与 R3.2 相比有没有被放宽（阈值、白名单、删步骤）。

## 3. 新手亲手试（最重要）
**不读 `r3/src/`，不用 `page.evaluate`，不用 `__r3Read`。** 只看截图、tooltip、状态栏。每一步先截图、看图、再决定点哪。
截图存 `r3.3-review/shots/NN-说明.png`。1920×1040。

A. 照 `r3/README.md` 的「Hollow 人工检查清单」逐步做，每步写：做了什么 | 看到什么 | 符合清单吗。
B. 不看清单，只凭界面完成：做一个盒子 → 变成空心、墙厚 0.32 m → 确认。记录每个犹豫点。
C. 刻意犯错，每条写屏幕反馈：
   - 什么都没选就点 Hollow；什么都没选就按 H；什么都没选就按 F
   - 点 Hollow 后把鼠标在视口里乱晃，看厚度变不变
   - 点 Hollow 后点 Opening；点 Hollow 后点灰掉的 Cylinder
   - Hollow 确认后在视口里多点几下、拖几下，看会不会多出物体
   - 撤销到空场景，看 LAST OPERATION 还在不在
D. 看手柄：它在哪面墙上？圆点和标签看得清吗？悬停和拖动时光标有没有变？相机飞行时手柄跟不跟？
E. 看反馈：按钮按下态、进行中高亮、按钮右上角快捷键标签（悬停时）、状态栏每个阶段的文字。
F. 网格：空场景默认相机，远处还糊不糊？

## REPORT.md 格式（≤ 130 行）
```
# R3.3 复验报告
## 1. 测试输出（原样）
## 2. 测试是否放水
## 3. 新手亲手试（A–F，表格 + 截图文件名）
## 4. R3.3 逐条（C1–C6、§1.5 各项、§2、S1–S3、U1–U5）：做到 / 没做到 / 部分 + 证据（截图或屏幕现象）
## 5. 结论：用户照清单能否顺利用 Hollow（能 / 不能）；最影响手感的 3 个问题
```
