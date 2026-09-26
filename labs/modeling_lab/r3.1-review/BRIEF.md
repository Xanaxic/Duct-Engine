# R3.1 复验任务（给 opencode / deepseek）

你是审阅者。**不许修改** `labs/modeling_lab/r3/` 及仓库任何已有文件，只能写 `labs/modeling_lab/r3.1-review/`。
**每完成一节立刻追加写进 `r3.1-review/REPORT.md`，不许停在中间。走不通的地方如实写，不许用穷举绕过。**

先读：`labs/modeling_lab/tasks/R3.1-shell-and-feel.md`（含文末修订）、`labs/modeling_lab/reference/README.md`、
`labs/modeling_lab/r3/ISSUES.md`。

## 1. 跑测试，原样贴输出
```
cd labs/modeling_lab/r3
node tests/geometry.mjs
node tests/story1.cjs
node tests/shell-parity.cjs
```

## 2. 检查 shell-parity 测试是否放水（逐条给 file:line）
- 图标集合比较：是否只比较"可见"图标？R2 有、R3 没有的图标**完整列出**（图标名 + 所在区域）。
  按修订 R2，只允许缺 `delete`（来自 Asset Browser 的 Trash）。其他任何缺失都算 FAIL。
- 像素阈值是否是 §4.2 的"每通道差 > 16 算不同，每区域 ≤ 3%"？有没有被放宽、跳过某些区域？
- 矩形误差是否 ≤ 4 px？
- 贴出 shell-parity 输出里每个区域的：矩形差值、像素差异比例。

## 3. 看图
打开 `r3/test-output/parity/` 里的 R2 / R3 区域裁剪图和差异图，**逐区域**写：像 / 不像（哪里不像）。
重点看：图标是否和 R2 一样（形状、粗细、大小），Toolbox 按钮样式，字体和间距。
另外自己截一张 R3 在 1920×1040、Object 层级、执行完故事 1 后的整屏图存为 `r3.1-review/r3-after-story.png`，
和 `labs/modeling_lab/prototype/duct_modeling_r2_preview.png` 并排对比，写 10 条以内最明显的差异。

## 4. 代码抽查（file:line）
- R3 里是否还有自绘 SVG 或 Unicode 符号图标：`rg "<path|<circle|↖|✥|↻|◇|⬡|✂|▢|◯" labs/modeling_lab/r3/src labs/modeling_lab/r3/index.html`
  （`src/icons.js` 除外）。
- `src/icons.js` 与 `reference/r2-icons.js` 的 ICONS 内容是否逐字相同（写个脚本比对，贴结果）。
- `style/` 下的 CSS 是否只是 `reference/r2-style.css` 的拆分：抽 20 条选择器比对数值；`r3-additions.css` 是否覆盖了 R2 规则。
- B1–B5 是否修了：每条给证据。
- 视口 §2：选中边是否开了深度测试；门洞在默认相机下是否可见（看你的截图）。

## REPORT.md 格式（≤ 150 行）
```
# R3.1 复验报告
## 1. 测试输出（原样）
## 2. shell-parity 是否放水
## 3. 视觉对照（区域 | 像/不像 | 说明）+ 整屏差异 ≤10 条
## 4. 代码抽查
## 5. 结论：外壳能否算"照搬 R2"（是 / 否 + 三句理由）
```
