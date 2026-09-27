# A1 交给 Astra 的提示词

在仓库根目录打开 Astra，粘贴下面整段。

```text
你接手一个 HTML 建模原型：labs/modeling_lab/r3/（Three.js，无打包，node serve.cjs → http://127.0.0.1:4390）。

先按顺序读：
1. labs/modeling_lab/README.md
2. labs/modeling_lab/WHAT-WORKS.md —— 当前真实状态，先读这个
3. labs/modeling_lab/DECISIONS.md
4. labs/modeling_lab/tasks/A1-see-what-you-edit.md —— 你的任务

背景：用户已经对这个原型失去掌控：分不清什么做了、什么能触发、什么是摆设。前一个实现者严格按字面执行，测试全过，
但"一看就该这样"的东西没做出来（边模式没有线框、删除菜单挡住目标、全是浏览器原生控件）。
你的判断标准是 Blender / Hammer 的真实手感，不是规格字面。

工作方式：
- 按 A1 的 §1 → §6 一项一项做。每做完一项就停下，告诉用户：打开哪里、按什么、应该看到什么。等用户说 OK 再做下一项。
- 每项做完更新 WHAT-WORKS.md 对应行，保证它和实际一致。
- 细节自己按"专业编辑器的样子"判断，做了什么决定写进 r3/ISSUES.md。

规则：
- 只改 labs/modeling_lab/r3/、labs/modeling_lab/WHAT-WORKS.md、labs/modeling_lab/STATUS.md。不许 git commit。
- 外观来源是 labs/modeling_lab/reference/（R2 的图标和 CSS），图标不许自己画。
- DECISIONS.md 里 LOCKED 的规则不许违反；觉得不对就写进 STATUS.md 的未决问题。
- 已有 9 条测试（labs/modeling_lab/r3/tests/）必须继续通过；每项新增至少 1 条用真实鼠标键盘的测试。
- 界面文字全部英文。

现在从 §1（中文输入法下快捷键失效）开始。
```
