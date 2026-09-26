# R3 交给 Codex（6-sol）的提示词

> 用法：在仓库根目录 `D:\project\Duct Engine` 打开 Codex，粘贴「提示词正文」。
> 完成后让 Claude（或接手者）按 R3 §7 复验，不以 Codex 报告为准。

## 提示词正文

```text
你是实现者，不是设计者。按文件执行，不做文件之外的任何事。

按顺序读：
1. labs/modeling_lab/README.md
2. labs/modeling_lab/DECISIONS.md
3. labs/modeling_lab/02-modeling-language.md
4. labs/modeling_lab/05-user-stories.md（只看故事 1）
5. labs/modeling_lab/tasks/R3-story-1.md —— 你的任务，唯一的需求来源，逐条执行

任务：在 labs/modeling_lab/r3/ 实现 R3-story-1.md 的全部内容。

硬规则：
1. 只写 labs/modeling_lab/r3/ 和 labs/modeling_lab/STATUS.md。不许改其他任何文件，不许 git commit。
2. 只做 R3 §1「要做」表里的内容。其余工具按钮保留位置、变灰，tooltip 只写 Not in R3。
3. 界面文字全部英文，包括 tooltip、toast、状态栏。
4. 按 R3 §2 的文件表拆分；每个文件 ≤ 400 行，每行 ≤ 140 字符；不打包、不压缩。
5. 所有动词走 src/verb.js 的统一生命周期（R3 §3）；动词文件不许自己监听键盘或鼠标。
6. R3 §7.1 的预期数字不许改。对不上就改实现；确信是任务文件算错，写进 r3/ISSUES.md 附推导。
7. tests/story1.cjs 只用 page.mouse / page.keyboard 真实输入；page.evaluate 只许读状态做断言。
8. 任务没写到的行为不许发明：写进 r3/ISSUES.md（R3 章节 | 问题 | 你的处理），做最简单的处理，继续。
9. 视觉参考 labs/modeling_lab/prototype/duct_modeling_r2.html 的颜色、字号、面板比例、图标风格。
   不许复制它的代码结构或功能。

本地执行并确保通过：
  cd labs/modeling_lab/r3
  npm install
  npx playwright install chromium   （如果需要）
  node tests/geometry.mjs
  node tests/story1.cjs

结束前：
- 按 R3 §8 更新 labs/modeling_lab/STATUS.md（「已完成」一条、「交接记录」一行、新未决问题）。
- 最终回复只写 4 段：
  1. 新建文件清单和各自行数
  2. 两条测试命令最后一次运行的完整原始输出，不许总结
  3. r3/ISSUES.md 全文
  4. 没做到的 R3 条目，没有就写「无」
- 不许写"用户验收通过"或"完全符合"。
```
