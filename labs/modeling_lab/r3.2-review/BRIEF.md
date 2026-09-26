# R3.2 复验任务（给 opencode / deepseek）

你是审阅者。**不许修改** `labs/modeling_lab/r3/` 及仓库任何已有文件，只能写 `labs/modeling_lab/r3.2-review/`。
**每完成一节立刻追加写进 `r3.2-review/REPORT.md`，不许停在中间。走不通的地方如实写，不许绕过。**

先读：`labs/modeling_lab/tasks/R3.2-shell-polish.md`、`labs/modeling_lab/r3.1-review/REPORT.md`（上轮问题）、
`labs/modeling_lab/r3/ISSUES.md`。上轮你写的审计脚本在 `labs/modeling_lab/r3.1-review/*.cjs`，可以复制到本目录复用。

## 1. 跑四条测试，原样贴输出
```
cd labs/modeling_lab/r3
node tests/geometry.mjs
node tests/story1.cjs
node tests/shell-parity.cjs
node tests/viewport-look.cjs
```

## 2. 测试是否放水（逐条 file:line）
- `shell-parity.cjs`：还有没有可见性过滤？图标白名单是否只剩 `dock` 缺 `delete`？
  内部元素对照是否覆盖 R3.2 §2 列出的全部选择器？位置 ≤ 2 px、四个计算样式完全相等？
  opacity 白名单列了哪些元素（完整列出），每个是否真的是 R3 范围外的 disabled 元素？
  是否有选中态对照（R2 选 Wall_Module_A / R3 选 Block_01，比较 right 区域）？
- `viewport-look.cjs`：阈值是否与 R3.2 §1.5 一致（像素 > 10 且 ≥ 3%；5 条扫描线各 ≥ 4 次起伏；
  3 面平均亮度 70–200、两两差 ≥ 20；面内标准差 ≤ 12）？采样点是否用相机矩阵投影（而不是写死坐标）？
- 对比上轮：Codex 有没有改测试预期值或放宽阈值来换通过。

## 3. 独立复查（不信任测试）
- 重跑你上轮的 `audit-icons`（全 DOM 含隐藏）和 `audit-cascade3`（计算样式）：上轮的 `bevel`/`check` 缺失、
  12 个选择器计算值差异、modebar 7 px 偏移、dock 抓手 11 px 是否都已消失？逐项写「已修 / 未修」。
- P1–P8 每条给证据（file:line 或实测值）。

## 4. 看图
- 打开 `r3/test-output/viewport/` 的截图和采样框，看网格是否清晰铺到远处、红/蓝轴线、三个面明暗是否分得开、
  背景是否深灰。
- 自己截一张 R3 1920×1040、走完故事 1、Object 层级的整屏图存为 `r3.2-review/r3-after-story.png`，
  与 `labs/modeling_lab/r3.1-review/r3-after-story.png` 对比，写视口前后变化；
  再与 `labs/modeling_lab/prototype/duct_modeling_r2_preview.png` 对比外壳，列出仍然存在的差异（≤ 10 条，已知的范围差异不算）。

## REPORT.md 格式（≤ 130 行）
```
# R3.2 复验报告
## 1. 测试输出（原样）
## 2. 测试是否放水
## 3. 上轮问题逐项（已修 / 未修 + 证据）
## 4. 视觉（视口 + 外壳）
## 5. 结论：外壳能否算"照搬 R2"（是 / 否）；视口观感是否达标（是 / 否）；各三句理由
```
