# R3 复验任务（给 opencode / deepseek）

你是**审阅者**，不是实现者。**不许修改** `labs/modeling_lab/r3/` 以及仓库里任何已有文件。
你只能写 `labs/modeling_lab/r3-review/` 目录。

## 先读

1. `labs/modeling_lab/tasks/R3-story-1.md` —— 验收标准，逐条对照
2. `labs/modeling_lab/DECISIONS.md` —— D 编号的含义
3. `labs/modeling_lab/r3/ISSUES.md`、`labs/modeling_lab/r3/README.md`
4. `labs/modeling_lab/prototype/duct_modeling_r2_preview.png` —— R2 的外观（视觉参考基准）

## 要做的事

### A. 跑测试（原样粘贴输出）
```
cd labs/modeling_lab/r3
node tests/geometry.mjs
node tests/story1.cjs
```

### B. 读测试代码，判断测试是否"作弊"
- `tests/story1.cjs` 有没有用 `page.evaluate` **改状态或触发操作**（只允许读状态做断言）？逐处列出 evaluate 调用及其用途。
- `tests/geometry.mjs` 的预期数字是否和 R3 §7.1 表完全一致（27 面门、30 面窗、Hollow 12 面、内壳坐标、夹紧 1.59、洞口坐标）？

### C. 亲手走一遍故事 1 并截图
启动 `node serve.cjs`（端口 4390），用 Playwright 写一个**临时脚本放在 r3-review/ 里**，
在 1920×1040 下用真实鼠标键盘走 R3 §7.2 的步骤，**每一步截图**存到 `r3-review/shots/NN-name.png`。
另外截：初始界面、Object 层级 Toolbox、Modeling 层级 Toolbox、悬停一个灰掉的按钮、打开 Tris 开关。

然后**看图**，逐项回答：
1. 和 R2 预览图相比，布局是否对得上：标题栏/菜单、工作区标签、模式栏、左侧竖条、Toolbox（约 200–280 px，图标网格）、
   视口、右侧 Hierarchy + Inspector、底部 Asset Browser、状态栏。**逐个区域**说：有 / 缺 / 走样（怎么走样：尺寸、间距、对齐、颜色、字号、图标）。
2. Toolbox 底部是否固定 LAST OPERATION 区（D43），空闲时是否隐藏。
3. 灰掉按钮 tooltip 是否是 `Not in R3`。
4. 界面上有没有任何中文字符。
5. 视口里的几何是否看得清：门洞是否可见、材质是否只贴在一个面、Hollow 预览是否有内壳虚线。

### D. 代码对照 R3 规格（每条给 file:line 证据）
| 检查 | 规格 |
|---|---|
| 文件 ≤ 400 行、行 ≤ 140 字符、无压缩 / 无大块 base64 | §2 |
| 所有动词经 `verb.js`；`verbs/*.js` 里没有 addEventListener / 键盘处理 | §3 |
| 提交走 validate，失败不入历史；未改变几何不入历史 | §3 |
| `Esc` 取消；右键不取消而是飞行 | §3, D65 |
| 敲过数字的字段不再跟随鼠标 | §4.1 |
| LAST OPERATION 修改替换同一步历史 | §3 |
| Opening 做了 T 接缝消除（两个方向） | §4.3 |
| 拖材质遵守 D63（悬停面在选区内→贴整个选区） | §5 |
| 世界对齐 UV 投影规则 | §5 |
| 选择进 undo 且连续合并 | D64 |
| §1「不做」清单里的东西有没有被偷偷做了（范围膨胀） | §1 |

### E. 评估 ISSUES.md
对每条 ISSUE 说：处理合理 / 不合理（为什么）。

## 交付：`labs/modeling_lab/r3-review/REPORT.md`

格式固定，**总长 ≤ 200 行**：
```
# R3 复验报告
## 1. 测试输出（原样）
## 2. 测试是否作弊
## 3. 视觉对照（逐区域表格：区域 | R2 | R3 | 结论 | 截图文件）
## 4. 代码规格对照（表格：检查 | 结论 PASS/FAIL/PARTIAL | 证据 file:line）
## 5. ISSUES 评估
## 6. 最严重的 5 个问题（按严重度排序，每条一句话 + 证据）
```
只写你看到的事实。不确定就写"未验证"。不要写总结性的夸奖。
