# modeling_lab — Duct 关卡建模原型（设计阶段）

> **任何模型 / 任何人接手，先读完本文件再动手。**
> 这里是 lab，不是引擎内容。不依赖、不修改 `engine/`、`editor-app/`、`runtime-app/`。
> 可随时整个删除。

## 这是什么

为 Duct 编辑器设计一套内置建模工具：**Hammer（起源 2）的空间观 + Blender 的动词语法**。
目标用户是做 FPS / 第三人称关卡的人：建筑、房间、走廊、掩体、白模、和关卡长在一起的道具。
精细角色模型、雕刻不在范围内，那些从 DCC 导入。

## 当前阶段

**当前原型：`studio/`**（2026-09-27 由 Claude 全权重建，运行与操作见 `studio/README.md`）。`r3/` 仅作历史参考。
复验目录（`r3*-review/`、`r3-usability/`）只有 BRIEF / REPORT 入库，截图和脚本留本地（见 `.gitignore`）。

## 为什么重做（必读，别重蹈覆辙）

上一版（`labs/modeling_workspace`，已于 2026-09-25 删除）功能齐全、算法正确，
但**用起来很差**。原因不是缺功能，而是：

1. 没有统一的心智模型 —— 功能是一个个拼上去的，每个工具各有一套交互方式。
2. 没有建模语言 —— 动词的生命周期（预览 / 调整 / 提交 / 取消）不一致。
3. 没有布局语言 —— 同一信息出现在多处，按钮随意摆放。
4. 底层假设"当前只有一个物体" —— 导致只能 Focus 一个物体这类问题修不完。
5. 原型膨胀成了小型专业建模软件的代码规模。

**规则：任何新功能必须能用本目录文档里的语言表达，否则不做。**

## 阅读顺序

| 文件 | 内容 | 状态 |
|---|---|---|
| [WHAT-WORKS.md](WHAT-WORKS.md) | **现在到底能用什么、怎么触发、哪里有问题**（给用户的一页纸，每轮更新） | 活文档 |
| [DECISIONS.md](DECISIONS.md) | 已锁定的决策清单（带编号），**最高优先级** | 活文档 |
| [01-mental-model.md](01-mental-model.md) | 心智模型：Object/Modeling、一组对象、Tab / F / `/` | 已锁定 |
| [02-modeling-language.md](02-modeling-language.md) | 建模语言：名词 / 动词 / 副词，动词生命周期，网格合法性 | 已锁定 |
| [03-verbs-v1.md](03-verbs-v1.md) | 第一版 13 个动词 + 往后排清单 | 已锁定 |
| [04-layout-language.md](04-layout-language.md) | 布局语言：区域职责、Toolbox、LAST OPERATION | Toolbox 已锁定，铁律与尺度参照提议中 |
| [05-user-stories.md](05-user-stories.md) | 按键级操作脚本 + 发现的问题 F1–F10 | F1–F10 已全部采纳 |
| [STATUS.md](STATUS.md) | 进度、下一步、未决问题、交接记录 | 活文档 |
| [tasks/](tasks/) | 交给实现者的任务说明（按轮次 R3 → R3.4，之后按阶段 P1–P5；最新一轮见 `STATUS.md`） | — |
| [prototype/](prototype/) | R2 原型（GPT），仅作视觉参考，不在其上继续开发 | 冻结 |
| [reference/](reference/) | 从 R2 逐字抽取的图标、CSS、外壳、logo —— **唯一的视觉真相** | 冻结 |

## 接手规则（换模型也必须遵守）

1. **DECISIONS.md 里标 LOCKED 的条目不许自行修改。** 觉得不对，写进 STATUS.md 的
   「未决问题」并问用户。
2. **标 PROPOSED 的内容可以讨论，但不能当成已定事实去实现。**
3. 每次工作结束前更新 STATUS.md：做了什么、下一步是什么。下一个接手的人只读
   STATUS.md 就能继续。
4. 先讨论、用户认可、再落文档；文档认可后才写原型代码。
5. 单个文件保持短小（≤300 行），便于审阅，也避免长输出中断。
6. 用户用中文交流；**原型 UI 文字全部用英文**。

## 与 Duct 编辑器的关系

建模原型最终要嵌进 Duct 编辑器的 Scene 视口（不是单独的 workspace 页签）。
现有编辑器已有的东西，设计时直接沿用：

- 视口顶栏：`OBJECT` 模式按钮、`World / Local`、`Pivot / Center`、网格尺寸（默认 `16 cm`）
- 视口左侧竖条：选择 / 移动 / 旋转 / 缩放等变换工具
- 视口左下角有一个可展开的 **Toolbox** 入口，目前空着 —— 建模动词放这里
- 右侧 Hierarchy + Inspector，底部 Asset Browser / Output Log / Console
- 视觉：深色 `#121212` 底，强调色橙 `#F58020`，字体 Inter + JetBrains Mono
