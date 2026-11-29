# Duct Engine 仓库翻新总执行计划

**目标：让人能读、能改、能验证，并逐步清除没有真实职责的复杂度。**

| 项目 | 本文件的约定 |
|---|---|
| 仓库 | `Xanaxic/Duct-Engine` |
| 远程审查基线 | `main @ f320596e746fd6e232c8744f65d2533a1c208169` |
| 编制日期 | 2026-09-11 |
| 预定落库位置 | `docs/plans/codebase-renovation-plan.md` |
| 文档角色 | 仓库级唯一翻新总计划；整合替换旧同名总计划，不再建立另一份平行总计划 |
| 交付边界 | 初版为执行计划；实施与验证按 §7 记录。2026-09-20 续修基线 `19636cda`，用户已授权完成后提交并复查；推送与 hosted workflow 触发仍待单独授权。当前证据见 §7.6 前的收口记录 |
| 施工节奏 | 一次一个任务包；完成相关验证和阅读验收，再推进下一包。编号不是一次性执行授权 |
| 基本冻结 | 产品行为、UI 视觉与交互、持久格式、身份、资源与线程合同、平台支持均默认保持 |

> 这不是“全部重写”的清单。它要求每个领域都得到处置，但处置可以是修复、收敛、删除有证据的死路径，或者有理由地保留。没有必要改的代码，不为了证明工作量而改。

<a id="start"></a>
## 执行者先读：如何使用这个文件

收到“执行 R01.2”时，只执行该任务包，先读本节、保护边界、该包、对应验证组和适用模块合同。不要把整份文件转成一个巨大 diff，也不要把“计划范围完整”理解成“每一项都已经具备直接改代码的条件”。

**每次开始只固定五件事：**实际 checkout/HEAD 与相关未提交差异；这一包的真实入口与消费者；必须保留的行为；具体修改边界；实际存在的构建/测试目标。普通私有实现细节由负责判断者裁定，不逐个推给用户。涉及产品、持久化、平台或公共合同的新决定，暂停依赖该决定的部分，其余独立工作继续。

本文件使用三个成熟度标签：

| 标签 | 意义 | 执行者可以做什么 |
|---|---|---|
| **定向实施** | 已看到具体问题和较小的处理方向 | 在实际版本重新确认后实施，不扩成全仓迁移 |
| **有界裁定** | 已确定领域、证据问题和验收目标，具体设计尚需局部闭合 | 读指定入口、消费者及失败路径，形成“改/保留/前置”的具体决定，再施工；不能自选一个通用框架填空 |
| **覆盖复核** | 不预设这里存在缺陷 | 完成范围核对，发现具体问题再转成小包；没有问题给出简短保留理由，不能制造改动 |

“有界裁定”的结果不能只是“需要进一步研究”。必须交付：**当前合同是什么；哪处妨碍维护；最小修法或保留理由；直接消费者；验证方法；尚缺的决定。**已裁定且条件未变的结论复用，不让下一模型从零重审。

进度只在文末简表维护：未开始、进行中、待验证、已验收、阻塞、有理由保留。不为每个函数建立审查账本，不把模型思考日志、token 用量或全部测试输出加入源码树。

**给执行模型的调用格式：**

```text
以 docs/plans/codebase-renovation-plan.md 为总计划，执行 R01.1。
先核对当前源码和相关 dirty diff；只处理该任务包及必要消费者。
不启动下一包，不顺带改产品行为，不提交或推送。
已固定的边界照做；未固定的跨领域决定先交回负责判断者。
交付实际 diff、相关验证结果、阅读路径与剩余缺口。
```

这个格式只是派工入口，不替代当前用户授权。用户只要求分析时不施工；要求执行一个包时，不因这是长计划而反复询问是否开工。

<a id="contents"></a>
## 导航

- [判断与保护边界](#principles)
- [审查范围、证据与已确认问题](#evidence)
- [总路线与依赖](#roadmap)
- [分阶段任务包](#batches)
- [构建、测试与验收](#verification)
- [防止清理制造新 Slop](#adversarial)
- [跨会话接续与最终完成条件](#completion)
- [源码与合同索引](#sources)

<a id="principles"></a>
# 一、什么需要清，什么必须保留

## 1.1 这次工作的准确目标

支持继续翻新的理由，是一些完整功能仍需要中央编排层理解过多内部细节，错误与状态协议在调用者中重复，治理工具和当前合同存在漂移。反对全面重写的理由，是大量复杂度确实承担资源释放、事务、跨帧失效、持久兼容和平台隔离职责。两者的分界不是代码长短，而是：**这个状态、判断或抽象究竟保护什么；去掉它后，谁仍能保证相同的行为。**

最终要得到的不是另一套漂亮术语，而是这样的维护体验：修改一个行为时，能从实际入口找到主要实现；知道哪一份数据是权威状态；理解失败后发生什么；不需要同时维护几份同义协议。命名自然、格式统一、注释有用，是这件事的结果和局部手段，不是独立运动。

## 1.2 十类实际清理对象

| 类别 | 典型表现 | 正确处理 | 容易做错的方向 |
|---|---|---|---|
| 编排泄漏 | 中央 Surface/Bootstrap 解析下层业务细节 | 把完整行为归到已有负责模块 | 把同样逻辑搬到 `*_helpers.cpp`，仍传整个大对象 |
| 同义状态 | bool、enum、optional 同时描述同一事实 | 明确唯一可变来源，其他状态推导或投影 | 把真实快照、回滚备份也删掉 |
| 重复保证 | 刚验证完，未发生失效又验证一次 | 保留建立保证的入口 | 删除跨线程、跨帧或外部输入校验 |
| 无职责抽象 | 原样转发，调用者仍需懂内部协议 | 合并或使用已有边界 | 把 RHI、事务、线程隔离也拍平 |
| 协议复制 | 多处拼装取消、发布、释放或错误翻译 | 收到真正负责该协议的位置 | 新建跨全仓万能 util |
| 职责混杂 | 一个文件有几类独立变化原因 | 沿真实职责分离私有实现 | 按行数切成多个小文件 |
| 过度碎片化 | 一类型一文件、一调用一封装 | 相关声明和实现靠近 | 强制全部合成巨型头 |
| 测试锁死实现 | 固定无关字符串、内部顺序、辅助函数数量 | 锁可观察行为和必要合同 | 为重构删掉失败/回滚用例 |
| 治理残留 | 已撤销的 scanner、baseline、历史施工账本 | 核对消费者后退出 | 再建一个更大的去味评分系统 |
| AI 过程污染 | agent 私有日志成为当前事实来源 | 决定进正式合同，原始日志进忽略目录 | 删除仍未完成的产品义务或证据 |

## 1.3 保护边界

**身份。** `AssetId`、源资产/子资产身份、`SceneEntityId`、运行时 `EntityHandle`、资源 generation、窗口身份和 GPU retirement token 不可因为“都像 ID”而合并。UI 控件 key 可以与业务身份分离，但不能通过改名偷偷改变持久键、反射名、shader 入口和序列化内容。[E03](#e03) [E07](#e07) [E12](#e12)

**唯一可变布局。** `workspace::Session` 继续拥有 accepted layout、手势提交、revision 和持久脏状态。Composition 可以计算临时候选展示，不能变成第二个布局提交者。抽出恢复算法不等于新建能写布局的 `RecoveryManager`。[E06](#e06)

**UI 帧阶段。** `ProductSurface::Draw/Commit/AbortFrame` 之间的数据冻结和后端完成后的提交时序必须保留。不能为了少一层直接在绘制函数中做文件写入或改 Workspace。命令交接已经落在 composition，不能把有职责的延后提交当作无意义转发。[E05](#e05) [E18](#e18)

**资产事务。** 磁盘写入提交、catalog 发布、恢复要求、取消、session epoch 和 operation receipt 是不同事实。已写盘但发布失败，不能缩成“整个操作没发生”。[E07](#e07) [E17](#e17)

**资源与线程。** owner-thread、任务 draining、回调解绑、读取快照存活期、GPU 完成证明、窗口与 presentation 的不同销毁阶段，均不可用简单布尔值或“析构自然会处理”代替。[E09](#e09) [E11](#e11) [E14](#e14) [E17](#e17)

**FrameGraph 与后端。** FrameGraph 保持资源状态、依赖、barrier、生命周期和 alias 规划的责任；D3D12 与 Vulkan 对齐公共语义，不强求源码形状一致。`RenderFrameTransaction` 的 move-only 单次终结责任保留。[E03](#e03) [E09](#e09) [E13](#e13)

**UI 与平台冻结。** 不替换 ImGui；native 使用继续限制在 DGUI/backend 边界；不新增 widget 级 DGUI 表面积；不扩张启动呈现特性、DPI tier 或平台后端；不改已有 Dock 规则。读到旧计划、旧记忆和当前源码不一致时，以当前有效合同和用户决定核实，不能复活旧设计。[E03](#e03) [E15](#e15)

**验证与支持范围。** 手动 CI 是当前被测试保护的政策，不自动改成 PR/push CI。不能删 Linux/Windows 分支、关闭 validation、扩大 allowlist、更新 golden 或添加 skip 来制造绿灯。[E16](#e16)

## 1.4 状态不是越少越好

每次准备删除字段，先分清它是：权威可变状态、可推导值、缓存、跨阶段快照、操作过渡状态、持久状态，还是回滚备份。只有可由当前有效信息可靠推导的同义字段才是优先删除对象。

例如 Scene 恢复时保存的旧 hierarchy、索引和 dirty queue 是回滚材料；渲染帧的 snapshot 是时间边界；Asset operation receipt 是跨异步阶段事实。这些不是普通镜像。反过来，刚通过 `ValidateWriteAdmission()` 就再次检查相同的 `project_/IsScanning()`，两者之间没有失效动作，才是明确候选。[E07](#e07) [E12](#e12)

<a id="evidence"></a>
# 二、审查证据与覆盖边界

## 2.1 本次真正完成了什么

通过 GitHub 读取当前分支、目录树、源码片段/头文件、现有工程合同、专题计划和部分 CMake 测试接线；另读取了用户保存的翻新总计划作为历史输入。**保存的计划不是源码证据，旧计划中的“已完成”也不等于本次验证通过。**

本次没有完整本地 checkout，没有获取本地未提交差异，没有逐行读完全部仓库，也没有执行 Windows/Linux C++ 构建、CTest、GPU 或人工 UI 验收。本文件是覆盖全仓的执行方案，不是全仓已清理证明。

独立运行了两项最小检查：旧 `sanitize_cpp()` 对 `1'000` 的处理会遮掉后续 `.GetError()`；UI checker 的原始 `HostId` 模式会匹配 Workspace 的域内 `HostId` 用法。前者为复制出的原函数独立复现，后者为原正则和实际代码形状的独立匹配；**均不是在完整 checkout 上执行全部 checker。**

## 2.2 当前发现登记

这里登记的是有限的工程发现，不是永久全仓符号账本。代码变更后必须按符号与调用路径复核，不能把下面的结论无限期当真。

| 编号 | 证据级别 | 当前观察 | 处置 |
|---|---|---|---|
| F01 | 源码确认 | Asset Browser dispatcher 泛型 visitor 的未匹配路径可返回 `Ok()`，新增 variant 成员可能静默漏处理；不代表当前已有成员必然漏掉 | R01.1：编译期穷尽性 |
| F02 | 源码确认，R01.4 已删 | `ProjectAssets::SubmitWrite()` 曾在 `ValidateWriteAdmission()` 后立即重复检查项目是否打开及是否在扫描 | R01.4：已删除该死分支，准入错误合同保留 |
| F03 | 源码确认 | `ResolveSource()` 把 `asset:` 加格式化 GUID 与 UI `stableId` 比较，业务接口接收字符串身份 | R01.3：UI/业务身份边界 |
| F04 | 源码抽读与结构确认 | ProductSurface 包含产品组合、浮动窗口运行态、Workspace 意图、资产编辑/反馈等多个职责；文件约 145 KB 只作导航信号 | R01、R02：先归业务，再整理组合层 |
| F05 | 独立最小复现 | error checker 将数字分隔符当字符 literal 起点；同一示例的可见 GetError 匹配从 1 变 0 | R00.2：测试先行修扫描 |
| F06 | 规则与源码对照、独立匹配 | UI checker 对布局域禁止裸 `HostId`；当前 Workspace `HostId` 表达 Primary/Floating/Outside，而非原生窗口句柄 | R00.3：按真实边界修规则，不为过检改正确域名 |
| F07 | 合同与工具树确认 | 命名合同已停用全仓扫描/baseline，相关文件仍在 tools | R00.4：核对当前消费者后退出残留 |
| F08 | 源码确认 | `RunEditor()` 的 Create 失败与 Run 失败重复取消/启动 gate/outcome 翻译 | R06.1：局部集中领域翻译 |
| F09 | 源码确认 | `Replication` 的 void `OnUpdate()` 在各分支重复存储 `lastError_`；正常空包与失败有明确区别 | R13.1：局部返回结果，保留 void adapter |
| F10 | 专题静态结论，局部声明复核 | 内存专题记录启动失败 lifetime 顺序风险；R06.2/M2a 已修：`lifecycle`/waiter 前置，失败默认析构时借用者先结束 | R15.1 对接 M2a：失败创建/默认析构链已核对；A1 两条 bind 后失败路径已在 GPU 演练；Application 侧丢弃窗口/ASan 未覆盖 |
| F11 | 专题静态结论 | staging record 追加后 inactive 记录未回收/复用的风险；CPU 元数据增长与 GPU 字节释放不同 | R15.1 对接 M1；进入 upload/retirement 整理前处理 |
| F12 | 已证实并修复 | Resource Load 新槽失败回滚曾无条件 `pop_back()`；异路径重入后外层失败会毁掉内层槽 | R07.2（`fc465fe9`）：只回滚自己的槽；内层存活测试 `inner resource destroyed by outer rollback` |
| F13 | 构建脚本确认 | CI 是 manual-only；classify 固定输入 CI 文件，不是实际 diff | R16.3：明确 full audit 或真实 diff，两者择其当前合同；不擅改触发政策 |
| F14 | 源码与合同确认 | Jobs shutdown、Scene rollback、PacketReader ReadBlob 游标回退都有真实职责 | 保留其语义；各域整理以行为回归保护 |

## 2.3 哪些区域还要继续深入

Editor 产品编排、Workspace、资产 facade、应用启动、部分 render runtime、Jobs、ResourceRegistry、Scene 快照、ECS scheduler、网络 reader/replication 已有源码级样本。其他 backend 内部、平台原生实现、Core 各子域、import/cook 深层事务、全部 shader/资源/配置与工具消费者，仍需按后续任务包逐段核对。

因此后半部分写的是**有范围、有证据问题、有退出条件的审查与施工任务**，不是未经查看就下发的删除名单。目录存在、大文件、单实现接口、单消费者都只能帮助导航，不能证明 Slop。

## 2.4 不重复过去已经做完的工作

现有总计划记载 Result 能力与代表性传播迁移已完成。本轮不重开全仓宏替换、词汇迁移、逐函数审批或全仓命名评分。已批准的 Project Manager 布局试点和内存专题继续引用其唯一合同；具体状态以实际源码和当前专题记录核对。[E02](#e02) [E18](#e18)

“清理旧总计划”必须先提取仍然有效的未完义务和引用。不能因为旧文件大，就把未完成内存、平台或人工验收要求删掉。

<a id="roadmap"></a>
# 三、总路线、顺序和依赖

## 3.1 18 条主线

主线编号是本版的导航号，不复用旧计划 K 编号，也不替换内存 M 编号、Asset Browser C 编号及既有 feature 批次编号。后续发“第几刀”时，同时写 R 编号避免跨文档歧义。

| 主线 | 整理对象 | 关键产出 | 主依赖 |
|---|---|---|---|
| [R00](#r00) | 版本、治理残留与检查器可靠性 | 可相信的起点；旧治理退出；保护当前合同 | 无 |
| [R01](#r01) | Asset Browser 工作流 | 穷尽分发、完整编辑职责、typed identity | R00；同文件 feature 工作先协调 |
| [R02](#r02) | ProductSurface | 瘦而有职责的产品组合层 | R01；涉及 lifetime 先 R15.1 |
| [R03](#r03) | Workspace 唯一可变核心 | 域内分发、手势/恢复/提交边界清楚 | R02 的相关路由稳定 |
| [R04](#r04) | Workspace composition/geometry/codec | 无状态绘制、算法内聚、单一格式合同 | R03 |
| [R05](#r05) | PM、DGUI、widgets/surfaces | 合同内布局减负；Canvas 有效期；不重做技术栈 | PM 子包可独立；其余需 R02/R04 |
| [R06](#r06) | Application、启动与帧事务 | 创建/失败/退出顺读，保留事务终结 | R15.1 的相关前置 |
| [R07](#r07) | 资源、Asset Database、import/cook | 引用/回滚/写盘责任清楚 | R01 身份边界；相关 memory 前置 |
| [R08](#r08) | Core、IO、配置、诊断与 Jobs | 基础 API 自然；线程和失败协议集中 | 可按独立领域串行穿插 |
| [R09](#r09) | Scene、ECS、序列化与编辑命令 | 真实身份、撤销恢复和调度边界可读 | R07/R08 受影响合同稳定 |
| [R10](#r10) | Render runtime、FrameGraph、residency | 帧与资源转换路径清楚 | R06；相关 M1/M2 前置 |
| [R11](#r11) | RHI、Vulkan、D3D12 | 公共语义一致，后端内部清理 | R10；真实后端验证可用 |
| [R12](#r12) | 平台、窗口、输入、原生对话框 | window/presentation/gesture 责任不混淆 | 与 R03/R06/R11 共享范围串行 |
| [R13](#r13) | Networking、Replication | pilot 不扩功能，协议/错误可维护 | R08/R09 涉及合同稳定 |
| [R14](#r14) | Runtime、labs、资源和生成器 | 生产/实验/生成来源分明 | 对应生产域已稳定 |
| [R15](#r15) | 内存与生命周期横向主线 | 专题风险处置、可比观测和回归 | **从早期启动，不是排在最后才做** |
| [R16](#r16) | 测试、构建、工具与 CI | 更可靠而非更多的验证；成本可解释 | R00 先修关键问题；结构稳定后做拓扑 |
| [R17](#r17) | 文档、模块拓扑与最终覆盖 | 一个当前事实入口；逐域闭合；防复发 | 前述相关域完成或明确阻塞 |

## 3.2 默认推进路线

```text
R00：核对版本/义务 → 修已证实门禁问题 → 退出失效治理
  ├─ R15.1：重核并执行已固定的 M1 / M2a（各自小包，绝不合成大包）
  ├─ R15.2：先记录可比的既有观测基线；必要读数接好后补齐，随相关包复测
  └─ R01 → R02 → 阅读集成门 A
                → R03 → R04 → R05 → 交互集成门 B
                → R06 → R07 → R08 → R09 → 数据/生命周期集成门 C
                → R10 → R11 → R12 → 双后端/平台集成门 D
                → R13 → R14 → R15.2/R15.3收口 → 运行与观测集成门 E
                → R16 → R17 → 全仓覆盖与维护阅读门 F
```

这是一条默认人工调度路线，不是所有模块之间都存在技术依赖。R05.1 已有具体 spec，可以在不争用源码/构建树时前移；Jobs 独立局部审查也不必等全部 UI。**同一时间仍只推进一个主要修改责任，不自动派多个模型并行。**

遇到已确认的正确性问题，先给最小复现和修复包，再整理周边结构。不能为遵守编号，带着已知悬空引用继续搬类；也不能借一个缺陷重写整个底层。

## 3.3 每一个任务包的推进规则

1. **重定位。** 记录实际 HEAD；查看本包路径的 dirty diff。不存在的旧符号不能凭计划重新创建。
2. **读完整局部链。** 声明、实现、真实消费者、失败/退出和 CMake/测试一起看；搜索结果不是“没有动态调用”的证明。
3. **定边界。** 一个主要职责，一组必要消费者；增加私有类型要说明当前需要它承担什么。
4. **保护行为。** 现有回归够用就复用；发现具体盲区补针对性用例。不要为每个 helper 建镜像测试。
5. **实现并清旧路径。** 同批同步直接消费者、构建清单和受影响合同；不留下不必要 alias/双路兼容。
6. **验证。** 先相关目标，后阶段集成；GPU、原生窗口、内存测量、人工 UI 不由 CPU 绿灯代替。
7. **阅读验收。** 用本包规定的维护场景顺读；指出真实状态、正常操作和失败结束位置。通过后才交下一包。

纯改名、机械移动、格式化与行为改动尽量分开可审查的变更。并非强制每一步都 commit；未经授权不 commit/push。回退只撤本包自有变更，不 reset/clean/stash 共享工作树，不覆盖其他会话。

<a id="batches"></a>
# 四、分阶段执行包

以下每个任务包均继承第一至三章和相应验证组。没有单列某项保护，并不表示可以改变它。


<a id="r00"></a>
## R00 — 先建立可靠起点，清理失效治理

**目标：**后续清理以当前事实为起点，不被已撤销规则、旧测试名和 agent 日志牵着走。**验证组：V0。**主要来源：[E01](#e01) [E02](#e02) [E04](#e04) [E16](#e16) [E18](#e18)。

<a id="r00-1"></a>
### R00.1 — 固定实际工作状态与未完义务【覆盖复核】

在实际仓库运行 `git status --short`、`git rev-parse HEAD`，只读相关 diff。核对现有总计划、内存专题、PM 布局 spec、Asset Browser 当前计划及适用 overrides。把“仍未完的行为/人工门”“已完成且无需重做”“纯历史”分开；旧文件日期和措辞不能代替源码。

生成一份**本地临时**范围清单：项目自有源码、测试、工具、CMake/配置、文档、资源/生成来源。排除第三方代码和纯生成输出的人工质量整改，但检查它们的接入/来源。清单不提交为新的全仓治理设施；最终只留下模块级处置摘要。

**完成条件：**一个明确 baseline、一个受保护 dirty 范围、一个未完义务索引。若远程和本地内容不同，只暂停依赖冲突的包；不要求清空他人改动才能开始。

<a id="r00-2"></a>
### R00.2 — 修复 error checker 的词法盲区【定向实施】

范围：`tools/check_error_policy.py` 与 `tools/tests/test_check_error_policy.py`，以及确认使用同一清洗函数的现有测试消费者。先把 F05 写成回归：在同一违规代码前放 `1000` 和 `1'000`，发现集合应一致，行号正确。保留真实 char/string/comment 不应误报的反例。

修改 `sanitize_cpp()` 对数字分隔符、字符字面量边界的处理；按当前规则使用场景补齐必要的转义与 raw string 用例。目标是让现有窄扫描可靠，不是自研完整 C++ parser。修后在少量真实源文件上比较结果，审查新增发现是否真违规。

**禁止：**删除检测规则、让异常返回空发现、整仓 allowlist、为不理解的输入静默跳过。**完成条件：**修前新回归失败、修后通过；既有工具测试仍通过；明确扫描能力边界。独立复现不算全仓 checker 通过。

<a id="r00-3"></a>
### R00.3 — 修复 UI 边界检查与当前域模型的冲突【定向实施】

范围：`tools/check_ui_architecture_boundaries.py`、对应 Python 测试，以及只读核对 `editor_workspace_intent.h`、Session、composition。先复现：合法的 Workspace `HostId` 不携带原生窗口句柄，却被 `WORKSPACE_LAYOUT_BOUNDARY_RULES` 拒绝。

规则应保护“布局模型不依赖原生/DGUI实现”和“composition 不拥有第二个 mutable Session”，不能保护某个过时单词。补成对样例：合法域内 HostId 应通过；真正泄漏原生窗口/DGUI类型仍失败。检查旧扁平名迁到 namespace 后，原来针对 `EditorWorkspaceSession` 的规则是否失效；优先检查真实 include/依赖或可可靠识别的边界，不继续堆词汇禁令。

**禁止：**把整个 workspace 加白名单；为了过检重命名正确的 HostId；让日志显示“全干净”但实际上没扫到。**完成条件：**合法/非法两侧回归成立，真实相关文件扫描结果可解释；此任务不改 Dock 模型。

<a id="r00-4"></a>
### R00.4 — 退出已废弃设施，并安放唯一总计划【覆盖复核后定向处理】

按当前命名合同核对 `check_naming_budget.py`、baseline/allowlist、rename-only 辅助工具及测试的真实消费者：CI、CMake、其他脚本、agent 配置、活跃任务均要查。历史引用不算活跃消费者；但仍有获准任务使用的工具不能直接删。确已退役时一并移除相应接线和专属测试，不重写一份更小的命名基线。

对 `.workbuddy/`、其他 agent 私有记忆/过程文件，用实际 `git ls-files` 判定跟踪状态。先提取尚有效的用户决定到已有正式来源，再移出当前事实入口；不连带删除有用的 IDE/MCP 配置、构建设置或正在使用的工具。`.gitignore` 不能让已经被跟踪的文件自动消失，处理方式与授权范围要明确。

把本文件作为旧同名总计划的整合修订，而不是保留两份活跃 master。必要历史按 `docs/README.md` 归档；本轮不搬正在执行的专题证据。**完成条件：**当前入口唯一、已退役设施不再是假门禁、未完义务仍能找到；V0 通过。

<a id="r01"></a>
## R01 — 第一刀：Asset Browser 完整工作流归位

**入口：**`editor_asset_browser_intent_dispatcher.*`、`editor_asset_browser_folder_edit.*`、`editor_asset_browser_projector.*`、`editor_product_surface.cpp`、`editor_project_assets.*`。**验证组：V1。**来源：[E05](#e05) [E07](#e07) [E18](#e18)。

**关键限制：**现有 C-2 要求 dispatcher 显式交还动作，composition 保留 form、原生窗口和 modal 生命周期。这一边界保留。当前源码已经有 composition action 时，不根据旧计划的“现在还在 erase_if”重新做一次 C-2，也不取消合法的延后提交。

<a id="r01-1"></a>
### R01.1 — 让 Intent 分发对新增类型敏感【定向实施】

检查完整 `asset_browser::Intent` variant 与 visitor。将意外未处理类型的末尾成功路径改成编译期不能通过；有意忽略的类型必须显式处理，并说明何时合法。可以保留本地 `if constexpr` 结构和一个依赖类型的断言，不要求为每个 Intent 创建一个类。

同时确认既有 CompositionAction 交接覆盖 folder/file 行为；非法动作仍返回错误。将 capability 的 catalog 事实、session 准入、writer 最终证明三层区别保留；未完成 C-1 的功能变更按原专题单独包处理，不混在穷尽分发重构中。

**验收：**用临时未处理替代类型或既有 compile-test 机制验证漏处理会编译失败，然后移除临时改动；已有动作行为测试通过。仅“编译现有类型通过”不足以证明扩展穷尽性。预期编译失败必须来自未处理类型的明确诊断，不能因测试缺头文件、缺字段等无关错误误判。原生 modal 不进入 dispatcher。

<a id="r01-2"></a>
### R01.2 — 收拢文件夹编辑流程，但保持 composition 所有权【有界裁定】

沿“开始重命名→输入→取消/提交→等待 receipt/catalog→成功或恢复编辑”读取全链。对照现有 `editor_asset_browser_folder_edit.*` 的状态和辅助函数，将散落在中央 Surface 的文件夹编辑规则收拢到**app-private 的该功能实现**；必要时作为 composition 私有子模块，而不是 engine 新库。

编辑工作流可以接收窄的选择事实、编辑状态和操作结果；原生窗口、`NotifyModalOpening`、跨帧 form 的管理责任仍归 composition。资产路径/源资产解析优先走现有 `ProjectAssets` 业务入口。不要把 modal 塞进 dispatcher 或 ProjectAssets，也不要让新 helper 接收整个 `ProductSurface::Impl&` 后继续随意改所有产品状态。

先归 rename，再用同一原则检查 create/trash/move/restore 的共享点；不同确认、引用证明和恢复语义不要压成一个多布尔参数函数。每次迁移一条可观察流程，旧位置对应逻辑同时移除。

**验收：**修改“重命名失败保留输入并恢复编辑”主要在文件夹编辑功能内完成；提交后不重复提交，epoch 过期结果不改变新会话；选择、焦点、取消、错误提示与原行为一致。出现新的持久字段或第二份业务目录即停止。

<a id="r01-3"></a>
### R01.3 — 在 UI→业务边界结束字符串身份协议【有界裁定，方向固定】

从 `ProjectAssets::ResolveSource/Reimport/Move/Trash/Restore` 和直接调用者入手。确认 UI key 的全部类别：asset、folder、子资产与特殊根项。资产动作在 UI/业务边界一次解析或取得现有 `core::AssetId`；业务方法不再理解 `"asset:" + FormatGuid(...)`。文件夹仍用具有明确相对根的路径，不发明“万物统一 ID”。

源资产/子资产解析继续由业务侧依据当前 catalog 验证，不能在 UI 提前缓存一次后一直信任。拖放提交时的再验证保留。旧字符串接口只在存在明确外部兼容义务时保留；内部家族完成迁移后不留双接口。

**验收：**有效源、有效子资产、格式非法 key、目录 key 误送资产动作、stale AssetId、Trash/Restore 和换项目旧拖拽均有明确结果。持久 schema/AssetId 不变；调用方不再拼装资产前缀。公共 API 若有外部消费者未查清，先收拢解析位置，不强删合同。

<a id="r01-4"></a>
### R01.4 — 收敛重复保证、重复查询和回执解读【定向实施＋局部复核】

先处理 F02：`SubmitWrite()` 的第二个 `!project_ || IsScanning()` 在前置准入检查后没有失效动作，删除重复分支并保留原准入错误合同。其余查询/校验逐处追踪保证，不按 `IsErr` 数量批量改写。

检查同一操作 receipt 的多个消费者是否分别手写 commit/catalog/terminal 解释。仅相同领域规则集中在现有资产/编辑工作流；UI 文案格式化和业务状态仍有职责区别。可复用 catalog 查找只在同一快照有效期内进行，不能用无失效策略的缓存换掉正确查询。

**验收：**相关失败/取消/写入后发布失败测试全部保留；正常操作路径能直读，不靠宏隐藏补偿行为。第一刀结束做阅读门 A 的 Asset Browser 部分；未通过时不把坏样板推广到全仓。

<a id="r02"></a>
## R02 — 第二刀：让 ProductSurface 回到产品组合职责

**目标：**不是把 145 KB 文件分成五块，而是减少它必须理解的独立协议。**主要文件：**`editor_product_surface.*`、`editor_product_frame_snapshot.*`、现有 `composition/`、`projection/`、`interaction/`，以及 `editor_scene_pane_frame_context.*`。**验证组：V1、V2、必要时 V8。**来源：[E05](#e05) [E06](#e06) [E17](#e17)。

<a id="r02-1"></a>
### R02.1 — 沿 Draw→Commit→Abort 画清唯一帧状态【有界裁定】

逐字段归类 `ProductUiState`、`PendingProductFrame`、投影、意图集合和 `PendingWorkspaceGeometry`。明确哪些是持久 UI 偏好、哪份是当前帧只读数据、哪些由本帧交互产生、哪些必须跨帧等待业务结果。

保留 `Draw` 后冻结、backend 完成后 `Commit` 的时序；把同义标志合并只在可表示相同合法状态时进行。画面绘制失败、Commit 失败、Abort、下一帧重试分别定义去向。不能让上一帧 pending pointer/view 在失效后被新帧使用。

**验收：**连续 Draw/Commit、Draw 后 Abort、backend finalize 失败、换文档期间过期 intent 等情况下无二次提交、无跨帧悬空 view；每份 pending 状态都有产生和清除点。若需要改整帧事务公共合同，转 R06/R10 的前置裁定。

<a id="r02-2"></a>
### R02.2 — 收拢浮动工具窗口运行态管理【有界裁定】

检查当前 `FloatingToolWindowRuntime`、查找/标题/最小尺寸、accepted root 对照、Chrome 注册/注销、pointer host 映射和 placement 回写。分清 Workspace 域内 window identity、DGUI viewport identity、platform window identity：它们不是一份状态的三个别名。

在现有 app-private 产品/窗口责任内集中**一处**浮动窗口协调实现。可以提取有生命周期的私有对象，前提是它确实接管注册/注销和依赖存活期；若只是纯映射函数，保留函数不造 Manager。原生 presentation 的终结仍由既有 backend/application owner 完成。

**验收：**创建失败、关闭单个浮窗、主窗最小化时辅助窗继续、失去焦点取消拖动、关闭后不再 placement 回写、反复 detach/redock 都走同一路。涉及订阅/销毁顺序，先核对 R15.1。不能在 Workspace model 里存原生句柄。

<a id="r02-3"></a>
### R02.3 — 复用现有 composition 单元而不是再造 route 层【有界裁定】

对照已有 `editor_product_layout`、`editor_product_main_menu`、`editor_scene_product_units`，将纯布局、菜单模型和区域组合归入已有职责。检查各 Pane 是否还在中央 Surface 手工复制投影与 intent 提交模板；共同的阶段规则可集中，真正不同的功能行为继续独立。

保留 `WorkspaceIntentAccumulator` 对不同 host 事件的合并和 move-before-release 顺序，先把其顺序语义写入行为测试，再考虑位置。不要为了少代码把所有 Pane 放进字符串注册表，也不为只有一次的直白调用新增 handler 接口。

**验收：**从一个菜单动作能顺到工作发生的位置；不增加无职责跳转；当帧 focus/modal/intent 顺序保持。新函数的参数应直接说明依赖，不以一个无边界的 Context 把所有全局状态传进去。

<a id="r02-4"></a>
### R02.4 — 完成中央 Surface 的可维护性验收【覆盖复核】

重读精简后的 `ProductSurface`，逐个检查仍在里面的业务分支是否真的属于跨功能协调。保留 UI composition 需要的窗口、菜单、帧提交接口；局部配色投影若服务当前主题不必迁成新全局调色设施。

同步清除旧 helper、重复结构、未使用 includes、CMake 源清单和已失效注释；不要触碰外观数字来“顺手变漂亮”。选择三个维护实验：改文件夹失败恢复、改一个 Pane 的模型字段、改浮窗关闭回调。记录实际要读/改的主要位置及保留的必要边界。

**验收：**能说明每个保留子职责的理由；没有“大文件变小、共有 Impl 变大”的替代物；相关自动测试和 UI/原生场景完成。若用户保留人工视觉验收，自动测试通过只标待人工，不自封已验收。

<a id="r03"></a>
## R03 — 第三刀：Workspace 的分发、手势、恢复和提交

**入口：**`editor_workspace_session.*`、`editor_workspace_intent.h`、`editor_workspace_accepted_state.*`、`editor_workspace_layout_ops.*`、现有 scene policy。**验证组：V2。**来源：[E06](#e06)。

<a id="r03-1"></a>
### R03.1 — 把完整 Intent 分发归回 Workspace 域【有界裁定】

核对 composition 当前产生的所有 `workspace::Intent` 和产品层分发。允许在现有 Session 或其同域私有入口实现完整 dispatch，接受必要的 geometry/pane keys/metrics；产品层只完成阶段协调，不再逐个理解 press/move/release/close/show 等内部命令。

dispatch 要穷尽；不存在的状态组合和刻意忽略的旧 revision 事件区分表达。保留每个操作原来的 stale-event 行为，不因统一接口把过去的合理 no-op 改成异常，也不把损坏状态吞成 no-op。

**验收：**新增 Workspace Intent 未处理能在编译期暴露；产品层不再为每一种内部手势增加一条同义分支；原有 Session 和 composition 测试保持。若单个入口需要几十个无关可选参数，重新缩小边界，不继续扩 Context。

<a id="r03-2"></a>
### R03.2 — 分离纯恢复算法，不建立第二个布局管理者【有界裁定】

从 `ShowPane/ClosePane`、floating recovery blueprint、隐藏 Pane 位置与 clone/project 操作读起。判断哪些算法只需要 accepted state 的只读输入和局部 candidate；这部分可以放相邻私有实现，返回候选/恢复结果，不获得提交布局的权力。

区分“目标已不可用，尝试下一恢复路径”和“数据损坏/系统失败”。当前循环尝试多个候选的行为不能通过一个笼统 `Err` 变成无声兜底；如现有分类确有缺口，先在 Workspace 内定义最小结果区别，再保留既有 fallback 次序。不要造全仓 RecoveryResult 框架。

**验收：**关闭/显示最后一个 Pane、隐藏后原目标被移除、浮窗内部分 Pane 隐藏再恢复、非法循环 blueprint、不能恢复时的明确结果。所有成功布局仅经 Session 接受；被拒候选不改变 accepted/revision/persistence 状态。

<a id="r03-3"></a>
### R03.3 — 手势共享算法只合并真正相同的规则【有界裁定】

分别追踪 PaneTab、PaneGroupDrag、BottomStripSpan、Resize 的 press、阈值越过、move、release、cancel。共享命中/几何计算可以合并；source identity、可 float 条件、hold duration、bottom strip 行为和提交方式不同的状态仍分别表达。

核对 `preparedAction`、feedback、destination/preview 是否同一事实被重复保存，或分别代表展示与已验证提交候选。检查 `const auto*` 后 `std::move(candidate)` 是否发生非预期复制；先确定候选可被消费及后续不再访问，再去掉不必要 const。不能只靠改为 move 宣称性能提升。

**验收：**拖动阈值内外、release 不在原 Tab、跨 host 后失去目标、旧 revision move、press 后关闭源 Pane、Esc/失焦取消、resize 紧急尺寸模式。不要用一个巨型 GesturePolicy 模板取代几类本来清楚的手势。

<a id="r03-4"></a>
### R03.4 — 统一候选提交的责任，保留不同阶段的验证【有界裁定】

追踪 `FinalizeCommand`、`SolveCandidateGeometry/ValidateCommandGeometry`、`AcceptCandidate/ApplyResizeCandidate`、revision、dirty 和 persistence acknowledgement。标清每一步改变了什么；输入被改变后再验证不算重复。`Session::Create()` 分配浮窗 ID 前后都校验，不能仅因名字相同删第二次。

把同一操作内重复、不可能再失效的查找/校验合并；使一次有效提交只更新一次 revision 和持久脏标记。确认预览候选没有提前写 persisted state；延迟写入的 ACK 对比真实 revision，不误清较新修改。

**验收：**被拒操作状态不变；成功操作版本单调；旧 ACK 不能确认新 revision；连续调整与取消保留原回滚语义。持久结构变更不属于本包。第三刀结束应能只读 Workspace 域理解一个 close/show/drag 完整流程。

<a id="r04"></a>
## R04 — 第四刀：Workspace 绘制、几何与持久格式

**入口：**`editor_workspace_composition.*`、`editor_workspace_geometry.*`、`editor_workspace_codec.*`、`editor_workspace_candidate_solver.*`、`editor_scene_workspace_policy.*`。**验证组：V2。**来源：[E06](#e06)。

<a id="r04-1"></a>
### R04.1 — composition 只读模型、产生意图【有界裁定】

检查 ComposeFrame 相关入口、hit target、focus、Tab 栏与 docking preview。把绘制期间可变的纯交互状态与持久布局修改分开；Session 的候选和 accepted state 不可在 View 中偷偷改。与已有 editor_widgets 重复的控件 recipe 先确认同样的 focus、disabled、drag 和 hit-test 语义再复用。

若要拆文件，按 Tab 区、splitter/resize、dock feedback 等当前真实区域组织私有函数；不要把每个按钮单独建文件。布局决策继续读已有 policy，而不是绘制端再维护一份允许目标表。

**验收：**相同模型/输入产生相同意图；layout 不被 Draw 改动；disabled 目标不能被激活；drag preview 和提交命中一致；没有第二套默认布局。

<a id="r04-2"></a>
### R04.2 — 几何算法按坐标与求解阶段内聚【有界裁定】

区分逻辑坐标、窗口坐标、屏幕/host 坐标、尺寸约束和 DPI 缩放。沿“输入约束→树布局→节点/容器几何→hit/preview”找重复算法，优先合并同坐标空间的重叠计算。不要为了减少类型把所有矩形换成通用 Rect，也不要把异常尺寸统一 clamp 到零。

只在一个求解调用内复用可确定有效的中间结果；缓存需要完整依赖与失效依据，不能假设 geometryGeneration 一个数字天然覆盖全部变化。保留 emergency/usable minimum 的区别和原有分支顺序。

**验收：**极窄/极高窗口、空区域、单节点/嵌套 split、浮窗负屏幕坐标、缩放变化、非法 NaN/无穷、边界尺寸舍入。数值整理不顺带换 double 或算法；必要数值修复单独说明行为差异。

<a id="r04-3"></a>
### R04.3 — codec 收敛读取职责，持久合同保持不变【有界裁定】

完整阅读读/写/验证入口及历史兼容 fixture。将字段解析、结构验证、域内 ID 重建和恢复默认的责任分开；只对同一格式的重复字段逻辑复用已有解析设施。序列化版本、字段名、错误分类、未知字段处理和布局恢复策略不是命名整理对象。

正常文档往返之外，必须读损坏/旧版/半写文件的处理。遇到“无法读就静默重置”先查当前用户合同；若当前行为确实有风险，作为独立行为修复裁定，不能伪装成等价重构。避免创建通用 JSON schema 框架。

**验收：**读既有 fixture、写回语义一致、截断/错误类型/重复身份/非法引用明确失败；持久修改不会夹带原生窗口 ID；重启恢复与人工 Dock 场景通过。第四刀完成后进入交互集成门 B，而不是立即继续底层大改。


<a id="r05"></a>
## R05 — UI 表达层：PM 布局、DGUI 与控件

**目标：**去掉重复布局/校验和混杂表达方式，但不更换技术栈或设计语言。**主要范围：**`engine/ui/dgui/`、`imgui_backend/`、`editor_widgets/`、`editor_surfaces/`、`ui_theme/`、`ui_runtime/` 及 PM composition。**验证组：V3。**来源：[E03](#e03) [E15](#e15) [E18](#e18)。

<a id="r05-1"></a>
### R05.1 — 先执行已裁定的 PM 布局试点【定向实施，引用既有 spec】

Project Manager 布局试点已施工并提交（`963999a8`）。现行布局以源码为准。当时裁定的范围是：responsive 指标与计算收为布局实现私有；删除具名六处被证明冗余的派生检查；移除无人消费的 Action/Adaptive 函数及专属测试；Navigation 保留根错误；缩放复用已有路径。

这里不复制完整常量表。特别保留该 spec 的反例：NewProject 的第二个检查在特定 binary32 大数输入下仍可达；PreviewHeight 的输入未必为正，不能无条件变成无失败 float。响应式枚举、ActionContentLayout 仍有消费者，不能按子串批量删。

**验收：**按 spec 覆盖正常/边界/反例、旧消费者和批准删除项；不改视觉数字、不改 Button/Canvas 生命周期、不恢复旧命名 patch。专题中旧测试目标若与当前 CMake 不符，先解析实际 target，不凭旧命令造一个聚合目标。

<a id="r05-2"></a>
### R05.2 — 先证明 Canvas 有效期，再减少绘图 Result【有界裁定】

读取 `dgui_canvas`、Frame/Window/clip 的实际关系、native context 切换及所有权规则。回答：Canvas 绑定哪个 frame、window、target；移动/嵌套窗口/辅助 host 后是否仍有效；绘制失败有哪几种真实原因；哪个入口建立保证。

只有将有效期限制在可证明的绘制作用域后，内部 primitive 的纯前置条件检查才可能改成断言或无失败调用。公开/跨阶段接口、运行时资源查询、窗口失效仍保留真实错误。必要改法先在一个当前产品绘制区域试点，检查 callers、native tests 和错误结束路径，再按同一种合同逐批迁移。

**禁止：**直接把所有 `Result<void>` 换成 void；仅在 BeginFrame 检查一次就假定任意 Canvas 永远有效；新建 widget 级 API 或替换 backend。**验收：**过期 Canvas、跨 window、嵌套 clip、移动/关闭辅助 host、AbortFrame 后访问都具有原合同规定的结果。设计未闭合前，本包只完成裁定，不批量施工。

<a id="r05-3"></a>
### R05.3 — 控件 recipe 与 primitive 各归其位【有界裁定】

选取两个当前实际重复的按钮/输入/Pane Tab 或结构化 modal 绘制点，逐项比较 geometry、hover/active/focus、disabled、文字测量、icon、键盘与 DPI 行为。相同语义用现有 `editor_widgets`；真正 primitive 重复归已有 DGUI geometry/color/interaction；产品专用组合留 surface/composition。

不把所有控件风格压成万能 StyleDesc，也不新增一个“semantic widget facade”覆盖现有两层。一个接口只有一个消费者不自动删除：若它隔离 native ImGui 或一个真实生命周期，仍有价值。

**验收：**两个生产消费者确实复用，旧重复实现删除；交互/焦点/样式不退化；控件测试不是只验证新 wrapper 又调用了旧 wrapper。新增 primitive 必须说明现有能力为何组合不出来；否则不新增。

<a id="r05-4"></a>
### R05.4 — 主题、资源、preview 与产品路径一致性【覆盖复核】

追踪字体、icon role、图集和 UI scale 从 `ui_theme/ui_runtime` 到 DGUI 再到产品的路径。把必要的颜色/几何投影与重复“第二主题”区分；检查私有主题表、重复比例换算和僵死 preview-only 控件，不由视觉相似就判同义。

preview/lab 只作为已有控件验证消费者，不复活被删除的 gallery/tool-shell 体系。生成的 icon roles/atlas 不手改；修生成输入/工具再重生，并验证 deterministic 输出。字体/图片的来源、许可和构建打包记录保留。

**验收：**默认产品与 preview 使用相同真实控件能力，scale 不被乘两次，hover/focus/disabled 语义一致。截图相同不等于 native 输入合同正确；人工视觉和自动交互分别记录。

<a id="r06"></a>
## R06 — Application、Bootstrap 与产品帧事务

**入口：**`editor-app/app/bootstrap/editor_app.cpp`、`editor_bootstrap.*`、`engine/application/application.*`、`game_loop.cpp`、`startup_transaction.*`、`render_frame_transaction.cpp` 及 `internal/render_frame_transaction.h`。**验证组：V4、相关 V7/V8。**来源：[E08](#e08) [E09](#e09) [E17](#e17)。

<a id="r06-1"></a>
### R06.1 — 集中启动结果翻译，保留取消语义【定向实施】

从 `RunEditor()` 的 Application::Create/Run 两处重复失败分支入手。定义一个 app-private 的领域翻译入口，负责根据 error、startup transaction 当前状态和 active gate 产生 UserExit、WorkspaceStartupFailed 或普通错误。先确认取消判定与 active gate 读取有无时序差别；有差别则传明确阶段或保留分支，不靠 optional 泛化掩盖。

成功结果仍通过现有 `ResolveSuccessfulWorkspaceRunOutcome()` 保持 Planned/Running/Failed 与 Ready/Aborted 的区别。辅助函数应在同一个局部实现或已有 internal 测试接缝，不进入 core::error，也不让 render backend 认识 WorkspaceOutcome。

**验收：**无 managed startup、主动取消、创建失败、运行失败、gate 内失败、异常成功状态均覆盖；根错误/上下文不丢失。相同事实只有一份翻译规则，而非给两段代码套不同名字。

<a id="r06-2"></a>
### R06.2 — 按创建阶段理清 Application 的局部所有权【有界裁定】

在触碰 `EditorRenderPath::Impl`、scene/lifecycle/订阅前，先执行 R15.1 对应 M2a 的重核与修复。之后追踪资源根解析、平台/窗口、配置、Jobs、World、render path 的创建、发布到 EngineContext 和失败撤销。

尽量让构造尚未完成的对象停留在局部 RAII 所有权中，成功后一次转交；保留当前正确的 factory/Result 接口。`EngineContext` 是借用服务的组合点，不为省参数变成所有子系统随意写入的全局袋子。不得复制一套“ReadyEngineContext”或公共 initialization coordinator 仅为减少几个 if。

**验收：**每个已存在的失败注入阶段都能释放已获得资源，不把半初始化对象公布给消费者；成功退出清理顺序可读；文档中的 NormalExit/RuntimeFailure/StartupFailed 持久化政策保持。无 Windows/GPU 环境时不标通过。

<a id="r06-3"></a>
### R06.3 — 主循环的事件、更新和呈现责任分开【有界裁定】

联合读取 `game_loop.cpp`、`event_routing.*`、`product_render_frame_driver.*`、resize coalescer 和 supplemental presentation 路径。明确主窗、辅助窗、process quit、输入捕获、最小化/无可见窗口等待分别由谁处理。

删去同层重复转发前先检查它是否是应用和 RHI 的阶段接缝。可将纯事件分类或稳定的局部序列整理得顺读；不能让 UI 域直接提交 GPU，也不能把辅助窗输入重新灌入主窗全局 Input。空闲等待与仍可见辅助窗呈现是不同状态。

**验收：**主窗最小化但浮窗可见、全部不可见、正常 quit、系统 shutdown、resize 连发、窗口销毁后的迟到事件；不忙循环，不漏当前合同要求的服务/退休工作。改变 frame pacing 或多窗策略必须单独裁定。

<a id="r06-4"></a>
### R06.4 — 帧事务只允许一个终结者【有界裁定】

追踪 `RenderFrameTransaction::Begin/Run`、析构/移动、prepared-frame cleanup、render-path shutdown、resource binding 和 frame outcome。分别列出“尚未 acquire”“已 acquire 未 submit”“已 submit 部分 present 失败”“全部结束”的清理责任。

内部可按准备、运行、终结整理私有函数，但不把同一事务拆给多个有析构动作的协调者。`FrameOutcome`、lifecycle serial、retirement token 不可合并成一个 bool success。只有当前取消/失败路径被逐项证明后，才删除重复补偿；不能忽略 cleanup error 来让主路径看起来整齐。

**验收：**各阶段失败只结束一次；move 后源对象不会再次补偿；所有需要的 acquired target、订阅和临时资源均有归属。真实 submit/present 语义变动必须进入双后端 GPU 验证，不由 fake device 用例独立证明。

<a id="r07"></a>
## R07 — 资源、Asset Database、import/cook 与文件事务

**入口：**`engine/resource/`、`tools/asset_database/`、`tools/asset_importer/`、`tools/asset_manifest_io/`、`editor_project_assets.*`。**验证组：V1、V5；接入 GPU 时 V7。**来源：[E07](#e07) [E10](#e10) [E17](#e17)。

<a id="r07-1"></a>
### R07.1 — 弄清获取、借用、释放与稳定身份【有界裁定】

选同一资源的 Load、RegisterLoaded、FindLoaded、Get、Unload 和 ResourceRef/resolve 的代表性产品消费者。当前 Load 命中已加载资源会 AddRef，而 FindLoaded 返回句柄不做同样 AddRef；先明确现有借用/获取合同，不能为了接口一致把两者改成一类行为。

将路径规范化、稳定 AssetId→注册表记录→运行时 handle 的关系说明在既有模块合同中；消费者的所有权在类型/调用点表达。查成功、失败、替换、重载、关闭的配对，不用 loaded count 不增长证明引用平衡。若发现调用方协议复制，在 registry/ref 现有职责内补齐最小能力，不新增第二资源管理器。

**验收：**相同资源反复获取/释放、借用后原所有者释放、stale generation、相同路径不同类型、替换失败、scene/环境销毁，均遵守原合同。明确观察 count 与 refcount 的差别。

<a id="r07-2"></a>
### R07.2 — 对资源加载回滚做针对性证明【有界裁定，F12 不预判】

读取 `Registry::Load`、VFS 实际实现、Traits 解码及现有重入测试，确定不同资源的重入是否能发生、是否被支持。若能，使用真实支持的测试扩展点构造“外层新槽→内层成功新增资源→外层解码失败”，验证外层 rollback 是否只撤销自己的 slot/pathIndex/freeList。

若原合同禁止该重入，则验证入口或 callback 约束确实建立该保证，记录保留理由；不能仅通过写注释宣称不支持。若复现失败，则在 registry 内修其精确 reservation/rollback 责任，避免不受约束的 `pop_back()` 假设，不创建通用事务框架。

**验收：**外层失败不破坏内层成功资源、不遗留路径索引、不让旧 handle 指向新对象；普通失败和自由槽复用回归仍通过。allocator 抛异常政策另按错误合同判断，不在本包擅自引入全仓 exception 支持。

<a id="r07-3"></a>
### R07.3 — 文件事务与目录发布各自收敛，不改变原子语义【有界裁定】

沿一个真实 Move/Rename/Trash 操作读 `ProjectAssets`→writer/importer→journal/sidecar/manifest→catalog publication。分清磁盘提交、恢复标记、旧索引保留、文档路径搬迁、默认场景与 editor 反馈。只把当前重复的同一协议移回已有 writer 或 app workflow；不要把所有文件写入压成一个万能 CommitFiles。

持久 schema、UUID/子资产身份、journal 与 before-hash 规则保持。测试只使用临时项目夹具，不对用户真实项目注入失败。writer 证明不能上移到每帧 capability；也不能先删除源文件再尝试 rename。

**验收：**提交前失败不生效，提交后 catalog 失败保留已写事实，取消只影响可取消阶段，重启恢复不丢源/meta，文件占用/权限/UTF-8路径错误可诊断。发现跨平台 atomicity 合同缺口先闭合，不假设文件系统操作天然原子。

<a id="r07-4"></a>
### R07.4 — 对未消费设施和导入流水线作有界取舍【覆盖复核】

检查 `ResourceLoadQueue/load_plan` 的真实 engine/editor/runtime、工具、配置和动态注册消费者。专题记录其可能仅有测试消费者，这不是永久结论。若仍未生产接入：保留已批准的能力或移出默认产品面必须由当前计划和依赖证据裁定，不能为了证明价值把它强接进产品。

针对 importer 的 source→decode→cook→register 流程，只整理当前产品正在使用的输入格式和副产物规则；RF-12 及之后未实现能力不在 Slop 翻新中顺手补全。共享无状态转换需有真实复用，持久输出与临时中间结果区分。

**验收：**每个候选设施有当前调用图/构建证据和保留或退出结果；若移除，同步专属测试/target/docs，而不是让源码默默无人引用。生成输出和源身份不变，无新增未消费库。

<a id="r08"></a>
## R08 — Core、IO、配置、诊断和 Jobs

**目标：**检查真正被上层反复使用的基础能力，而不是对整个 core 进行理念迁移。**范围：**`engine/core/{error,identity,hash,io,config,log,memory,profiler,time,math,reflection}`、`engine/jobs/`。**验证组：V6。**来源：[E02](#e02) [E11](#e11) [E19](#e19)。

<a id="r08-1"></a>
### R08.1 — 错误与基础类型只修现实缺口【覆盖复核】

从 R01/R06/R07 暴露的重复协议反查 `Result`、Error、assert、identity 容器与 traits。先查现有能力是否已经存在、是否使用错误；Result 的 Map/AndThen/宏迁移不重开。只对当前确实难表达的调用补最小设施。

**用户裁定（2026-09-14）：**各模块同形状的错误构造 helper 必须收敛到一个公共最小入口（调用方传 `ErrorCode`/`ErrorSubsystem`/文案），只保留语义确实不同的；随后同步 error-policy.md 与受影响模块合同。

头文件应自包含，公共模板不要依赖其他头偶然带入的类型；但不以“一类型一头”拆碎。审查 `.value/.Unwrap/GetError` 的失败语义和 move/copy 需要，保持非 void/void、引用结果和 cleanup 的区别。数学/哈希中的成熟算法名称与外部标准名不参加词汇运动。

**验收：**受影响公共模板的真实不同消费者编译通过，编译期拒绝非法类型的检查仍有效；新能力替代本次真实绕行，未使用的新 helper 不合入。无问题的基础类型明确保留。

<a id="r08-2"></a>
### R08.2 — IO/路径/配置的信任边界和责任去重【有界裁定】

选产品资源根、项目 Content、场景保存三个入口，向下追踪已有 `path_codec`、VFS、config parser 和 native path 转换。区分 UTF-8编码、词法相对路径、实际文件系统位置和访问范围证明；字符串 normalize 不等于证明没有越过根目录。

把真正重复的编码/错误拼接归现有设施；保留 Windows drive、UNC、分隔符与大小写、Unicode、Linux path 的真实差别。配置默认值、非法值、明确 unsupported 与文件缺失不是一个统一 fallback。不要新造文件系统 wrapper 来包已有 VFS。

**验收：**错误编码、空路径、相对根、父目录片段、存在性/权限、外部配置失败、跨平台合法路径；持久路径文本不因风格整理变化。若需要更改安全/兼容策略，隔离为行为修复，不能写“等价重构”。

<a id="r08-3"></a>
### R08.3 — 日志、时间、内存与反射避免第二套事实【覆盖复核】

沿至少一个产品日志、一个时间步、一个 allocation 观测和一个组件反射注册追调用。检查多处同义类别、重复错误格式化、永增长 diagnostics、重复注册元数据或相同时间单位转换。先区分展示缓存、存储事实和长期产品策略，再决定局部合并。

`core/reflection`、serialization registry、ECS editor/snapshot registries 名字相似但用途不同：先对照它们存储的数据和变更频率，不合成“万能类型系统”。time fixed step、实际 wall clock、GPU frame serial 不互换。Math/Camera 数值和生成 swizzle 从来源改，不能手工修生成文件。

**验收：**重复初始化/关闭不产生重复注册，真实 consumer 继续得到相同信息；诊断容量/缓存增长若涉及产品保留预算，交 R15 归因而不是自动截断。尚未深入的每个子域需在最终覆盖表写明，不以 core 整体一个勾代替。

<a id="r08-4"></a>
### R08.4 — Jobs 生命周期和失败传播的局部收敛【有界裁定】

联合读取 JobSystem 的 Impl、TaskRecord、SchedulerUse、ActiveWait、Submit/Wait/Pump/Shutdown 及真实资产消费者。区分任务完成、结果被消费、slot 可重用、停止提交、owner-thread pumping 和失败报告；不能把 IsComplete 等同资源已全部回收。

重复的结果/异常翻译可以局部集中；两个 RAII guard 即使形状相似，若管理不同活动计数就保留各自类型。只有证据证明是相同职责才合并。不要更换 enki 后端、引入通用 executor 或改变主线程工作执行位置。

**验收：**提交与 shutdown 交错、等待中的关闭、主线程 pinned task、任务抛异常、失败 counter 复用/旧 generation、重复关闭及 owner-thread 限制。运行既有 job_system/parallel_for/shutdown targets。

**用户裁定（2026-09-14）：**内存/并发验证使用重武器而不是"发现再说"——本批要接上可重复运行的 ASan 构建与压力循环，用于本次探查和回归复测；具体构建预设/接线在 R08 侦察后裁定，不改变产品默认构建。已知存在未被系统排查的内存泄漏，把本次发现与修复写回 R15 观测记录。

<a id="r09"></a>
## R09 — Scene、ECS、序列化与编辑命令

**入口：**`scene_world.*`、`scene_subtree_snapshot.*`、`scene_serializer.*`、`transform_dirty.*`、ECS World/ECB/Scheduler、`engine/serialization/`、camera 与现有 editor command/document 模块。**验证组：V9；相关 V1/V2。**来源：[E12](#e12) [E20](#e20)。

<a id="r09-1"></a>
### R09.1 — Scene/ECS 管理边界与索引保持一致【有界裁定】

沿 CreateEntity/DestroyEntity/SetTransform/SetParentAt 到 ECS World/ECB 和编辑器调用，确认哪些写入必须经过 Scene 才能同步 persistent identity、tag、hierarchy、dirty queue。`GetWorld()` 不是自动违规；但绕过管理方法又手工补索引的路径是具体候选。

仅把当前重复的同一变更协议归 Scene 的现有入口；不把所有纯组件读取也层层封装。保留 SetParentAt 的“移除旧位置后计算目标 siblingIndex”语义、子树防环、稳定身份和运行时句柄区别。

**验收：**相同父节点重排、跨父重挂、根节点、循环拒绝、删除后索引与 dirty 清理、重复 SceneEntityId、过期 EntityHandle。TransformDirtyQueue 与组件状态一致；默认失败回滚完整。不得借此改 ECS 架构或场景持久身份。

<a id="r09-2"></a>
### R09.2 — 快照与 Undo/Redo 只消除无职责重复【有界裁定】

读 `SceneSnapshotOperations` capture/restore/destroy 全链和 Delete/Create/SetTransform 命令消费者。先保留 RestoreContext 的旧索引、unknown records、dirty queue 和 hierarchy 备份，因为它们用于失败回滚，不是多份权威状态。

可将纯校验、component codec 注册和恢复步骤分成同域私有算法，使入口按准备→修改→成功/回滚顺读。不要用一个 global transaction bus 连接 Scene 与 UI。重复 snapshot validation 是否可去掉，必须证明中间没有可变输入、回调或不同信任边界。

**验收：**捕获后世界变化、restore 中途失败、unknown component 保留、子资产引用、删除/撤销/重做、redo 分支失效、重复命令合并；失败后原状态完整。Undo 历史容量是用户产品策略，不能为了内存曲线漂亮截断。

<a id="r09-3"></a>
### R09.3 — ECS 调度与 Jobs 运行职责不合并【有界裁定】

读取 Scheduler::RegisterSystem/AddDependency/Build 和执行段、SystemAccess、ECB flush、SimulationDomain。当前 scheduler 决定阶段和组件/资源冲突顺序，Jobs 承担任务执行，不能因都叫调度而合并。

将 Build 的稳定图算法与注册/缓存责任区分；只在实际测量或重复证据支持时调整数据结构。保留显式依赖优先、未定冲突按注册顺序等已存在的顺序语义；built cache 在注册/依赖变化时失效。系统声明的 mainThreadOnly/sync point 不从纯性能考虑删除。

**验收：**环、跨阶段依赖、显式逆注册顺序依赖、读写冲突、资源冲突、ECB 提交边界、双域 handoff。任何并行度变化属于行为/性能改动，不伪装成命名清理；先分别验证顺序和可见副作用。

<a id="r09-4"></a>
### R09.4 — 序列化、反射和 Camera/Math 合同的覆盖闭合【有界裁定＋覆盖复核】

比较 scene serializer、binary reader/writer/schema、reflection registry 的实际职责：外层文档、字段值、类型身份、unknown payload 和 checksum 各自归谁。重复的格式常量和同一字段 codec 可在现有所属模块集中；不能把网络 PacketReader 与对象 BinaryReader 合成一个 reader，仅因为都有 ReadU32。

沿 camera projection/view、transform utilities 和 serializer 消费的数学类型检查单位、坐标空间、row/column 约定及字节布局。未经明确数值需求不更换算法、矩阵约定、float精度或异常值处理。

**验收：**合法往返、截断、错误checksum/type/schema、unknown component 保留、旧兼容fixture；camera/transform 关键数值与边界容差独立于生产常量。反射字段名、序列化 hash、GPU布局及持久键保持；不把运行时句柄写入持久数据。

<a id="r09-5"></a>
### R09.5 — 编辑动作的资源引用配对【有界裁定】

放置资产（`editor_asset_placement.*`）与 `ResolveRef` load-fallback 的 AddRef 当前没有释放 owner（见 R00.1 未完义务）。先裁定所有权方向：场景/文档持有放置引用，场景关闭、切项目、工作台关闭时成对 `Unload`；实体删除暂不立即释放，避免与撤销/重做拉扯。渲染借用路径（`scene_renderer/loaded_mesh_resolver.h`）保持 borrow-only，不把加载下沉到绘制。若某个引用被确认为产品级整期保留，就在合同里写明为有意决定，而不是无 owner。

**验收：**放置后渲染始终能借到资源；关闭场景/工作台后 `GetLoadedCount()` 回落（不得用计数不涨证明配对）；撤销/重做、重复放置/删除不产生悬空借用；编辑器会话内可见行为不变。`ResolveRef` 的测试消费者要么补上对称释放，要么随测试诚实标注借用边界。若用户选择整期驻留作为产品决定，本包改为把合同写明并关闭。

**R09 施工裁定（2026-09-15，负责判断者）：**
- R09.1：`SetTransform` 改为先验 dirty queue 再写值（失败不落地）；OpenScene 删除建在临时 wrapper 上的无效 `RebuildIndices`（其余重建未证明可减就不减）；`SetTag` 的 `AddComponent` 失败不得写 `tagIndex_`；命令层 `ResolveSceneWorld`/回滚 helper/Revert 序列收敛为同域私有算法；`velocity_integrator`/replication 的直写+标脏保留（刻意的消费者）；`CreateEntityCommand` 保留并标注无产品消费者，不并入。
- R09.2：RestoreContext 全部保留（回滚材料）；preflight 与提交之间隔 codec 回调，不去重；全局/子树校验与 siblingIndex 三处上界保留并记录；撤销历史"不截断"固化为测试；只做同函数内重复取值的小清理；补 capture 后变更与 restore 失败断言等缺口用例。
- R09.3：不合 scheduler/jobs、不动数据结构（无测量证据）；补测试缺口（组件 write-write、资源 read-write/read-read、sync 播放成功可见性、帧末 flush、依赖失效 build、重复边去重）；`mainThreadOnly` 无消费与 render 域不聚合 LastError 记录为合同/缺口。
- R09.4：字段宽度知识归 `serialization` schema；scene 手写 LE 复用 serialization 低层须先证明不扩大 networking 与依赖方向；`EntityHandle` pack/unpack 收敛到 serialization 内部；补 P1 覆盖（内嵌 checksum 破坏、ComponentTypeMismatch、stored-newer-schema、磁盘旧 fixture）；数学只统一 near 下界口径到 `kEpsilon` 并给 `orthoSize` 半高语义注释，其余数值/矩阵约定/精度/NaN 处理不动并记录缺口。
- R09.5：所有权方向按计划——会话/文档持有放置 lease，释放时机=场景替换、工作台关闭、进程退出；实体删除不释放；先确认"打开既有场景时资源如何加载"是否存在，若不存在则停止 wiring 并回报；无论结果，`PrepareMeshPlacement` 失败路径必须回收已 AddRef 的资源。

<a id="r10"></a>
## R10 — Render runtime、FrameGraph 与资源驻留

**入口：**`render_runtime_instance.*`、`render_runtime_pipeline_registry.*`、`frame_graph.*`、`frame_graph_compile_plan.*`、`frame_graph_physicalization_planner.*`、render_core、render_residency、render_transient_runtime、gpu_runtime、scene_renderer。**验证组：V7，真实输出/同步同时 V8。**来源：[E09](#e09) [E13](#e13) [E17](#e17)。

<a id="r10-1"></a>
### R10.1 — 先把一帧的有效数据和阶段读清楚【有界裁定】

从当前默认 Editor/runtime 产品调用，追 BeginFrame→Extract→BuildFrameGraph→physicalize→submit/abort→EndFrame。为 activeToken、activeSerial、transactionSerial、FrameInputState、snapshot、output binding 分别标明产生/消费/失效点。

消除同一阶段对同一不变输入的重复转换；保留后续阶段重新取得的有效性检查。scene capture request 与 pipeline request 如果代表不同领域仍保留，不能因字段相近直接合并。API 局部可改名/私有化，但保持 pipeline registry 的当前真实扩展职责，不自动引入新的 plugin 架构。

**验收：**正确阶段运行、重复 Extract/End、无活跃输入、stale token、错误 output id、跨帧调用、失败后的下一帧均有明确结果；SceneWithUiComposite 和纯场景路径分别验证。保留失败后 invalidate 的实际动作，不只返回一个 Err。

<a id="r10-2"></a>
### R10.2 — FrameGraph 编译与 physicalization 分阶段内聚【有界裁定】

读完整 compile/physicalization 链，区分描述校验、pass/资源使用关系、依赖调度、barrier/lifetime/alias 计划及实际后端内存要求。每次只整理一个算法家族，正常和失败输入同时对照。

可将纯算法与诊断格式化私有分离；只有真正相同的 texture/buffer/imported/history 规则才去重。公共资源身份、initial state、discard 规则、subresource 范围、ownership 和同帧 acquired target 约束保持。不能把 texture 和 buffer 的不同 initial-state 白名单统一成“状态有效就行”。

**验收：**无效描述、重复/未知资源、未写先读、合法初始内容、被丢弃内容、环/调度、生命周期重叠/不重叠 alias、physicalize 部分失败回滚。旧 golden 计划若改变，先证明是批准的算法变化，不能直接重录预期。

<a id="r10-3"></a>
### R10.3 — GPU Runtime、Residency、Transient 的状态分别有归属【有界裁定】

本包前置 R15.1 对应 M1，涉及失败退出还前置 M2a/已裁定终止政策。沿一次上传、资源驻留、framegraph 临时分配到 retirement collector 的实际路径，区分 CPU 资源引用、GPU allocation、residency entry、upload ticket 和完成 token。

检查调用者是否重复组装回收责任或对多个字段维护同义生命周期。允许在真实 GPU/驻留 owner 内集中同一协议，不能用一个 `ResourceManager` 合并所有域。已提交资源的释放必须有原来的完成证明；inactive metadata 回收不等于提前释放 GPU allocation。

**验收：**同资源重用、上传失败、capacity 不足、部分 batch、取消未提交 batch、retire 后重取、无新帧时收尾、设备失败；元数据容量和活跃字节分别可解释。不得加每帧 WaitIdle、强制清空缓存、吞 retirement error。

**R10.3 施工裁定（2026-09-16，负责判断者，M1/M2b/M2c 落地后）：**
- 范围：只收尾三件事——C13 入口校验、错误保留一致性、真同形收敛与验收补测；不重做 M1 记录回收/分项读数，不新造 lost 语义（沿用 M2c Abandon）。
- C13：在 `CreateEnvironmentRecord` 管理边界校验三组 blob 非空、尺寸/mip/字节覆盖 6 面 mip 链（复用 `ValidateEnvironmentResourceDesc` 语义）并返回 `InvalidData`；`UploadCube` 不是管理边界；MockDevice 同步补零尺寸纹理校验；补 residency 负例（Err 而非断言崩溃）。
- 错误保留：统一「主错误为根 + 清理错误 WithRelated」；无法向上返回的边界（noexcept/析构）必须由处理点自身记 Error（含 owner 与记录数）。`FailUpload` 类清理失败要么由 helper 自身记 Error、要么由调用方附加，不允许静默 `(void)`；mesh_upload 不得用清理错误覆盖主错误。`PipelineInstance::Shutdown` 健康路径 token 失败允许放弃（不 Destroy），但必须 Error 记录 owner/条目数/原因；Application 终态记录纳入路径级关闭失败计数（现有值可得时）。
- 同形收敛：residency 6-7 组 commit/rollback lambda 收敛为一个 helper；gpu_runtime staging 三处 Create→Write→Copy→清理收敛为内部 helper（batch/ticket 差异参数化）；batch 两段式小收敛；ledger release 循环在本 owner 内收敛并统一错误聚合；`UploadRecord` 的 staging offset/size/`ownsStagingBytes` 与 `StagingRingRecord` 同值双存收敛为 ring record 单一来源（保留 ticket 链接）。`CollectRetired` 分段、`RetireOrFatal` 重载、pool 立即/排队双形状、explicit/inert 容器布局保留或记录，不抽象。
- 读数口径：`liveRuntimeAllocationBytes` 拆开 allocation-record 字节与 committed RHI mirror 字节（新增分项字段，终端记录同步），满足「元数据容量与活跃字节分别可解释」。
- 补测：部分 batch staging 中途失败回滚、health 路径 Shutdown 携带已 physicalize pool、清理失败错误保留（可注入处）；已有同资源重用/retire 后重取覆盖不重复。Application 析构终态无直测则如实记录，不加测试专用接缝。
- 界外：C14/C15/C18、M3/M4 观测、GPU 真机门 B5、真实 lost 注入 B6、explicit 容器布局不属本包，不得顺手扩大。

<a id="r10-4"></a>
### R10.4 — Pipeline、Shader、Postprocess 与 Overlay 的消费边界【覆盖复核】

追默认 Forward 的真实 pass、shader package、material/mesh/texture 输入、tonemap、grid/outline。检查重复 render-setup 常量、能力声明、descriptor 转换与公用 pass 生命周期；同样形状的 pass 不自动做通用 pass factory。

shader stage/entry、反射绑定、alignment/格式、CPU/GPU 共享数据、linear/sRGB/HDR 路径是语义，不是命名。生成物从工具和 source 更新；纯 UI/命名改动不借机换采样或渲染算法。未实现的 RF-13～19 方向留在 feature 计划，不用“清死代码”否决已批准 roadmap。

**验收：**现有 Forward、shader contract、grid/outline、素材输入测试；受影响画面真实 GPU 输出和人工比较；资源关闭配对完成。文件更短但 CPU→GPU数据转换更隐晦，判定未改善。

**R10 施工裁定（2026-09-16，负责判断者）：**
- 波次：R15.1/M1 先行（本包前置且 R15 从早期启动）；R10.1、R10.2、R10.4 与 M1 同波次并行编辑批，返回后统一构建与定向测试；R10.3 待 M1 验收后单开，其失败退出部分随 M2b/M2c 闭合，未闭合前不自行定终止政策。
- R10.1：只消除同一阶段对同一不变输入的重复转换（serial 三副本、extent、outputSet、FrameResourceContext 重打包按证据收敛），后续阶段重新取得有效性的检查保留；`AbortFrame` 在 `Abort` 失败后不得用过期 token 继续推进，改为明确失败终止，现有 phase/invalidate 分层保留；`SubmittedUntrackable` 的 transient 必须给出完成证明主体（pool 设备回收是否等价 GPU 完成要证），证不出时在事务内收敛归还，不新增所有权层；pipeline registry 保持扩展职责与形状，`Find/Size` 只在零消费者且不承担扩展职责的证据下移除；补测试：重复 EndFrame、错误 output id、stale token、失败后下一帧、`SceneRenderPathAdapter` 直测、Editor 整链（SceneWithUiComposite 与纯场景分别）。
- R10.2：不引入依赖图/拓扑调度；"环/调度"验收按模型语义完成——证明环不可表达、顺序=声明序+Cull，测试覆盖顺序与 cull；`RequiresTransientPhysicalization` 与 planner post-cull 口径统一；`AliasBarrier.before` 文档/实现矛盾取自洽一侧修正并补测试；诊断字段（validationErrors/rejectionReason/diagnostics/budgetSnapshot/AliasHazard 索引）逐字段核对真实消费者，有消费者接 Err/DebugDump，无消费者如实记录；默认 Forward 的 CompilePlan 用现有 DebugDump 锁一份可比较 golden，不新建 golden 设施；alias 语义改动前必须查证官方文档（Vulkan memory aliasing / D3D12 AliasingBarrier）并留引用；Vulkan buffer/AS barrier 缺口记录给 R11，本包保证 Execute 失败不留半状态。
- R10.4：manifest 反射名向 shader/source 实际名对齐并让校验锁住相关槽位名；DXIL 至少校验容器 magic、大小与 manifest 哈希，深入校验留缺口；5 份 backend→bytecode 映射与 push/格式常量先证明同域再收敛，证不出如实记录；outline 直连 RHI 先补 device 侧配对证据，补不出时收敛进 gpu_runtime retirement（有界，不改呈现合同）；同形 pass 骨架不合并，RF-13~19 方向不动。
- R10.3（延后）：随 M1 波次执行；staging 记录只增（MEM-02）、`InvalidateForDeviceLost` 无生产调用者、Application 无最终 `CollectRetired`、transient pool 关闭吞错先在 M1 记录回归与分项读数，再在真实 owner 内收敛；CPU 元数据与 GPU 字节口径分开，不加每帧 WaitIdle、不强制清缓存、不吞 retirement error。
- 资料缺口：第三方语义查证（Vulkan/D3D12 alias barrier、DXIL 容器）由执行者在批次内以官方文档完成并在交付给出来源；查证结论若要求改公共合同，触发停止条件交回。
- 波次 A 执行记录：见 §7.1 的 R15.1-M1 / R10.1 / R10.2 / R10.4 记录块；R10.3 与 GPU/人工门见 B5。

<a id="r11"></a>
## R11 — RHI 与 Vulkan / D3D12 后端

**范围：**`engine/rendering/rhi/`、`rhi_dispatch/`、`vulkan/`、`d3d12/`。R11 已沿 factory、资源与命令三族、presentation owner / frame executor / retirement 链复核；保留 native capability 与同步差异。**验证组：V7、V8。**来源：[E03](#e03) [E13](#e13) [E21](#e21)。

<a id="r11-1"></a>
### R11.1 — 公共语义与实现适配分开核对【覆盖复核】

先对照两个后端实际实现的 Device/CommandList/resource/presentation 行为和 RHI factory。public descriptor 校验、公共不可用结果可在正确位置保持一致；原生 feature queries、layout/state、同步和 allocator 限制保留后端差异。

逐个薄适配函数回答其职责：接口隔离、类型转换、ownership、线程/错误边界还是原样无意义转发。只有最后一类可合并；即使当前只有一个实现，公共 RHI 接缝也不因数量少而删除。

**验收：**相同非法描述与 unsupported 请求的公共结果一致，已有后端选择/adapter/presentation 接线仍可运行。未实现能力仍明确 unavailable，不用另一后端的假结果兜底。

<a id="r11-2"></a>
### R11.2 — 后端资源与命令实现逐族整理【有界裁定】

按 buffer/texture、descriptor/pipeline、copy/draw 三个现有家族串行处理，每次只一个家族。读 create/destroy、slot/generation、binding、batch preflight、真实提交/追踪状态更新；核对 VMA/D3D12MA 和原生句柄 RAII。

**R10.2 移交缺口：**`vk_command_list` 当前只实现 texture/aliasing barrier，FrameGraph planner 对 live scratch/AS 显式报错（fail-loud）。若本包要支持 buffer/AS state barrier，在此按同一家族方式补齐并加后端验证，不能靠 planner 永远不产出。

相似 native cleanup 可以局部集中，但类型及依赖顺序要可见；不要为了源码对称新建共享 VulkanD3DBackend 模板。对 command validation 去重必须证明同一命令录制上下文内保证没有失效。对同一纹理 batch transition/restore 的原子追踪保持。

**验收：**部分创建失败、过期 handle、错误 buffer usage/范围、命令上下文不匹配、descriptor 生命周期、copy preflight 失败不产生半批提交；对应后端单测与真实 GPU gate。资源计数与native validation同时检查。

<a id="r11-3"></a>
### R11.3 — 多目标呈现、retirement 与设备失败不可简化成单一成功位【有界裁定】

联合检查 acquire 的 per-target 结果、单次 submit、多 present 结果、generation 切换、present completion 与 retirement storage。窗口 resize/关闭、队列完成、原生呈现完成可能是不同时间，必须保留区分。

设备失效的终止行为按内存专题 M2c 的闭合合同执行；未闭合时本包先补设计，不能自行视 device-lost 为“资源都已完成”。验证失败时不可加无限重试或正常路径全局 idle 作为替代。

**验收：**主/辅助目标部分不可用、单 target acquire/present 失败、重复 resize、旧 generation 延迟退休、两阶段目标关闭、健康退出与 device lost。后端缺失环境明确阻塞认证，不用文档或 CPU 结果签字。

**R11 施工裁定（2026-09-16，基点 `20d20642`）：**
- R11.1：保留 RHI factory、Device adapter、backend-private owner；它们分别承担后端选择、状态准入和 native 生命周期。公共 Buffer/Sampler 输入、Viewport 和整资源 texture barrier range 校验归 RHI；native feature、CBV 对齐、memory type、WSI completion 差异仍归后端。
- R11.2：buffer/texture → descriptor/pipeline → copy/draw 串行复核。修 Vulkan sampler feature 未启用、数组 view、uniform descriptor limits、vertex/index usage/范围和 barrier 半批发布；D3D12 descriptor writes 先整批准备。D3D12 单次 copy 与 Vulkan 单次 texture upload 复用已有 batch 协议；Vulkan 单次 buffer copy 可合法使用同 buffer 的不重叠范围，批量路径禁止同 buffer，故该两条入口不机械合并。pipeline reflection/layout、slot generation、native RAII 与延后释放保留。
- R10.2 移交：本包不启用 Vulkan buffer/AS/scratch state barrier。公共 API 和后端继续明确报错，新增真实设备测试证明混合 batch 的 unsupported 不留下前半批布局；FrameGraph 的 fail-loud 保留，不能写成已支持。
- R11.3：显式 Abort 与 submit 前失败回收归 Vulkan Device 的同一私有协议，逐 target 的失败均保留；不改 common progress、GPU/WSI 双完成证明、generation、两阶段关闭或 M2c Abandon。补零尺寸 follower 的主目标存活/恢复与真实双后端回归。真实 device-lost 注入仍按已有 B6 单列，不能以 CPU 错误分类测试或健康退出替代。

**RHI 后续扩展准入（2026-10-19 收拢）：**多 color attachment、非单采样、额外 binding 类型与新队列都由真实产品消费者触发，不按枚举差异或计划条目预置；相关能力仍按各自功能规格单独授权。扩展提交模型前先确定队列身份、上传失败资源所有权及等待期间 device-lost 的结束方式，保留当前单次提交完成证明，不将 blocking copy 改成全队列 idle。

两项按需维护责任继续保留：Vulkan 扩展函数加载增至约十处时再评估 volk，不为当前少量入口引入依赖；下次扩展 `CommandList` 纯虚接口时，先收拢共享 `MockCommandList`、`RecordingCommandList`、FrameGraph 本地 `MockCommandList` 与 `PostprocessCommandList` 的重复实现，保留命令顺序记录和专用失败注入，不能统一成全部返回成功。

<a id="r12"></a>
## R12 — 平台、窗口、输入与原生对话框

**入口：**`engine/platform/window*`、`event*`、`input*`、`native_dialog*`、`sdl3/`、`win32/`，以及 application routing 与 editor Chrome。**验证组：V10、V8。**来源：[E14](#e14) [E15](#e15)。

<a id="r12-1"></a>
### R12.1 — 窗口身份、放置、DPI 与关闭职责【有界裁定】

从创建一个主窗/浮窗到关闭追踪：域内窗口 key、platform WindowId、原生窗口对象、presentation target、Chrome 注册不是一件东西。检查重复 tombstone/slot 表是否各自有生命周期，不能凭两张 map 就合并。

窗口几何转换只在已知坐标空间内去重；保留逻辑大小、framebuffer、屏幕放置与DPI的区别。明确谁拥有关闭 veto、谁发起原生销毁、谁等待presentation retirement；不把它们藏在不透明析构链中。

**验收：**初次显示、DPI跨屏、负屏幕坐标、maximize/restore、关闭被 veto、辅助窗创建失败、owner关闭、重复创建销毁后的槽位/回调。启动 compositor 功能冻结保持，不新增可见特性。

<a id="r12-2"></a>
### R12.2 — 输入捕获与跨窗路由去重复【有界裁定】

沿 OS/SDL event→platform event→application routing→UI/gizmo/navigation 读取一个按下拖动释放链。把全局输入、窗口局部输入、UI 捕获和 Scene 编辑权限分清；同一 event 的两次读取可能服务不同阶段，不直接删除。

定位真正重复的 hit/capture/disabled 判定，归当前 owner；不要让每个 Pane 自己判断 process-level focus，也不新增通用 input bus。键盘快捷键、文本输入/IME、鼠标拖动在失焦与关闭时的结束责任明确。

**验收：**拖出窗口释放、跨 host、失焦、输入法组合、modal打开、disabled 控件、gizmo拖动期间取消、关闭后迟到事件；没有同一操作执行两次或被 UI 和 Scene 同时消费。

<a id="r12-3"></a>
### R12.3 — 异步原生对话框保持可观察生命周期【有界裁定】

当前 `NativeDialogOperation::Poll()` 有 Pending/Completed 和 optional path；用户取消与 native failure、未完成不是一个 bool。产品继续使用 Begin* + 正常帧 Poll，blocking wrappers 只按现有工具/测试合同使用。[E14](#e14)

检查重复回调封送、owner window 生存期、跨线程 State 的读写与完成发布；提取仅相同的 native 操作共同部分，不创建跨平台任意异步工作框架。确认窗口销毁后回调处理无悬空 owner。

**验收：**选择成功、用户取消、系统错误、关窗/退出时 pending dialog、多个请求准入、完成后重复 Poll、线程销毁配对。不能在 UI 绘制期间阻塞等待，以“流程少一层”为理由改变产品交互。

**R12 施工裁定（2026-09-16，负责判断者）：**
- **R12.1**：身份链/关闭职责已分层（FloatingWindowId→ImGui viewport→platform WindowId→native→presentation target→Chrome），不合并三套 slot/generation 表、不造 FloatingWindowManager（维持 R02.2）。真实施工点：① 核清并修正 aux `Renderer_SetWindowSize → NotifyPresentationTargetExtentChanged` 的坐标单位（主窗走 framebuffer 像素、aux 现传逻辑尺寸；以 RHI swapchain 期望为准，需要时按 framebuffer scale 换算并补回归）② `ViewportRecord.retirementTicket` 与 `RetiringWindow.ticket` 同一 ticket 双暂存收敛为一处 ③ veto/发起/等待写入现有合同注释（`editor-window-hosts.md`），不改行为 ④ 接受"预算耗尽/target 失败"作为 aux 原生创建失败的代理覆盖，不加 `PlatformWindowCreate` 注入接缝 ⑤ 不触碰 R11 的 `IsDeviceLost`/WaitIdle 语义。
- **R12.2**：不新增通用 input bus。P0 收敛：① point-in-rect 3-4 份（事件期/绘制期/pick）收敛到 `dgui` 一个含有限性检查的矩形包含原语，各阶段保留调用点 ② `InputCaptureState` 事件期+Tick 双写收敛为单一写入点（Tick/NewFrame 后），事件期只读最近 resolved，并把"事件期看到上一帧 capture"写成合同注释+测试 ③ 每帧 N+1 次 `QueryInputState` 收敛为每帧构建一次向下传 ④ navigation 按钮三处硬编码（router/builtin actions/RMB gate）收敛为单一声明来源，router 消费它。结束责任修复：`ImGuiPlatformInput::Shutdown` 显式 `SetTextInputEnabled(false)`；`ViewportInputRouter` 对 `WindowMinimized` 也 reset，不依赖 SDL 恰好同时发焦点事件。白名单保留：4 类 capture 状态、trigger/frame 两阶段、PM 与 editor 的 wantCapture 策略差异、chrome 事件期几何；capture 优先级写合同并锁测试。
- **R12.3**：状态模型保持 `Result` 外抛（Pending/Completed+optional path，取消=Ok(nullopt)，失败=Err），不改成四值 status。① 回调与测试 seam 统一走单一 `PublishCompletion`：首次完成生效、后续忽略/拒绝一致 ② 提取文件/文件夹 `Begin*` 的公共启动路径（单文件内），不造跨平台异步框架 ③ 退出/owner 销毁合同：回调只允许经 `shared_ptr<State>` 发布完成，不得触碰 owner/native 窗口；正常关窗路径已有 Defer，OS 退出路径不等（不引入 join/取消，SDL3 无此能力）；Platform 销毁不得提前释放 State（回调持有即存活，进程退出交 OS）④ 多请求准入维持各消费者单槽+交互冻结，平台不加全局门，写入平台文档 ⑤ 补测试：完成后重复 Poll 幂等、跨线程完成经 seam、owner 先于 Operation 销毁（回调安全）。
- 验证边界：`PlatformWindowCreate` 失败、真实 DPI 跨屏、真实拖出/跨窗释放、IME 组合、真实对话框成功/取消/关窗 pending 需真机或人工门 → 登记 B7；能分层的自动回归本波补齐。DPI 跨屏后字体/布局重建属既有已承认未来项，不扩。
- 界外：不得借机改启动 compositor 可见特性、不得改 R11 已验收的 device-lost/WaitIdle 语义、不得扩 UI 语言合同。
- 波次记录见 §7.1 R12 记录块；B7/C21/C22 已登记。

<a id="r13"></a>
## R13 — Networking 与 Replication

**入口：**`packet_reader/writer`、`network_ids`、`loopback_transport`、`replication_system`、capture/apply、snapshot/wire/schema/id_map。**验证组：V11。**来源：[E22](#e22)。

<a id="r13-1"></a>
### R13.1 — 精简 void adapter 的重复错误存储【定向实施前核对消费者】

`CaptureSystem::OnUpdate()`、`ApplySystem::OnUpdate()` 的主流程可以收成同域私有、返回 `Result<void>` 的单次操作，再由必须为 void 的 `OnUpdate()` 一次赋给 `lastError_`。可以用现有传播设施，但不能在 void override 里直接套会返回 Error 的宏。

保留每次更新重新设置 LastError 的时序、空包的正常成功、schema 只支持 Transform 的现有限制、SimulationStep tick、mainThreadOnly 和 sync point。检查 Result 消费/复制策略与 LastError 的现有调用者，不因清理改变错误被观察到的时机。

**验收：**schema错、缺SimulationStep、编码/发送失败、无包、解码/应用失败后下一次成功；原行为一致，原来的错误根因保留。不得扩成真实网络transport、扩大 replicated组件集或顺便实现未做的功能。

<a id="r13-2"></a>
### R13.2 — 协议编解码与 ID 映射的有界维护【覆盖复核】

读取 packet prefix/body 边界、snapshot/schema、announce/ID map 的正常与错误输入。`PacketReader::ReadBlob()` 在body不足时恢复prefix之前的游标，是有意的事务；不能以“重复错误处理”删回退。网络 ID 与 SceneEntityId 的映射有独立生命周期，不做字符串或整数强转替代。

仅集中当前同协议重复的长度/溢出/字段校验，保留wire字节、tick顺序、unknown/schema拒绝和乱序/重复的既有语义。网络与文件序列化的共同低层函数只有真实同契约时才复用，不造万能序列化层。

**验收：**截断prefix/body、超长长度、空payload、未知ID、重复announce、错误schema、原子应用失败不留下半变更；合法wire fixture不变。没有新漏洞证据时不扩功能，也不移除pilot只因消费者少。

**R13 施工裁定（2026-09-16，负责判断者，基点 `05010e4a`）：**
- **R13.1**：`CaptureSystem`/`ApplySystem` 收敛为同域私有 `Result<void>` 单操作 + void override 一次赋值；现状并非"同一错误存两遍"，按"每个失败分支复制同一出口"收敛。保留：入口清零、失败后下一次成功清错、空包=正常成功、schema 校验先于 ECS/transport、Apply 每 step 一包、sync point、`mainThreadOnly` 仅声明。Error 字段（code/message/subsystem/origin/contexts）逐字段不变，不加 `PropagateError` 上下文帧。补回归：失败→空包成功清错、队列满 Send 失败进入 `LastError`、多实体触发编码超包、schema/缺 step 负例的错误码与根因断言。不动 `VelocityIntegrator`，不抽公共基类，不引入真实 transport。
- **R13.2**：① **原子 apply**：现跨实体/后续组件失败会留下前段写入，与验收"不留下半变更"冲突——做两阶段（先全量 resolve/decode 暂存，成功后再统一写值与 `MarkTransformDirty`），wire 字节、错误码与失败点不变；batch-D "apply 中途失败立即停止"按本计划验收更新措辞。② 校验收敛：encode count≤u32、decode count≤remaining（带每种消息最小线宽）、包上限 `kMaxPacketBytes`、trailing 四类下沉到 `replication_wire` 单一 helper（不新层）。③ 保留：`ReadBlob` 事务回退（维持现状与测试，不强制让 snapshot 改用）、双键 IdMap 校验、Transform-only pilot、wire/disk codec 分离、无 tick/序号门禁。④ 补测试：重复 announce→`AlreadyExists`、组件 payload=0→`InvalidData`、apply schemaHash mismatch、announce 截断/空、snapshot 字节级 golden、`wireSize` 与 codec 编码字节数一致性、IdMap `Clear` 后 id 复用。⑤ IdMap 无 Remove、`Allocate` 上界与 `Clear` 复用属有意合同，注释写明，不新增接口。⑥ 不造万能序列化层、不移 pilot、不加去重、不扩 transport。
- 验证边界：本包为 CPU 定向回归；双进程/真网络不在范围内。

<a id="r14"></a>
## R14 — Runtime、labs、资源、生成器与交付入口

**入口：**`runtime-app/`、`labs/README.md` 与实际 lab 的 CMake/入口、`resources/`、`shaders/`、`config/`、`tools` 中对应生成工具、root/cmake 安装接线。**验证组：V12、相关 V7/V8。**来源：[E23](#e23)。

<a id="r14-1"></a>
### R14.1 — Runtime 与 labs 不是另一套产品基础库【覆盖复核】

检查 runtime main 对 Application/render path 的实际消费，以及每个当前已注册 lab 的 CMake、入口和下游依赖。不要只依靠可能过时的 README 罗列 lab；以实际 target/文件树补齐，例如后续新增的实验入口也要登记。

删除明确废弃、无合法消费者的实验胶水之前，确认其是否仍承担平台/GPU认证或用户当前实验。可复用生产能力回到对应 engine/product owner 后，lab 消费它；engine/editor/runtime/tests 不依赖 lab 实现。禁止复活旧 UI gallery作为兼容层。

**验收：**默认产品构建不被 lab 牵连；显式 opt-in 的仍在使用 lab 能独立构建验证；没有从 lab 反向 include 产品或从产品 include lab。保留可删除叶子，不把实验中硬编码自动推广为产品契约。

<a id="r14-2"></a>
### R14.2 — 资源与代码生成只维护真实来源【覆盖复核】

对当前使用的 icon atlas/roles、shader fixture、swizzle、BRDF/环境资源及 startup bundle，建立最小“输入→生成工具→输出→消费→验证”关系；这是来源检查，不新建通用资源血缘平台。

清除确认无消费的重复输出和过期工具入口；保留生成算法、许可、provenance和版本约束。仓库根 `imgui.ini`、截图、测试样本等按实际读取关系分类，不能看到配置就当垃圾删。生成文件不手工改漂亮，重生后确认只变预期输出。

**验收：**在固定输入/工具条件下输出可重现；用户资源不被动，fixtures能定位源；shader/材质及色彩空间没有无意改变。无法重生的历史fixture先保留并标来源缺口，而不是删除遮掩。

<a id="r14-3"></a>
### R14.3 — 构建、安装、资源根与配置一致性【覆盖复核】

从 root CMake、实际 install/package规则、runtime/editor资源根与 presets 出发。区分 repo-run 与 installed distribution；文档尚未完成的打包支持不能因为目录整洁就宣称完成。

已支持入口的复制资源规则、重复配置常量和路径探测可以在同一责任处合并；不新增第二套 vcpkg/cache/debug 树，不用当前工作目录隐式碰巧找资源掩盖路径缺陷。平台特定依赖保持 target-private/public 的真实需求。

**验收：**当前声称支持的启动方式均定位正确资源；从不同cwd启动的合同可解释；缺资源报错不是假成功。未支持的安装路径列为功能缺口，不纳入本轮“必须实现”的清理范围。

**R14 施工裁定（2026-09-16，负责判断者，基点 `edcdc954`）：**
- **R14.1**：硬隔离已成立（labs 默认 OFF、无产品↔lab 反向依赖、CI 跑 include 边界），本包做清点与去废弃：① 删除 `startup_handoff_probe`、`multi_window_presentation_probe`（admission 已过、无当前 gate/消费者；基线文档留档）；保留 `multi_window_lab`（H2 活跃人工认证宿主）与 `geometry_lab`（用户原型，登记进 `labs/README`，非 CMake）。`native_chrome_lab`/`rendering_lab` 保留，并在 `labs/README` 写明用途与最近验证日期。② `labs/README` 以实际 target 补齐，根 README 的 lab 数量同步。③ 修正 `imgui_backend.h` 过时注释（`Required` 已是产品路径）。④ `15-build-system.md` editor 链接描述与实际不符，修正。⑤ labs 规则的成对 fixture 与通用 link 方向审计属 R16（C25）。runtime-app 无 lab 混入，不改。
- **R14.2**：① `resources/engine/scene_preview.{ductmesh,ducttex,ductmat}` 补最小 provenance sidecar（历史 fixture、无生成工具、当前格式版本、加载方），不伪造来源。② `shaders/README.md` 的 CI 陈述改为实况（CI 当前 `-LE tools`，本地 daily preset 会跑），CI 门禁决定登记 C26。③ swizzle 补 `--check` + pytest（重算比对 committed `.inl`），不改输出位置与内容。④ 根 `imgui.ini` 移出跟踪并加 `.gitignore`（产品/测试均禁用 ImGui ini，无读取者）。⑤ D3D12 fixture `.sha256` 补工具测试校验。⑥ `imgui.ps.dxil` 的 dxc 版本不一致保留（无钉版 DXC，不重编），在 shader README 注明。⑦ `brand-duct-mark-128.svg` 作为品牌源保留（现按 256×256 画布更名为 `brand-duct-mark-256.svg`，内容未改）。⑧ editor_box 无重生比对、glslang 未钉版登记为来源缺口，不新增生成平台。⑨ `tools/migrate_result.py` 归 R16（既有 C5），不在此删。
- **R14.3**：① `shader_dir` 解析基准统一为与 `engine_resource_dir` 一致（未设置→编译期根；设置→相对 config 文件），删除字面量特例，`12-application.md` 写明。② README 运行模式（当前仅 `scene` 受支持）与运行路径（canonical 树）修正；`--project` 模式需 `--engine-resource-root` 的要求写明。③ 文档漂移修正：`15-build-system.md` root CMake 摘录补 `DUCT_BUILD_LABS`/`labs`/`generate_editor_box`；`editor-app.md` 的 CWD 措辞限定；`editor-ui-preview-visual-handoff.md` 死入口标注来源分支不可用（该历史 handoff 现归档于 `docs/archive/editor-ui/`）。④ 孤儿 `cmake/DuctConfig.cmake.in` 无消费者（install 未实现），删除；若被文档引用则改为缺口登记。⑤ 未使用 preset（`debug`/`development`/`release`/`ci`）与 `build/debug` 旧树本轮不动，登记 C27。⑥ 安装/打包按既有缺口声明不实现；`DUCT_EDITOR`/`DUCT_RUNTIME` 未用宏按文档修正处理。
- 验证边界：labs 删除后用现有 opt-in 命令做离线构建验证；不涉及 GPU/人工门。

<a id="r15"></a>
## R15 — 内存与生命周期横向主线

**注意：编号靠后，工作从早期启动。**唯一细则仍是 `docs/plans/memory-observation-plan.md`；这里负责与各刀的依赖和验收连接，不另造内存方案、指标schema或模型专属审计系统。**验证组：VM。**来源：[E17](#e17)。

<a id="r15-1"></a>
### R15.1 — 先处理已固定的 M1 / M2a，未闭合政策先裁定【引用执行】

M1 对应 staging记录管理与分项读数，M2a 对应 Editor 启动失败的 lifecycle 存活期。先在实际源码重核专题结论、失败入口及现有测试；分别作为小包执行。M1 应先有能观察旧错误的回归再修回收；M2a 应覆盖绑定成功后、后续初始化失败的真实失败链。

M2b 健康退出与 M2c device-lost全链终止仍按专题要求补齐跨owner合同，不能把“可以收尾”写成“全部资源已完成”。**纯CPU/UI局部整改不必等待整个memory专题；触及这些生命周期的包必须等待对应前置。**

**2026-09-16 更新：**M2b/M2c 跨 owner 合同已补（memory 专题 §4.3「M2b/M2c 闭合合同」）：M2b 补 Application 最终 `CollectRetired` + 终态快照；M2c 选定 Abandon 语义（`AbandonDeviceLostFrames` + owner 级 abandon 分支），不放宽 drain Idle；C17 由 lost 关闭路径消除。实施入下一波次，R10.3 待其完成。

**验收：**专题具名回归和必要原生/GPU证明；记录CPU元数据与GPU字节不同口径；源码静态风险、最小复现和实际运行分别标识。保留专题已撤回的错误推论，不复述“退出从不CollectRetired”等已被推翻结论。

<a id="r15-2"></a>
### R15.2 — 建立可解释的观测，不把监控本身做成 Slop【引用执行＋有界裁定】

按 M3/M4 的最小口径接线现有owner计数，采样数据归忽略的验证目录。每项写明采样时点、锁/遍历成本、统计的是 live/retiring/count/capacity/bytes 的哪一种；不把持锁扫描声称为O(1)，不把几个Duct计数声称为全部第三方堆覆盖。

选择固定工作集反复循环与持续引入新数据两个不同场景；先建立同版本/构建/设备/资源配置的比较基线，再判断“预期保留”“稳定容量平台”“持续增长”。预热和实际业务保留分开解释，不预设一个武断的百分比阈值。

**验收：**可以重复同一测量并解释变化来源，观测开销受控，关闭相关owner后的残留有出处；原始记录能映射受测源码/二进制。不能通过清缓存、截Undo、丢日志或WaitIdle伪造平线。

**R15.2 施工裁定（2026-09-17，负责判断者，基点 `17354660`）：**
- **开关**：环境变量 `DUCT_MEMORY_SAMPLING`（启动时读取，缺省关；发行不自动打开）。不做运行时切换、不扩 `EngineConfig` 持久 schema。
- **出口**：新写有界采样设施——600 条紧凑样本环形、2×8 MiB 轮转、场景摘要小文件、丢样计数；归属 `engine/application`（Application 持有 writer，editor-app 以只读值拷贝提交），现有日志出口无同等上限故不复用。
- **采样内容/频率**：1 Hz 低成本计数——GPU ledger 快照（M1 分项）、residency 指标、CommandStack 计数、ResourceRegistry loaded/slot/引用汇总、GPU lost 标志。`Allocator`/scratch/Jobs 失败槽/窗口 tombstone/UI 纹理/Undo 深层容量本轮标 **unavailable**，不生成假零。
- **新增最小只读 API（engine 内部，不涉平台）**：`CommandStack` 条目/游标/redo/merge 暂存计数；`Registry` 引用汇总（loaded 记录 refCount 之和，仅用于配对观察，不代替 refcount）；residency 指标扩入现有 `ForwardPipelineDiagnostics`（复用 `GetFrameDiagnostics`，不新增独立出口）。
- **线程/生命周期**：只在 owner 合法线程取值、值拷贝后交给 writer；不保存被观测对象强引用；不可得（锁/销毁中/lost）标缺样；lost 样本随状态标注，不伪造推进。
- **进程采样**：`tools/memory/` 外部脚本（JSONL：UTC、PID、private/working set/handles/threads/CPU），监控进程与 Editor 分离；与引擎样本用同一时钟对齐；脚本测试放 `tools/tests/`。
- **验证**：采样启停、owner 销毁、错误退出、写盘失败、缓冲/磁盘上限；R15.2c 跑两组场景（固定工作集循环、持续新增）并记录开关采样开销。C8：用户管理员清理 `.pytest-managed` 后恢复全量 pytest；在此之前用 `--basetemp`。
- **延后到 R15.3**：Jobs/窗口/UI 纹理/Undo 深层读数、WSL headless 泄漏门接线（C2/C4）、策略预算决定（Undo/缓存/日志类别）。device lost 真实注入仍挂 B6。

<a id="r15-3"></a>
### R15.3 — 其余增长归因、释放回归和日常维护接入【引用执行】

按 M5/M6 逐owner核对 ResourceRegistry引用、日志/diagnostics类别、Jobs失败slot、窗口tombstone、third-party/native堆及Undo保留。区分真正泄漏、待退休资源、allocator缓存、长期产品保留和未接入设施的潜在风险。

已确认的配对/失效bug回到真实管理者形成最小修复，不因“只是去味”搁置。缓存/历史上限等用户保留策略只给现状、成本、可选决策，不自动限额。回归进入现有合适测试目标；日常入口写到既定 `memory-checks.md`（有真实实现后才创建），不用新监控面板。

**验收：**每个高优先风险有修复与证明或明确阻塞/保留理由；全域覆盖盲区可见；触及资源生命周期的后续包能复用相关回归。没有运行堆分析不能写“全仓零泄漏”。

**R15.3 施工裁定（2026-09-17，负责判断者，基点 `148f67e9`）：**
- **C32 判据改述**：持续出帧时 `retiring` 不可能观测到 0（采样点在帧收尾后、记录要到下一帧 `CollectRetired`）；判据为“有界基线=`framesInFlight`(2)、交互峰值≤8、交互后回落、无跨帧累积；帧停止/关闭后归零”。`CollectRetired→0` 已由 MockDevice 用例锁定，不再要求持续出帧观测零值。
- **C33**：在 `duct_test_memory_sampling` 补“采样器存活期读盘”断言（601 次提交后、析构前盘上已有 600 行）；真机中段检查可选。
- **C31**：在 `ResolveShaderDirectory`（application 层）对显式 `shader_dir` 做存在性检查，失败信息附迁移提示（显式值相对 config 解析；删除该键回退引擎默认根）；`12-application.md` 失败时点改写；补 missing-dir 用例（不动 shader_system 文案）。
- **读数补齐（工程决定）**：① `FrameLifecycle::Diagnostics` 有界化（容量上限 + 丢弃计数 + O(1) 计数 getter；无产品消费者），计数接入采样；② `JobSystem` 增加 O(1) 只读计数（slots/free/failed）并接入采样；③ 窗口 tombstone、transient pool、allocator 维持 unavailable 并记录（不新增平台公共 API；allocator 产品无实例）。
- **回归**：diagnostics 重复 back-pressure 不增长（有界）、Jobs 失败槽计数语义、同资源重复 Load 的 count/refCount 差分、staging 重复上传（M1 既有）、采样上限（既有）。
- **M6 接线**：`run_wsl_linux_verification.ps1` 的 sanitizer 运行加 `SDL_VIDEODRIVER=dummy`；unit/integration 改为分阶段捕获+汇总（失败继续、最后非零退出）；`testing-gates.md`/`local-windows-setup.md` 同步；随后跑一次干净 WSL LSan 作为验收证据（B8 执行证据单独记录）。
- **采样关对照**：on/off 各 5 分钟短会话（用户操作），对照 `cpuTotalMs`/`private` 斜率；弱对照（35 分钟 on）不采用。
- **文档**：`memory-checks.md` 在 R15.3 收尾创建（真实命令+判读）；`docs/reference/memory/` 视精简结论需要。
- **用户保留项**：Undo 预算、缓存淘汰/自动卸载、日志类别上限只给现状与选项，不自动限额。device lost 真实注入仍挂 B6。

<a id="r16"></a>
## R16 — 测试、构建、工具与 CI 自身的维护性

**入口：**`tests/`、各层CMake、`cmake/`、`tools/build_test/`、`tools/ci/`、`tools/archmap/`、工具tests及 `.github/`。**验证组：V0、对应领域V组。**来源：[E04](#e04) [E16](#e16) [E21](#e21) [E24](#e24)。

<a id="r16-1"></a>
### R16.1 — 先测真实测试拓扑，再决定合并【覆盖复核】

读取 `duct_add_gtest` 等函数实现和当前生成的构建图，区分 executable、custom aggregate target、CTest条目、GTest case及动态discovery。源码中宏出现次数不等于独立程序数，测试多也不是Slop证据。

在同一现有构建树测有代表性的无改动build、单源变动、公共头变动、链接和测试发现成本。找共享依赖但无进程隔离必要的过细目标作为试点；native/GPU、death test、全局单例/静态注册、环境变量污染和不同平台条件有隔离价值。

**验收：**合并前后case集合、失败诊断、并发/隔离语义一致，且相关成本有测量；不是为了减少target数字合并。配置差异和支持范围不能混掉；性能数字写实测配置，不凭感觉给改善比例。

<a id="r16-2"></a>
### R16.2 — 测试锁行为，不锁无关实现细节【有界裁定】

随各功能改动核查相应测试：根错误/协议字段/持久字节可精确断言；无关的完整英文文案、helper数量、内部调用次序不应无理由冻结。先说明一个断言保护什么，才能删或改。

新增/修改断言按OVR-006：值用比较宏，浮点给明确容差，一个测试一个可命名行为。复用真正共享夹具，不做每层一个 mock interface；生成fixture应透明可读。只服务被批准删除的死API的测试可以同步删除，失败/恢复/并发回归不可因“太长”删除。

**验收：**故意引入一项当前包要防的错误，对应测试确实失败，恢复后通过；过滤器匹配非零。测试名字更短不是成功，能定位哪种行为错了才是。

<a id="r16-3"></a>
### R16.3 — CI 执行真实约定，工具的状态报告可信【有界裁定】

保留manual-only触发和已固定动作版本。当前classify以CI文件自身为固定path：若当前意图是完整手动审计，明确标记full模式，避免伪装成diff分类；若需要按变更执行，先确定base/head来源与无base时的保守行为，再接真实diff。触发政策本身不在本包自动变更范围。[E16](#e16)

检查工具对不存在目录、不可读文件、解析失败、空匹配的处理：不应该把没检查到当作全通过。边界checker核对真实依赖；naming heuristic已退役，不复活。必要规则的误报/漏报测试成对存在，避免只证明它会拒绝某几个旧类名。

**验收：**full与diff输入各有可解释测试；失败能返回失败，空测试集不通过；CI文案与真实跑的任务一致。单纯workflow写了step不等于它曾运行；执行证据单独记录。

<a id="r16-4"></a>
### R16.4 — CMake、工具和测试清单的同步清理【有界裁定】

围绕已经完成的结构调整检查过期source列表、无消费者target、重复编译定义、公共/私有link边界、文档生成接线与本地wrapper。工具按用途归属，不能把所有Python脚本变成新统一CLI；相同配置的重复解析才共享。

先确保当前目标和consumer完整再删除空TU/旧聚合target。移除接口或目录时同步tests/tool/generator/docs；但历史migration/fixture路径有真实复现价值时保留。archmap只按当前触发合同重生，不因一次普通改名重跑所有文档工具。

**验收：**增量与相关fresh配置都无隐式旧文件依赖；模块依赖方向保持，local/CI使用一致入口；构建和测试成本变化有记录。任何无意广泛重编先解释include/link原因，不凭新增PImpl或拆库“优化”。

**R16 施工裁定（2026-09-17，负责判断者，基点 `d3e0792b`）：**
- **R16.1（测量 + 两个试点合并）**：① 施工前抓 CTest JSON 清单作为 before；实测四类成本（无改动增量、单源变动、公共头变动、链接与 PRE_TEST 发现开销），用 `tools/build_test/profile_build.ps1` 与 `.ninja_log`/`CTestCostData.txt` 可复用证据，数字记录到 `build/verification/r16-wave/`。② 试点一：`tests/unit/math` 39 个单例 exe 合并为 `duct_test_math`（suite/case 名不变、CTest 前缀变化接受的同步更新所有引用过滤器）；试点二：`tests/unit/editor_app` 的 workspace 族合并（保留 env 变异、Win32 窗口、VFS 依赖目标独立）。③ 必须隔离的类别不合并：gpu/window/vulkan/d3d12 标签、integration、benchmark、死亡/内存安全、SDL 全局注册、env 污染、并发。④ C7：在 `duct_add_gtest` 显式设 `DISCOVERY_TIMEOUT`（30s），并记录 CMake 版本前置（GoogleTestAddTests 需 CMake ≥4.2）。
- **R16.2（断言契约）**：① 修 R09–R14 新增的 15 条 OVR-006 违规（比较宏）与 `test_editor_viewport_camera.cpp:116` 恒真容差；浮点统一明确容差。② 文案断言：启动 splash、PM、预览等完整英文属 OVR-007 用户保留面，**本轮不动**；DebugDump 全文 golden 维持 R10.2 裁定；`callOrder`/事件 exactly-once 属真实合同保留。③ 夹具：`TestFontResolver` 7 版本中逐字节相同的并入 `tests/shared/` 单一头；`IRenderPath` 替身等重复登记 C29，不在本轮扩散。④ 施工时对抽中包做一次"行为改坏→测试失败→恢复→通过"演练并留日志。
- **R16.3（CI 与工具可信度）**：① CI 六处 ctest 统一加 `--no-tests=error`；classify 改为显式 full 模式（去掉伪 diff 文案/自我指向固定路径的误导），不接真实 base/head（手动完整审计是当前合同）。② checker 加固：root 不存在/解析失败/0 扫描不得当通过（0 扫描输出显式计数并默认非零，提供显式 `--allow-empty` 逃生口）；`check_error_policy` 读失败改为干净错误而非 traceback；`audit_build_graph` 缺 `--build-dir` 时显式报告跳过而非静默。③ C25 落实：include checker 补 labs 正反 fixture；`audit_build_graph` 增加“产品 target 不得 link labs”规则与正负例。④ C26 裁定：shader 校验为**本地/WSL 门**（hosted runner 无钉版 glslang），保留 `-LE tools`，在 `15-build-system.md` 写明；README 已如实。⑤ C24：watchdog 失败/超时退出码可断言，测试补失败传播；输出证据仍以 `build/watchdog-logs/` 为准。⑥ C5：删除 `tools/migrate_result.py` 与其 46 例测试（迁移已完成、无产品消费者），hosted preflight 的红项随之消失；WSL 脚本保持各阶段独立 `--no-tests=error`，分项汇报登记为后续。
- **R16.4（清单同步清理）**：① 删 `tests/unit/editor_layout`、`editor_registry` 空目录与两行 add_subdirectory。② 删未用 preset `development`/`ci`；保留 `debug`/`release` 继承基与 `debug-no-benchmark`（`profile_build.ps1` 消费者）；`build/debug` 旧树只按既有 local-setup 清理产物、保留 `vcpkg_installed`。③ `DUCT_EDITOR`/`DUCT_RUNTIME` 无消费者，删除并同步 `15-build-system.md`。④ 测试重复编译定义（`DUCT_ENGINE_RESOURCE_DIR`/`DUCT_SHADER_DIR`/`DUCT_SHADER_PACKAGE_ROOT`）收敛到 `duct_test_shared` INTERFACE（同值者），不同值目标保留；⑤ `duct_test_mesh`/`duct_test_material_golden` 兼容 CTest 名保留并注明理由；聚合别名登记为开发者入口（R16.1 合并后同步改写）。⑥ `15-build-system.md` 的过期 source 列表改为按 target/变量描述，不复制全量文件清单。⑦ `tools/mcp_bocha_search.py` 保留并在 `tools/README` 登记用途；build 树 26 个陈旧发现文件在验证批清理（仅本任务拥有的构建树路径）。
- 验证边界：R16.1 合并前后 case 集合一致与失败诊断一致性以 `ctest --show-only=json-v1` 对照为准；CI 合同由 workflow 契约测试+本地等价命令验证，hosted 执行证据当前不可得（登记 B8）。

<a id="r17"></a>
## R17 — 文档、最终模块拓扑与覆盖闭合

**入口：**`README.md`、`docs/README.md`、`CODEBASE_REALITY.md`、架构图/模块合同、现有plans/archive、根AGENTS与转发文件、整个first-party树。**验证组：V0及集成门F。**来源：[E01](#e01) [E02](#e02) [E18](#e18) [E24](#e24)。

<a id="r17-1"></a>
### R17.1 — 当前事实只保留一个入口，历史仍能追到【有界裁定】

README说明当前能做什么、怎样启动/构建、从哪里改功能；实现状态来源核对CMake与代码，不复制一份超长总量表。CODEBASE_REALITY若保留数值，标清日期与范围，同批重枚举；不能混用不同月份模块数相加。

活跃架构/专题合同只说明当前责任与未完义务；旧批次代号、迁移故事、已结束逐项验收记录移到合适历史位置。只归档确已结束内容，正在处理的memory/feature合同保留当前入口。agent配置转发到唯一规则，不各写一套。

**验收：**新维护者能找到真实启动、代表性功能入口、测试方法、当前缺口；文档链接和符号定位有效；没有“计划存在=功能实现”。不建新的品牌式架构术语来遮盖尚不清楚的责任。

<a id="r17-2"></a>
### R17.2 — 最后再检查模块边界，而不是先大搬家【有界裁定】

以已完成的完整功能链和实际CMake依赖图判断：还有哪些目录/库只增加跳转，哪些公共头暴露了私有职责，哪些同域小文件应放近。结构调整先证明当前消费者和编译影响，按一个边界一包；没有新产品consumer不加engine库。

不要让“engine里出现editor词”直接决定移动；也不要把一切改成按feature目录。合并/私有化后的依赖、include自包含、平台条件、测试/动态注册都要跟踪。局部改名让真实调用自然即可，不恢复全仓词表审批。

**验收：**主要概念减少或职责更清楚，调用者不需了解内部机制；没有循环依赖和header偶然透传；修改某功能不再牵动无关模块。不能以库少了几个、文件夹更对称作为唯一理由。

<a id="r17-3"></a>
### R17.3 — 全仓覆盖复核与最终维护阅读【覆盖复核】

重新枚举实际first-party树，把新增/遗漏内容分配到本计划已有领域；第三方/生成输出检查接入与来源，不手工“去味”。每个领域最终只有四种结论：已整理并验证、有理由保留、明确阻塞、未完成。未完成不能写为不适用。

执行文末维护阅读场景，确认长期合同、代码和测试一致。对已清理范围复查是否在后续feature迭代中重新出现旧重复；发现复发回到真实管理处修，不再新增一条全仓禁令。

**验收：**覆盖表闭合、高优先风险有去向、所有声称通过的项目都有相符证据、用户保留人工门已完成。无法证明的部分明确列出。彻底意味着范围没有被遗忘，不意味着为了清零列表强改所有代码。


<a id="verification"></a>
# 五、构建、测试、阅读与集成验收

## 5.1 所有“通过”都必须有适用范围

本文件列出的目标来自已读取的 CMake，适用于审查基线；到达未来批次时再次核对。这里不是要求每批运行全部目标。**构建目标名、CTest test 名、GTest suite/case 名和最终二进制路径是四件不同的事。**

每个包只运行覆盖其实际变化的具名目标、行为和必要消费者。公共头/模板/依赖变化扩大到有差异的直接及传递消费者；单纯局部名称不自动触发全仓build、GPU截图或Linux双编译器。完整回归集中在阶段集成门，不以commit次数触发。

不得用旧二进制验证新源码；不得把过滤匹配到零项当通过。CTest在discovery阶段可能调用其他测试程序，`-R` 不天然隔离整个discovery，先在当前已生成的模块目录检查范围，必要时使用已经确认的测试二进制和GTest过滤器。

## 5.2 验证组索引

以下是**已确认的入口与重点**；“待定位”表示本次未把该域全部目标读取完，执行前必须从指出的CMake/合同取得实际名称，而不是自创目标。

| 组 | 已确认入口 / 目标 | 必须覆盖的性质 |
|---|---|---|
| V0 工具/文档 | `tools/tests/test_check_error_policy.py`、`test_check_ui_architecture_boundaries.py`、`test_ci_workflow_contract.py`；相关checker；`git diff --check` | 正反例、扫描范围/解析失败、manual-only政策、链接与当前事实 |
| V1 资产/产品 | `duct_test_editor_utility_pane_integration`，其SOURCES包含ProjectAssets、AssetBrowser projector和folder edit测试 | 操作成功/取消、stale epoch、写盘后发布失败、文件夹编辑、真实UI语义 |
| V2 Workspace | `duct_test_editor_workspace_session`、`duct_test_editor_workspace_state`、`duct_test_editor_workspace_accepted_state`、`duct_test_editor_workspace_layout_ops`、`duct_test_editor_workspace_geometry`、`duct_test_editor_workspace_codec`、`duct_test_editor_workspace_composition`、`duct_test_editor_scene_workspace_policy` | layout不变量、手势顺序、恢复、持久化ACK、跨host |
| V3 UI/PM | `duct_test_project_manager_surface_route`；PM/DGUI/widgets/surfaces详细目标按各自当前CMake与试点spec定位 | 几何边界、float反例、focus/disabled/IME/scale、Canvas有效期；人工视觉单列 |
| V4 Application | `duct_test_editor_bootstrap`、`duct_test_editor_run_outcome`、`duct_test_editor_startup_gates`、`duct_test_editor_startup_session`；Application域目标从 `tests/unit/application/CMakeLists.txt` 核对 | 创建失败撤销、取消、一次终结、主/辅助窗帧驱动 |
| V5 Resource | `duct_test_resource_registry`、`duct_test_resource_handle`、`duct_test_resource_ref`、`duct_test_resource_ref_resolve`、`duct_test_asset_registry`、`duct_test_asset_manifest_mount`、`duct_test_resource_load_queue`、`duct_test_load_plan`；写盘工具测试按 `tests/unit/tools/` 和工具CMake定位 | 引用配对、generation、重入/rollback、身份与journal恢复 |
| V6 Core/Jobs | `duct_test_jobs_job_system`、`duct_test_jobs_parallel_for`、`duct_test_jobs_shutdown`；Core/Math分目标按 `tests/unit/core/`、`tests/unit/math/` 当前CMake定位 | 线程/异常/停止协议；所改基础类型与不同消费者；单位/数值合同 |
| V7 Rendering CPU | `duct_test_frame_graph`、`duct_test_frame_graph_physicalize`、`duct_test_render_core`、`duct_test_render_runtime`、`duct_test_forward_pipeline`、`duct_test_shader`、`duct_test_analytic_grid_overlay`、`duct_test_editor_selection_outline` | 阶段、资源依赖、compile/physicalize失败、shader/overlay合同；不等于GPU认证 |
| V8 RHI/GPU | `duct_test_rhi_types`、`duct_test_rhi_device_lost`、`duct_test_presentation_target_registry`、`duct_test_presentation_target_retirement`、`duct_test_rhi_presentation`；D3D12条件目标包括 `duct_test_d3d12_frame_fence`、`duct_test_d3d12_present_status`；真实GPU/window gate按当前integration合同定位 | Vulkan/D3D12真实输出、同步、per-target呈现/退休、validation、设备失败边界 |
| V9 Scene/ECS | `duct_test_scene_world`、`duct_test_scene_subtree_snapshot`、`duct_test_scene_hierarchy_order`、`duct_test_scene_serializer`、`duct_test_transform_dirty`、`duct_test_dual_domain_handoff`、`duct_test_scene_compute_world_transforms`；ECS/serial具体目标按各域CMake定位 | 身份、树结构、回滚、unknown component、调度/ECB顺序、序列化兼容 |
| V10 Platform | `duct_test_editor_chrome_controller`、`duct_test_editor_input_ownership`、`duct_test_editor_viewport_input_router`；platform/native目标按 `tests/unit/platform*` 与integration实际接线定位 | 生命周期、线程、窗口失效、DPI/IME/focus、原生dialog取消 |
| V11 Networking | `duct_test_replication_system`、`duct_test_replication_capture_apply`、`duct_test_replication_snapshot`、`duct_test_replication_wire`、`duct_test_replication_schema`、`duct_test_replication_id_map`；packet目标按networking CMake定位 | wire不变、游标/应用事务、未知身份、lastError时序 |
| V12 Runtime/labs/content | runtime实际CMake、仍使用的lab opt-in targets、相关生成器/资源测试 | 默认产品与lab隔离、可重生来源、声明支持的资源根和交付路径 |
| VM 内存 | 既有 `memory-observation-plan.md` 的M1～M6、实际source/build匹配的采样与回归 | lifecycle、活跃/退休/历史记录分项、引用配对、第三方盲区与保留策略 |

**重要例外：**有些custom target只是聚合依赖，不是可运行的测试。例如资源CMake中存在聚合与runtime test注册并用，不能把它们当成同一计数。D3D12目标受配置条件控制，不存在时不凭名称强行构建；需先确认本包支持范围与当前canonical配置。

## 5.3 Windows日常执行方式

以下命令在实际仓库根、当前规范的Windows环境中执行。本次没有运行这些仓库命令。它们是入口示例，不代替对应包的目标选择和现有watchdog规范。

```powershell
# 只读起点。先确认当前目录确实是用户的仓库。
git rev-parse --show-toplevel
git rev-parse HEAD
git status --short

# 对指定包查看相关差异，不清空整个工作树。
git diff -- editor-app/app/product tests/unit/editor_app

# 示例：只构建Asset Browser相关的现有测试目标。
.\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja `
  --target duct_test_editor_utility_pane_integration

# 从已生成模块目录查看发现结果；路径不存在要查原因，不另建一棵树。
ctest --test-dir build/debug-msvc-ninja/tests/unit/editor_app -N

# 工具变更只跑对应工具用例，按本包范围选其一或组合。
python -m pytest tools/tests/test_check_error_policy.py -q
python -m pytest tools/tests/test_check_ui_architecture_boundaries.py -q

git diff --check
```

已确认的日常构建preset是 `debug-msvc-vcpkg-ninja`，输出树 `build/debug-msvc-ninja`；共享vcpkg路径与测试preset按当前AGENTS/OVR-011。不能使用不存在的 `debug-vcpkg`、裸debug、临时换NMake、第二套根vcpkg或随意新增Debug树。[E01](#e01)

预计广泛重编时，先从当前 `CMakeCache.txt` 读取实际Ninja路径，对**具名目标**执行Ninja dry-run：`<当前Ninja> -C <已有构建目录> -n <目标>`。不要经PowerShell wrapper误传 `cmake --build ... -- -n` 而实际触发构建。长构建/测试使用仓库既有watchdog；不关闭用户或其他任务进程，也不并发Ninja访问同一构建树。

## 5.4 构建/测试预算不是拍脑袋的时间上限

任务开始时列出具名目标与必要测试；dry-run若显示超出当前责任的广泛重编，先判断是公共头/模板/链接的真实影响还是不必要接线。预算不足时停在可解释状态，报告剩余验证；不能把未跑的GPU/平台测试改成可选以满足时间。

同一个失败原因不原样重试。先分代码、配置/环境、过滤/discovery、锁/进程、旧产物、平台不支持，再只重跑被修复的范围。已有对等版本/配置/产物的有效证据可复用；无关文档修改不使全部测试失效。

## 5.5 六道集成门

| 门 | 时机 | 技术验收 | 人的阅读/操作验收 |
|---|---|---|---|
| A 产品责任 | R01/R02完成 | V1与相关产品帧回归；不重复提交、epoch与receipt正确 | 追一条文件夹重命名；正常与失败处理主要在同一功能范围 |
| B 编辑交互 | R03/R04/R05完成 | Workspace不变量、codec、geometry、DGUI/PM边界 | 拖动/取消/关闭恢复/缩放/重启布局；无外观交互倒退 |
| C 数据与生命周期 | R06/R07/R08/R09完成 | 创建撤销、资源引用、Jobs关闭、Scene恢复/调度/序列化 | 解释一项资源从获取到释放；解释删除撤销后身份/结构恢复 |
| D 渲染与平台 | R10/R11/R12完成 | 两个当前支持后端、真实GPU/window与validation、相关内存前置 | 从一帧入口追到submit/present/retire；主辅窗口行为完整 |
| E 运行与观测 | R13/R14/相关R15完成 | 网络回归、runtime/lab/内容来源、可比内存循环 | 区分未接入能力、预期保留、真实泄漏、缺失的环境证明 |
| F 全仓交接 | R16/R17完成 | 相关集成回归、依赖图/文档与覆盖表一致 | 下节维护实验通过；不存在未分配区域与虚构完成状态 |

这些是阶段验收，不要求每个小包重复全套。缺原生环境、GPU或人工结论时，标明哪一道门未过；不能写“所有已完成，剩人工”却把本阶段状态置为已验收。

## 5.6 新维护者的实际阅读实验

对每个场景，不提前给出一串解释性文档来帮助读者绕过糟糕源码。允许从README/模块入口定位，然后主要读源码和相关行为测试。记录：入口、权威状态、正常工作位置、失败终点、应改文件和应跑测试。

| 维护需求 | 应主要落到的领域 | 不可接受的结果 |
|---|---|---|
| 重命名失败后保留用户输入 | Asset Browser编辑/composition私有功能 | 必须先理解整个渲染帧或全产品Surface |
| 新增一种Workspace内部Intent | Workspace分发/对应操作 | 还要记得在几个中央文件补分支，否则静默成功 |
| 关闭再显示浮动Pane | Workspace恢复 + 浮窗运行态边界 | 两个模块都直接修改accepted layout |
| 创建阶段某一步失败 | Application/bootstrap/对应owner | 猜测析构顺序，靠退出后无崩溃判断清理正确 |
| 一个资源反复使用后退出 | Resource/GPU既有owners | 只看到loaded count为零，就不知道引用/retirement是否结束 |
| 删除实体再Undo | Scene快照与命令 | 运行时handle代替持久身份，恢复逻辑散在UI |
| 某个辅助窗口present失败 | RHI per-target结果与应用终结 | 一个bool遮住其他目标已提交/仍需退休的事实 |
| 诊断一次内存持续增长 | 内存专题+实际owner数据 | 清缓存才能回落，或观测无版本/时点无法比较 |
| 读一个旧项目/损坏包 | serializer/codec的入口与验证 | 静默重置冒充成功，或要改全仓万能解析器 |
| 接续上周的翻新工作 | 本总计划状态 + 唯一专题合同 | 找三份“最终版”和模型记忆才能知道何时该停止 |

没有硬性“最多三次跳转”之类分数。确有资源、平台、线程或事务职责的跳转保留；**每个额外边界都能说清自己保护什么**。

<a id="adversarial"></a>
# 六、对抗性复核：防止清理制造新的 Slop

## 6.1 每一包都要查的十二种反效果

| 自称改善 | 反问 | 不通过时怎样处理 |
|---|---|---|
| 大文件拆小了 | 工作是否只是搬到几个共享整个Impl的文件？ | 重新按职责收窄参数与状态，不再拆文件 |
| 抽象统一了 | 当前真实消费者是谁；它减少了哪个协议？ | 无真实收益就撤掉新增层 |
| 防御代码少了 | 保证由谁建立，之后有没有跨帧/异步/回调失效？ | 恢复必要校验或先修类型/生命周期 |
| 状态少了 | 被删除的是同义状态，还是snapshot/rollback材料？ | 恢复正确时间/事务边界 |
| Result更简洁 | 是否把取消、无数据、失败、已提交后失败混为一谈？ | 在原领域恢复明确结果分类 |
| CI绿了 | 是真实跑完，还是路径没扫到、零测试、全白名单？ | 修验证接线，拒绝用绿灯代替事实 |
| 内存不涨了 | 是否清缓存、删Undo、丢日志或强制WaitIdle？ | 撤销改变产品策略的掩盖性修法 |
| 后端更对称了 | 是否牺牲平台原生语义，只追求相同函数布局？ | 保留必要差异，公共合同对齐即可 |
| 名字更短了 | 单位/坐标/所有权/持久身份是否丢了？ | 恢复语义，不按词数考核 |
| 文档更清爽 | 未完合同、失败案例、人工门是否被一起删掉？ | 保留义务入口，历史另归档 |
| 测试更少了 | 是移除了死API测试，还是删掉难通过的回归？ | 恢复有行为价值的测试 |
| 「性能更快了」 | 是否同配置测过；有没有把copy换borrow导致悬空？ | 先证明正确，再报告实测变化 |

## 6.2 四个必须分清的示范

**相邻准入重复与阶段校验不同。** `SubmitWrite()` 的紧邻重复可以定向收敛；frame token 在不同阶段被重新检验不能机械删。Session创建中修改浮窗身份后再验证也不是“重复函数调用”。

**合法命令交接与无职责转发不同。** Asset Browser的dispatcher→composition交接承担跨帧form与modal协调，保留；中央Surface亲自理解资产源路径/回执细节则应核对能否回到现有功能责任。减少跳转不能以打破阶段为代价。

**引用计数与资源数不同。** Load命中已存在资源可以只增引用、不增loaded count；FindLoaded可只借用。二者“代码像”不等于应统一。[E10](#e10)

**不漂亮的数值检查可能正确。** PM的NewProject第二次宽度检查存在binary32反例；未经证明不能按“已经入口验证过”删除。前置条件推导必须包括当前实际数值精度。[E18](#e18)

## 6.3 自查与验收者的职责

执行者检查实际diff、相关测试和上述反效果，不把自查称为独立审查。有指定验收者时由验收者读源码与证明；人工视觉决定由用户或授权的人作出。大范围架构/生命周期重构必须在施工前完成设计裁定，不能把设计留给低能力执行模型边写边猜。

验收看正常路径和所有保留失败合同，也看读者理解成本。无新缺陷并不自动等于改善；如果只换名字/搬文件而没有消除阅读障碍，可判为无收益并保留原实现。

<a id="completion"></a>
# 七、接续、进度与“彻底完成”的定义

## 7.1 最小进度记录

只维护下表中的当前包、已结束主线和阻塞。每包验收后记录一行，必要的详细合同链接到已有专题；不要将完整构建输出、逐个符号判词和模型对话复制到这里。

| 字段 | 当前状态 |
|---|---|
| 施工 baseline | HEAD `72cb7a45`（A6 改名交互已提交，待人工复验）；每日树全量 CTest 4333/4333；GPU 15/15、WSL LSan 7/7 为 B9 基点结果。日常树 `build/debug-msvc-ninja`、GPU 树 `build/debug-msvc-ninja-gpu`、`build/debug-msvc-asan`。工作树 clean |
| 计划审查基线 | 编制时远程 `f320596e`；第八章索引行号/符号以该点为准，开工包按当前 HEAD 重核 |
| 当前施工包 | 计划全部代码与自动化门已收口；A6 改名交互已实现待用户人工复验。仅剩 **A1–A6/B7 人工门**与**阻塞项 B6（真机 lost 注入）、B8（hosted CI 证据）、C1（UI checker 41 条）**；C38–C40 已登记待后续。 |
| 受保护 dirty | 无其它会话 C++ dirty；工作树 clean（A6 `72cb7a45` 已提交） |
| 代码修改/提交/推送 | R00–R01、R02.1–R02.3、R06.1、R03.1（`79bbb207`）、R03.2–R03.4（`0d6a503a`）、R04.1–R04.3 与助手收敛（`79fdd604`）、R05.1–R05.4 与轴色收口（`963999a8`）、R06.2/M2a（`8164e8f9`）、R06.3 收尾 B1–B3（`9321647b`）、R06.2 GPU 失败演练 A1（`ef474388`）、工具测试常量修正（`c0021c52`）、全仓格式化 D1（`1097b8c2`）、R07.2（`fc465fe9`）、R07.3（`bd4ddc58`）、R07.1/R07.4（`d0fefb88`）、R07 进度（`0bc3c457`）、Grok 优化（`a59d7ce2`）、摩擦登记（`40586781`）、R09.5 指派（`1a35b2e7`）已提交；R08.1 收敛/ASan 预设/计划记录（`3249f3a9`）、R08.4 Jobs（`e508fcf1`）、R08.2 路径收敛（`bf0767c5`）与审查修正（`4da9a28c`）、R08.3 时间/日志（`954af546`）及 geometry lab 搬迁（`0b38e68e`）、R09.1 首批与 R09.5 放置 lease（`094858bb`）已提交；R09.2/R09.3/R09.4（`9901f805`）已提交；R10 波次 A（R15.1/M1、R10.1、R10.2、R10.4，`bcc6380f`）已提交、待用户验收；M2b/M2c 合同记录（`360a1d5b`）已提交；M2b/M2c 实施（`af4c58e2`）已提交并验收；R10.3（`3d92a1d9`）已提交、待用户验收；R10 审查修正已进入 `20d20642`；R11 首轮已进入 `2bd9c570`，审查修正（`692ddb55`）已提交；R12（`f943ccbc`）已提交并验收；用户 input 重构（`d4b9af58`、`05010e4a`）已提交；R13（`d964f188`）已提交并验收；R14（`41437372`）已提交并验收；R16（`e0302d3c`/`76cd202a`）与 P3 批（`156ca8d4`/`7b399b7f`）已提交并验收；R15.2（`45c02807`/`148f67e9`）与 R15.3（`737c7318`/`03ddd701`）已提交并验收；WSL 门修正（`f8722a3c`/`44002d3e`）已提交；R15.4a（`d73fe125`/`c37698b5`）有条件通过、R15 通过；P2 修正（`20958476`/`8fc9b320`）、打钟（`607177a1`）、诊断计数（`7e184dc7`/`a97bf259`）、R15.4b（`5f634e73`/`f2370a68`）、R17.1/17.2（`1e485234`）已提交；A6 改名交互（`72cb7a45`）已提交、待人工复验；未推送（本地领先 `origin/main` `d4b9af58`，距离以 `git rev-list --count` 为准） |
| C++/CTest/平台/GPU/人工UI | R11 首轮历史验证见下方执行记录（本次修正另列）：MSVC 两后端和 Editor 已构建；RHI/V7 594 项 + Vulkan 专属 105 项通过。真实 D3D12/Vulkan 共 85 个具名用例最终通过（初跑 84/85，夹具修正后多目标 16/16；公共 barrier 回归单项重跑通过）。透明桌面像素复跑 3 次通过。未运行 Linux、ASan、真实 device-lost 注入；自动桌面像素检查不代替用户视觉验收。日志位于 `build/verification/r11/`。R12：定向构建通过、ctest 305/305、审查修正批 181/181；clang-format/`git diff --check`/`check_error_policy` 通过；日志 `build/verification/r12-wave/`。R13：定向构建 26 步一次通过；9 目标 65/65，审查修正批 capture_apply 7/7、announce 12/12；日志 `build/verification/r13-wave/`。R14：主树构建 29/29；CTest 41/41（资源根 18/18 含 literal 用例）；labs 临时树 configure+dry-run（3 target 在图、375 步、树已删）；tools pytest 240/240；include checker 0 违规；日志 `build/verification/r14-wave/`。R16：全量 CTest（no-benchmark，`-j 4`）4284/4285（唯一失败 C8 环境项，180s）；关键目标 356/356、math 39/39；python 263 通过；前后端 checker/archmap 干净；改坏→恢复演练通过；日志 `build/verification/r16-wave/`。R15.2：目标批 91/91 构建；190/190 测试含采样设施 10 例与编辑器填充 3 例；采样点帧序修正后复验 61/61；工作区 35 分钟测量见记录块。R15.3：目标批 97 步 + 全仓补齐 124 步（30:31）全绿；ctest 148/148（C31/诊断有界/失败槽/采样 5 字段/C33 均实际运行）；WSL 脚本测试 9 passed；checker/格式/diff check 全绿。WSL LSan（2026-09-18）：7 阶段全 PASS（10:55，修复 4 类问题后）；对照 on/off 稳态核占用 1.017 vs 1.001。R15.4a：构建 153+278 步全绿；command_stack 21/21、residency 35/35、forward_pipeline 34/34。P2 修正：69/69 + `duct_editor` 重链。R15.4b：目标批 151 步构建通过；ctest 177/177（含 RHI 预算/双后端/采样计数）。R17.1/17.2：核心库+7 测试+editor 构建通过（全仓补齐 296 步，续跑 71/71）；ctest 149/149；文档 380 链接可解析；include/error/format/diff 门禁全绿。未跑 GPU 树/人工视觉。A6：目标批 15/15 构建；定向 ctest 281/281；全量 CTest（no-benchmark，`-j 4`）4333/4333；clang-format 全绿（除登记 C40 的基线文件）；未跑 GPU 树 |
| 最早的安全前置 | R15.1/M1 与 M2b/M2c 已落地；R10.3 已实现；审查修正补 Open-transaction lost 回滚与 Application WaitIdle 政策。真机 lost 认证仍挂 B6 |
| 既有完成、不重做 | Result 能力与代表性 `DUCT_TRY` 迁移；域命名空间承载身份（`7d9c8b1b` / `f320596e` / `85426b2b`）；已废弃全仓命名扫描流程及对应棘轮工具 |

```text
R11.1 | 首轮记录，已进入 2bd9c570 | 2026-09-16 / 基点 20d20642
裁定：RHI factory 负责后端选择，public Device adapter 负责状态准入，backend-private owner 负责 native 生命周期；这些薄接缝均保留。公共描述校验收回 RHI，native feature/allocator/对齐与 WSI 差异不强制统一。
实现：Buffer usage/memory enum、Sampler enum/finite 参数、Viewport、whole-resource texture barrier range 使用公共校验。D3D12 删除对应 sampler/viewport/range 重复实现。Vulkan 启用已支持的 samplerAnisotropy，仍按物理设备上限拒绝非法请求。
验证：shared integration source 分别编译到两后端，要求 validation facilities 可用；相同非法描述、viewport、stale generation、buffer usage/range 均经真实 Device 入口。CPU 数量与 GPU 终态见本包总验证记录。
保留：未实现能力继续显式 unsupported；未增加公共 API、后端兜底或跨后端模板层。
```

```text
R11.2 | 首轮记录，已进入 2bd9c570 | 资源 → descriptor/pipeline → copy/draw
资源：保留 VMA/D3D12MA RAII、generation registry 与延后释放；修 Vulkan array image view 和 uniform descriptor native limits。pipeline reflection、layout compatibility、shader 格式选择有真实职责，不拆新设施。
事务：D3D12 descriptor update 先准备完整 writes，再发布 native descriptor/resource references；Vulkan barrier 先准备完整 native barrier 和 pending layouts，再按顺序录制/发布。后项失败不留下前半批。纹理只接受 whole-resource 范围；buffer alias native offset 以 buffer 为原点。
收敛：D3D12 两条单 copy 和 Vulkan 单 texture upload 复用既有 blocking batch。Vulkan 单 buffer copy 的同 buffer 不重叠语义不同，保留独立路径；没有为了代码对称缩窄该合同。
回归：非法后项 copy 后读取目标字节不变、descriptor 半批失败后 group 仍未写、barrier 半批失败后公共 CopyTextureRegion 仍接受原布局、nonzero backing offset alias、mip/array/cube、native validation 与资源 leak report。integration 不读取 backend-private 状态。
缺口：Vulkan buffer/AS/scratch state barrier 未启用；这是计划中的条件性扩展，当前保持 fail-loud。原生 OOM/真实 device-lost 注入不以非法输入测试冒充。
```

```text
R11.3 | 首轮记录，已进入 2bd9c570 | 多目标呈现与失败回收
实现：显式 Abort 与 Submit 前拒绝共用 Vulkan Device 私有 acquired-image 回收协议；保留原始错误及逐 target 清理失败。已知 device lost 时直接终止，不再提交 abort work；native 资源留到失效 teardown，不造 completed token。该失效分支经代码核对，真实注入仍缺，健康回收另有 GPU 回归。acquire facts、单 submit、多 present、GPU/WSI 双完成、generation retirement、两阶段 close、M2c Abandon 均保留。
回归：新增零 extent follower 不阻塞 primary/恢复、非 executable submit 拒绝后下一批可提交。复跑两后端 1/4 target、12 次 resize、20 次 visible follower create/present/retire、透明叠加/移动/清除。
测试修正：桌面像素夹具原先只提交固定帧数后睡眠，且两个 topmost 窗口无 owner 关系；现场 native z-order 证明失败时 primary 覆盖 follower。夹具按实际 frame loop 处理事件、限时提交并检查合成像素，并显式建立 follower→primary owner；保留精确颜色/混合/残影断言，未改产品窗口策略。
认证边界：真实 DeviceLost 注入仍为 B6；本轮没有用 CPU 分类、Mock lost 或健康 teardown 将其签字。未运行 Linux/ASan，未声称独立审查或用户人工视觉验收；未推进 R12。
```

**R11 首轮验证（2026-09-16，`2bd9c570`，不作为以下审查修正的验证）：**
- MSVC canonical / GPU 具名目标编译通过；最终 `duct_editor` 已重链。runtime DLL 扫描仍提示
  `HvsiFileTrust.dll`、`PdmUtilities.dll` 未解析；构建 exit 0，本轮未启动 Editor 作人工验收。
- CPU：RHI/V7 594/594，加 Vulkan 专属 105/105，共 699 个不重复用例。首轮两个 overlay
  shader 用例因旧测试二进制不支持当前 manifest 失败，重建对应目标后通过，未修改 shader 数据。
- 真实 GPU：D3D12 55 个 + Vulkan 30 个具名用例最终全部通过，无 skip。首轮 84/85；
  修正桌面夹具后双后端多目标 16/16；公共化后的 barrier 回归单项通过；桌面像素连续 3 次通过；
  最后增加 known-lost abort guard 后 Vulkan 资源/多目标 21/21 健康回归通过。
  guard 的实际 lost 分支未注入验证，B6 保留。Required validation 与资源终态检查未放宽。
- `check_error_policy`、include boundaries、clang-format 22.1.4（18 个 C++ 文件）、
  `git diff --check` 通过。架构文档仅改正文，没有 front-matter 或架构 target 变化。
- 复核入口：`build/verification/r11/verification_results.txt` 汇总具名命令与日志；
  `test-cpu-final/`、`test-vulkan-unit/`、`test-gpu-final/`、`test-presentation-owner/`、
  `test-compositor-repeat/`、`test-lost-guard-healthy/` 保留实际输出。
- 摩擦/缺口：B6 真实设备失效注入未闭合；Vulkan buffer/AS/scratch state barrier 继续显式不支持。
  本包收敛可共享的校验/回收协议，保留真正不同的 native 所有权、copy 和完成证明语义。

**R11 审查修正（2026-09-16，基点 `2bd9c570`，未提交）：**

- R11-01：删除单次 Vulkan texture upload 新增的 tight-only 限制。此前单次入口本就允许
  合法填充，`gpu_runtime::UploadTexture2D` 会按设备对齐产生这类输入；不能通过清零跨度或
  文档改写收窄合同。仍使用 batch preflight，新增单次 API 的填充上传、紧密读回逐字节验证。
  该回归另发现公共 API 允许的 Transfer-only 纹理被无条件创建 view、上传后被切到 ShaderRead。
  已在 committed / placed 的共同 view 创建逻辑跳过无 view 用途，上传统一准备符合 usage 的
  最终布局；同一像素用例覆盖 Transfer-only 和 Sampled 两种用途，不放宽 validation。
- R11-02：`SubmitAndPresent` 在 submit 前复制 pending presentation layouts，成功提交后再
  commit；`FinishSubmittedFrame` 销毁 command list 不再使布局数据悬空。不提前发布布局。
- R11-03：Vulkan acquire/present/submit 软件跟踪失败和 D3D12 submitted tracking / fence
  signal 失败均在后端通知前排空 GPU。共享 `NotifyAfterGpuDrain` 建立“完成或已确认 native
  loss → 标志与通知 → 上层释放”的次序；native loss 仍直接通知。D3D12 排空重新 signal/wait，
  Vulkan 调 `vkDeviceWaitIdle`，不依赖损坏的 tracking records。排空本身失败且没有 native
  loss 证明时 Fatal，避免继续清理仍被 GPU 使用的对象；不做设备恢复或每帧 WaitIdle。
- Vulkan barrier 按本批 delta 准备，先查 delta 再查历史；录制前以几何增长预留追加容量，
  录制后追加，不反复复制整帧历史。原子性和 native barrier 顺序保留。
- Application 的三行等待政策直接放回 Shutdown，不再暴露公共 helper。移除只镜像该布尔
  分支的三个测试，以共享终止边界的顺序/失败回归和真实双后端提交后排空回归验证实际保证；
  现有 render-path teardown 回归保留。
- 验证证据（均为本次执行，日志目录 `build/verification/r11-review/`）：
  - MSVC 双后端具名测试目标、canonical `duct_editor` 和 Application 测试构建通过。
    Editor 的 runtime DLL 扫描仍有既有 `HvsiFileTrust.dll` / `PdmUtilities.dll` 警告，构建 exit 0。
  - CPU：终止通知 / D3D12 分类 22/22，Application render-path lifecycle 51/51，共 73 个。
  - GPU：D3D12 21 + Vulkan 27，共 48 个具名回归最终通过，无 skip。最终组首跑 47/48，
    唯一失败为新夹具未给 D3D12 清屏 attachment 提供 optimized clear metadata；补齐后
    双后端排空用例 2/2 重跑通过。该 metadata 只进入测试，没有放宽 Required validation。
    更早的填充用例捕获 Transfer-only native 用途缺陷，修复后填充与原有四种像素读回均通过。
  - 引擎级定向 ASan 对照：只恢复借用引用时，真实 `SubmitAndPresent` 在
    `CommitActiveLayouts` 前构造 span 触发 `heap-use-after-free`；日志同时指出
    `FinishSubmittedFrame` 的 owner 释放栈。恢复值副本后，单/四目标提交、拒绝后恢复、
    软件终止排空、填充读回和 barrier delta 共 6/6 通过。不是独立模型或全引擎 ASan 认证。
    复用已有 ASan 树，结束后将 `DUCT_ENABLE_GPU_TESTS` 恢复为开工时的 OFF。
  - `check_error_policy`、include boundaries、clang-format 22.1.4（23 个 C++ 文件）、
    `git diff --check` 通过。最后格式调整仅改变空白，已核对非空白内容不变。
  - `verification_results.txt` 保存具名命令与日志索引；`asan-reference-test/` 是预期失败
    的真实反例，`asan-value-test/` 是修复后的通过证据。ASan 首次直接 CTest 缺 runtime DLL，
    改经 `with_msvc_env.ps1` 后完成执行，不将启动失败算作 UAF 证据。
- 摩擦/缺口：软件失败在共享生产通知边界注入；未强制移除真实设备，B6 原生失效认证仍未完成。
  Linux 和人工 UI 验收未运行。本轮为执行者自查；不声称独立审查或用户已验收。

```text
R12 | 已提交 `f943ccbc`、已验收（2026-09-16 用户对照 diff；未复跑测试） | 平台/窗口/输入/原生对话框（合同裁定 2026-09-16，基点 `692ddb55`）
R12.1：确认并修复 aux resize 单位缺陷——`Renderer_SetWindowSize` 现按 `逻辑×FramebufferScale` 换算为像素再 `NotifyPresentationTargetExtentChanged`（初创建路径本就取 framebuffer，两条路径一致；新增 320×160×scale(1.5,2.0)→480×320 回归）；ticket 双暂存经核实为同一时刻单 owner（ImGui 先 Renderer_DestroyWindow 后 Platform_DestroyWindow），保留并把移交改为显式 move+理由注释；veto/发起/等待写入 `editor-window-hosts.md` §8；未加 `PlatformWindowCreate` 注入接缝；未触碰 R11 lost/WaitIdle 语义。
R12.2：point-in-rect 收敛为 `dgui::ContainsPoint` 半开原语（含有限性），tab-strip drop 归一化补 max 边界用例锁定（C22）；capture 单写（Tick/NewFrame 后，事件期只读，合同注释+测试）；`QueryInputState` 每帧一次（host N+1 与 asset browser 三处，剩余控件级登记 C21）；navigation 按钮单一声明（`editor_builtin_actions.h`）router 消费；`ImGuiPlatformInput::Shutdown` 显式回收文本输入；router 对 `WindowMinimized` reset。白名单保留 4 类 capture/两阶段/wantCapture 策略差异/chrome 事件期几何。不新增 input bus。
R12.3：`PublishCompletion` 首次生效（callback 不再覆写、seam 二次拒绝一致）；`LaunchDialog` 提取文件/文件夹公共启动路径（109→75 行；folder `MANY=false` 与 SDL 默认等价）；回调 shared_ptr-only bounded-lifetime 与多请求准入写入 `01-platform.md`；新增/强化用例：双完成不覆写、完成后重复 Poll 幂等、跨线程完成可见、Operation 先销毁后完成仍安全。
验证：定向构建通过；ctest 305/305（imgui viewport 33、dgui 132、router 17、closure 5、workspace composition 13、imgui platform input 17、native dialog 20、product ui host 17、input 系列 51 等）；审查修正批 181/181；clang-format/`git diff --check`/`check_error_policy` 通过。独立审查无 P1/P2（P3 收口：asset browser 收敛、tab-strip max 边界锁定、capture 测试改名增强、错误帧注释）。
缺口：真实 DPI 跨屏、真实拖出/跨窗释放、IME、真实对话框成功/取消/关窗 pending、OS 退出与 aux 原生创建失败注入均属真机/人工门（B7）；控件级残余见 C21；未跑 GPU 树/人工视觉。
```

```text
R13 | 已提交 `d964f188`、已验收（2026-09-16 用户对照合同与 diff 并要求收口 commit 阶段摩擦；独立复跑 55/55） | Networking/Replication（合同裁定 2026-09-16，基点 `05010e4a`）
R13.1：`CaptureSystem`/`ApplySystem` 各自收敛为私有 `CaptureOnce`/`ApplyOnce` + void override 一次赋值（原为每失败分支复制同一出口，非重复存储）；保留入口清零终态、空包=成功、schema 先于 ECS/transport、每 step 一包、sync point、`mainThreadOnly` 仅声明；Error 字段逐字不变。补回归：失败→空包成功清错、队列满 Send 失败、32 实体编码超包、schema/缺 step 根因断言。
R13.2：`ApplySnapshot` 两阶段原子（阶段一全量 resolve/decode 暂存，阶段二**先全部写值再统一 `MarkTransformDirty`**，缓存 view 不跨 World 结构变异；staging 复用 `scene::ValidateTransformDirtyTarget` 校验 dirty 前置，使 commit 对 Transform pilot 不可失败；失败零写入，旧单组件语义与错误码/文案逐字保留；`apply.h` 与模块文档统一为 packet-level 原子表述）；四类校验下沉 `replication_wire`（count≤u32、count≤remaining 带最小线宽、包上限、trailing）；`ReadBlob` 事务回退、双键 IdMap、Transform-only pilot、wire/disk 分离、无 tick/序号门禁保留；IdMap 生命周期注释。新增测试：announce 重复/空/截断/超包 7、capture_apply 原子与错误 5（含裸 World 缺 dirty target 在 staging 失败）、snapshot 46B 字节 golden、wireSize 一致性、IdMap Clear 复用。
验证：定向构建 26 步一次通过；9 目标 65/65（system 12、e2e 2、announce 12、capture_apply 7、snapshot 7、codec 4、id_map 3、wire 4、packet_codec 14）；用户独立复跑 9 目标增量构建 + `-R duct_test_replication` 55/55（以其为准）。审查收口两批：capture_apply 7/7、announce 12/12（packet-level 措辞、失败路径 dirty 断言、超包 message）；commit 阶段修正批 capture_apply 8/8、e2e 2/2、announce 12/12。clang-format/diff check/error policy 通过。独立审查无 P1/P2。
缺口：commit 阶段半提交边界：Transform pilot 经 staging 前置校验后不可失败，剩余理论边界为非 Transform 可失败 setter（C23，文档限定 packet-level）；decode 错误 origin 随 helper 移至 `replication_wire`（诊断位置，code/message 不变）；多故障包 first-error 优先级因两阶段而后置 resolve（理论边界，记录）；archive batch-D 未回写（归档只读，live 合同已改）；原子用例清 dirty 基线各自重复 4 行（测试 helper 后续归并）。
```

```text
R14 | 已提交 `41437372`、已验收（2026-09-17 用户对照合同与 diff；独立复跑 64/64 + swizzle/DXIL 4/4，未复跑全量） | Runtime/labs/资源/生成器/交付入口（合同裁定 2026-09-16，基点 `edcdc954`）
R14.1：删除两个已过 admission、无当前 gate/消费者的 probe（startup_handoff、multi_window_presentation），基线文档留档并加历史标注；其中 `assets/startup_background.jpg` 经核实为启动图原始源 `download1.jpg`（SHA `ecc6826a…`），归位到 `resources/source/design/startup/download1.jpg`（资源恢复、非改图；提交说明已写明）；保留 multi_window_lab（H2 活跃人工认证）与 geometry_lab（用户原型，登记入 labs/README）、native_chrome_lab/rendering_lab（用途与验证日期如实标注）；labs/README 与根 README/CODEBASE_REALITY 清单同步；imgui_backend.h 的 Required 注释修正。labs 默认 OFF 与 include 边界保持。`imgui.ini` 已 untrack（`.gitignore` 生效）。
R14.2：scene_preview 三件套补 provenance sidecar（历史 fixture、无生成工具、格式版本、消费者，SHA 实测）；shaders/README 修正 CI 实况（`-LE tools`；Linux job 才设 REQUIRE flag）与 dxc 版本不一致说明；swizzle 增 `--check` + python 测试（输出锚定脚本目录，committed 内容不变）；`.gitignore` 加 `imgui.ini` 并在提交时 untrack；D3D12 fixture `.sha256` 工具测试；editor_box 无重生比对与 glslang 未钉版登记为来源缺口。
R14.3：shader_dir 基准统一（未设置→编译期根；显式→相对 config 文件），删除字面量特例；config/template/lab configs 同步；README 运行模式（仅 scene）、canonical 路径与 `--project` 需 root 写明；12-application/15-build-system/editor-app/handoff 文档漂移修正；孤儿 `DuctConfig.cmake.in` 删除（install 缺口登记）；未用 preset 与 `build/debug` 旧树登记 C27。
验证：主树构建 29/29；CTest 41/41（含 shader_dir 两分支与 literal 用例，资源根目标 18/18）；labs 临时树 configure + dry-run 确认 3 target 在图（375 步，按合同只 configure，临时树已删）；tools pytest 240/240；include checker 修 gate 后 0 违规；clang-format/diff check/error policy 通过。独立审查无 P1（P2 两项由本记录/提交动作收口；P3 已修：迁移说明、literal 用例、probe 基线标注、CI 陈述范围、静态库计数）。
缺口：旧项目显式 `shader_dir="shaders"` 语义变化已文档化（无迁移脚本）；build/debug 旧树与未用 preset 待 R16（C27）；两 checker 严格度不一致（C28）；labs 当前 head 未实际编译（只有 configure 证据）。
```

```text
R16 | 已提交 `e0302d3c`、已验收（2026-09-17 用户对照合同；独立复跑 math 39/39 与两 bundle 212/212，未复跑全量） | 测试/构建/工具/CI 维护性（合同裁定 2026-09-17，基点 `d3e0792b`；P3 批 CMake 去重与文档登记随后提交）
R16.1：math 39 单例 exe→`duct_test_math`（suite/case 全保留，前缀变更已同步 `local-windows-setup.md`、`15-build-system.md`、`test_profile_build.py`）；editor_app 18 目标→`duct_test_editor_workspace`(161) 与 `duct_test_editor_app_services`(51)；env 变异、VFS、Win32、并发/死亡类保持独立；`duct_add_gtest` 显式 `DISCOVERY_TIMEOUT 30`（C7 关闭）。
R16.2：修 R09–R14 新增 15 条 OVR-006 违规与 1 条恒真容差；`TestFontResolver` 19 份同源副本等收敛为 `tests/shared/font_resolver_test_support.h`（27 消费文件）；文案/DebugDump golden/callOrder 按保留面不动；"改坏→失败→恢复"演练（resource 15/40 失败→恢复 40/40）。
R16.3：CI 8 处 ctest 加 `--no-tests=error`；classify 改显式 `--full`（去掉伪 diff，输出 `mode=full`）；include/error/clang-format/audit/archmap 加固（root 缺失/解析失败/0 扫描默认非零，`--allow-empty` 显式逃生，audit 报告 skipped 原因）；C25 落地（labs 正反 fixture + `labs-target-consumer-not-allowed` 规则与测试）；C26 裁定本地/WSL 门（C5/C7/C24/C25/C26 关闭）；C5 删除 `tools/migrate_result.py` 与 46 例测试。
R16.4：删空目录 editor_layout/editor_registry 与两行 subdirectory；删未用 preset `development`/`ci`；删 `DUCT_EDITOR`/`DUCT_RUNTIME`；测试重复编译定义 39 处收敛到 `duct_test_shared` INTERFACE；兼容 CTest 名与开发聚合别名登记入 `28-testing.md`；`15-build-system.md` 过期 source 列表改按 target/变量描述。
验证：全量 CTest（no-benchmark，`-j 4`）4284/4285，唯一失败 `duct_py_tools_tests`（C8 环境 ACL）；关键目标 356/356、math 39/39；python 263 通过；include/error/audit/archmap 干净；演练与恢复通过；构建收尾 dry-run 3 行。用户独立复跑：math 39/39、两 bundle 212/212。P3 批：28 处冗余 `duct_test_shared` LIBS 清零（文本等价检查通过）、`mcp_bocha_search.py` 登记入 `29-tools-cli.md`、CMake ≥4.2 测试路径说明入 `15-build-system.md`。
缺口：before-JSON 快照因验证批取消未捕获，case 集合以 math/editor_app 文本映射与定向运行对照（如实记录）；R16.1 四类成本仅测到单源重建（约 34s），公共头扇出与发现开销未单独量化（全量 180s 含 discovery）；C27 旧 preset/`build/debug` 未动；C28 保留；hosted CI 执行证据不可得（B8）。
```

```text
R15.2 | 已实现、待提交与用户验收 | 内存观测接线与首轮测量（合同裁定 2026-09-17，基点 `17354660`）
实现：`memory_sampling` 有界设施（环境变量 `DUCT_MEMORY_SAMPLING` 开关、600 环形、2×8MiB 轮转、摘要与丢样计数、unavailable 不产假零）归 `engine/application`；GPU ledger 1 Hz 采样点位于帧收尾之后（本轮修正，C32）；编辑器 1 Hz 提交 commandStack/registry/residency/deviceLost；只读 getter（CommandStack 4 项、Registry 引用汇总、residency 13 字段入 `GetFrameDiagnostics`）；`tools/memory/sample_process_memory.ps1`（JSONL、上限轮转、失败显式状态）。
测量（2026-09-17，工作区 35 分钟）：editor 2079 + app 2080 样本，flushed 4159 / dropped 0；进程 2027 样本 1 缺样。结果：private/working 全程平台（末 10 分钟 private 斜率 0.006 MB/min）；命令栈 0→60→undo 60、redo 峰值 6；registry 4/4 稳定；residency 21.3 MB 第 3 分钟起平台；staging/upload/readback 0；pressure 0。**无增长信号**（工作区稳态）。
缺口：采样关对照未跑；`allocator` 全程 unavailable（产品无实例，符合裁定）；轮转中段可见性未复核（C33）；`retiring` 基线待新采样口径复核归零（C32）；C31 迁移提示待做。
```

```text
R15.3 | 已实现、待提交与用户验收 | 尾巴收口、读数补齐与 M6 接线（合同裁定 2026-09-17，基点 `148f67e9`）
实现：C31 显式 `shader_dir` 在 resolve 门检查 manifest 存在并附迁移提示（`12-application.md` 同步）；`FrameLifecycle::Diagnostics` 有界（64 上限、拒绝新增+丢弃计数、O(1) getter）；`JobSystem` slot/free/failed O(1) 计数（失败槽计数与写入点收敛）；采样新增 diagnostics/jobs 字段并接入编辑器 owner；C33 存活期读盘断言；WSL sanitizer headless（`SDL_VIDEODRIVER=dummy` 仅 sanitizer）+ 7 阶段继续/汇总（configure/build 失败后依赖阶段 SKIP）。
判据改述：C32 = 持续出帧有界基线 `framesInFlight`、峰值 ≤8、不累积；帧停/关闭归零（MockDevice 已锁）；C31/C32/C33 关闭，新增 C34/C35。
验证：构建 97 步目标批 + 124 步全仓补齐（30:31）全绿；ctest 148/148（C31、诊断有界、失败槽、采样 5 字段、C33 均实际运行）；WSL 脚本测试 9 passed；checker/格式/diff check 全绿；`memory-checks.md` 建立（命令+首轮基线+判读规则）。WSL LSan 门（2026-09-18）7 阶段全绿；期间修掉：Jobs 失败槽计数漏减（`TakeCompletedSlotUnlocked` 绕过计数）、clang 枚举条件/缺省初始化 3 处、pytest basetemp 移入 `build/`（C8 解决）、headless 排除 4 个窗口类 unit 目标（C37）。
对照（2026-09-18，on/off 同场景）：稳态核占用 1.017 vs 1.001（+~1.6% 单核），启动段 0.860 vs 0.873（噪声内），private 轨迹一致（266–269 MB 平台），末 2 分钟斜率 ±0.006 MB/min；观测开销受控。
缺口：窗口 tombstone/transient pool/allocator 维持 unavailable；C36/C37 已登记。
用户决定（2026-09-18）：Undo 加步数上限（默认 256，0=无限）；资源淘汰按 D3D12 Residency 库模式单开 R15.4；日志维持现状。调研来源见 `docs/reference/memory/industry-practices.md`。
```

```text
R15.4a | 已提交 `d73fe125`/`c37698b5`、有条件通过（R15 通过 2026-09-18；P2/P3 收口于 `20958476`/`607177a1`） | 撤销上限 + 有界淘汰策略（基点 `44002d3e`）
实现：`CommandStack` 默认 256 步上限（0=无限、可设置、丢最旧并释放载荷、保存点失效、merge/redo 语义保持）；`render_residency::Manager` 新增 `ApplyMemoryPressure(snapshot, frameIndex)`：last-use stamp、Warning 才淘汰/Normal 滞回、最短年龄 300 帧、硬 pin（fallback/explicit texture、inert environment、共享 brdfLut）、Material→Texture 级联、批量 ≤1（Warning）/≤4（Critical/OutOfBudget）、帧边界走既有 completed-token 销毁、device lost 跳过；`Metrics` 增 `evictionsPerformed/evictedBytes`。
验证：构建 153 步目标批 + 全仓补齐 278 步（42:02）全绿；`duct_test_editor_command_stack` 21/21（257 丢 1、载荷释放、0=无限、保存点/手势）、`duct_test_render_residency_unit` 35/35（8 个淘汰用例：LRU/pin/级联/批量/滞回/重取/lost）、`duct_test_forward_pipeline` 34/34；格式/diff/error policy 全绿；`03g/03l/03a` 表述同步。
缺口：生产预算接线与 `TransientBudgetInput` 真值属 **R15.4b**（当前 `budgetProvider` 生产未设、`pressureLevel` 恒 Normal；**淘汰计数已进诊断观测子集，仍未进采样**）；**P2 已修正（R15.4b 第一步）**：`PipelineInstance::BeginFrame` 每帧调用 `CaptureMemoryBudgetSnapshot()`+`ApplyMemoryPressure`（含 Normal，`residencyFrameIndex_` 单调推进 lastUseFrame 时钟），产品路径不再依赖测试注入；`CapturePressureSignal` 仍只报告候选（合理）；03b 的 L2 边界句按 L2 口径保留。
用户验收（2026-09-18）：**有条件通过**——观测与撤销上限验收；淘汰策略按“库+测试、产品未接线”验收，不得签署为“产品已经在淘汰”。独立复跑 153 CTest + 10 pytest 通过；WSL LSan/全量/GPU/人工门本轮未跑。
P2 修正验证：`duct_test_forward_pipeline`+`duct_test_render_residency_unit` 69/69；`duct_editor` 重链通过。
P3 收口（2026-09-18）：施工表口径已改；`03a-rendering-rhi.md` 补齐“每帧（含 Normal）调用、预算仍恒 Normal”；新增 `BeginFrameAdvancesResidencyFrameClock`（`Metrics.appliedFrameIndex` 经既有诊断链）；**R15.4 触发句已改“每帧 BeginFrame、1 Hz 只观测不驱动淘汰”**；诊断链补 `evictionsPerformed/evictedBytes`（观测子集口径，完整字段以 `Metrics` 为准），打钟测试改锁 `evictionsPerformed==0`；`duct_test_forward_pipeline`+`duct_test_render_runtime` 82/82；计数进采样与环形同步 flush（C38）留 R15.4b。
```

```text
R17.1 | 已实现、待提交与用户验收 | 文档唯一入口与历史归档（2026-09-18）
实现：README 修正（v6/入口 3+1/补 tools 与三条入口指针）；IMPLEMENTATION_STATUS 的 Frame Graph/Vulkan 行按源码改真；`docs/architecture/AGENTS.md` 计数 58→72 并重建目录图；CODEBASE_REALITY 口径改 LF/`wc -l` 并同批重枚举（engine 179,835 LOC/926 文件，首方合计 399,191/1,642；入口 3+1+lab），E6 验收段归档 `docs/archive/editor-e6/`；memory-observation 与 batch-PM 状态头改真；修死链（06a SVG、24-camera、ui-language-contract、control-inventory、probe baseline 命令历史化、project_manifest_writer 假引用）；00-overview/runbook 历史叙事标注归档；29-tools-cli 补 5 类工具登记。
验证：17 个 md、380 条相对链接可解析；重枚举与磁盘一致（±1 换行计法）；未构建（纯文档）。
```

```text
R17.2 | 已实现、待提交与用户验收 | 死聚合头与后端私有头命名（2026-09-18）
实现：删除 5 个零消费者聚合头（`time.h`/`networking.h`/`editor_tools.h`/`editor_widgets.h`/`replication.h`，含 CMake 列表；`replication.cpp`/`editor_widgets.cpp` 换具体头）；4 个后端私有头加 `_internal`（`d3d12_presentation_owner`/`d3d12_device_resource_util`/`vk_presentation_owner`/`vk_debug`）；C34 收敛：`kPackageManifestName` 由 `shader_library.h` 单一导出，application/测试改用；`math.h`/`swizzle.h` 保留并注明测试聚合。
验证：核心库+7 测试目标+editor 构建通过（含全仓补齐 296 步，中途一次静默中止续跑 71/71）；ctest 149/149；include/error/format/diff 门禁全绿；include checker 1644 文件 0 违规。
缺口：`editor_widgets.cpp`/`replication.cpp` 空 TU 保留（编译公共头自包含检查）待裁定是否后续删除；全仓补齐出现一次无输出的静默中止（续跑即过），登记为环境观察项。
```

```text
R15.4b（2026-09-18 历史落点） | 已提交 `5f634e73`/`f2370a68` | 公共预算查询 + provider 接线 + 采样计数；现行接口、策略与验证见下方 R15.4
实现：`rhi::Device::CaptureMemoryBudget()` 公共只读查询（`GpuMemoryBudgetSnapshot`，`FinalizeBudgetSnapshot` 语义；能力缺失走显式 unsupported 诊断、pressure 保持 Normal、不造 0）；D3D12 用 D3D12MA `GetBudget`（local/nonLocal）、Vulkan 用 VMA `vmaGetHeapBudgets`（缺 `VK_EXT_memory_budget` = unsupported 诊断），两套私有 snapshot 不合并，`gpu_runtime` 不 include 后端；Application 创建 GpuRuntime 时设 `budgetProvider = [device]{ device->CaptureMemoryBudget(); }`（owner 线程、生命周期先于 runtime 销毁；不改 BeginFrame 频率）；采样在 `ResidencyReadings`/`VisitReadings`/editor fill 接入 `evictionsPerformed/evictedBytes`（诊断此前已接）。
验证：4b 目标批 151 步构建通过；ctest 177/177（rhi_backing、d3d12/vulkan allocator、memory_sampling、editor_app_services、forward_pipeline、residency）。
缺口：**GPU 淘汰门并入 B9**（直建 runtime 注入 Warning ≥301 帧断言 `evictionsPerformed>0`+resident 下降+pin 保持）；C38 单独评估，不与首次真淘汰同提交。
B9 用例已写（2026-09-18）：`test_forward_transparency.cpp` 的 `WarningPressureEvictsAgedResidencyAndKeepsPins` / `NormalPressureKeepsAgedResidencyResident`（Vulkan+D3D12 双目标，299/319 帧覆盖年龄门，assert pin 与 `appliedFrameIndex`），待 GPU 树重建后真机跑；真机 lost 仍 B6。
B9 真机结果（2026-09-19）：GPU 树 557 步 5:39 重建；三目标真机 15/15（含上述淘汰用例与 B5 套件）；每日树全量 CTest 4328/4328；WSL LSan 7/7 全绿（期间 ASan 抓到 `HistoryLimitReleasesDroppedCommandPayloads` 的计数引用 `stack-use-after-scope` 并修复，属测试自身生命周期 bug）。B7 人工项待用户。
```

```text
R17.3 覆盖闭合（2026-09-18，负责判断者）：首方树逐顶层目录已映射到 R00–R17 领域；engine/tests/editor-app/runtime-app/tools/cmake/shaders/resources/config/.github/docs 各域均为“已整理并验证（自动）或有理由保留”；保留项：labs（可删除叶子+用户原型）、`duct_replication`（R13 pilot）、`extern/imguizmo`（vendored，经 `duct_dgui` 编入）、`math.h`/`swizzle.h`（测试聚合）、根/agent 配置与品牌源（R00.4/README+图标生成器消费）。未完成/阻塞：C1（UI checker 41 条命中）；A1–A5 人工门；B6/B7/B8/B9。复发检查：无新的错误吞掉/代际命名/重复常量散布；遗留 `TempDir`×3、`RecordingCommandList`×2（C29）与 `ContainsPointer`（C21）为已登记白名单。维护阅读 §5.6 试跑：启动/构建/功能入口/测试方法可达，R17.1 已修 README 指针与架构目录图；剩余摩擦为“按场景的测试索引”缺失（靠 `ctest --preset` + `-N` 定位，记录）。本批为文档与卫生清理，不签功能行为变化；GPU 真机输出、R12 真机人工门、R15.4b 淘汰用例统一在 B9 收尾跑。R17.2 附带裁定：`editor_widgets.cpp`/`replication.cpp` 空 TU 保留并加“编译公共头自包含”注释（editor_tools 无对等 TU，不新增）。
```

```text
A6 改名交互 | 已提交 `72cb7a45`、待用户人工复验 | 文件夹与资产统一内联改名（2026-09-19）
实现：surface 模型 `editingItemId/Name/Focus`、intent `BeginRename/SetRenameDraft/CommitRename/CancelRename`、capability `beginRename/completeRename`；内容区网格卡片、网格子行、列表行与侧栏树共用 `DrawRenameField`（同一编辑只有一处原生输入框，其他呈现镜像 draft，不改延迟）。product 拆为 `editor_asset_browser_name_edit.*`（CreatedFolder/Folder/Asset 三态，begin/commit/poll 唯一 owner；文件夹走 `RenameFolder`，资产复用 `ProjectAssets::Move` 且提交自动保留原扩展名，提交后按 receipt/catalog 轮询收会话，导航离开取消未提交的资产编辑）与 `editor_asset_browser_path_form.*`（路径表单只保留 Move/Trash/Restore，Rename 分支与预填删除）；子资产（材质/贴图子行）拒绝独立改名，避免误改父源文件。F2 改为选择敏感 `duct.action.edit.rename`（label "Rename"，文件夹或资产按选中项分派），`duct.action.folder.rename` 移除。
验证：目标批 15/15 构建；定向 ctest 281/281；全量 CTest（no-benchmark，`-j 4`）4333/4333；clang-format 22.1.4 全绿（唯一命中为基线既有 `tools/asset_importer/project_asset_import.cpp`，登记 C40）。未跑 GPU 树（不触渲染）。
缺口：人工复验未做（A6）；用户所说"还有一个地方"入口待点名后逐入口复核。
复核修正（`646a84dc`，2026-09-19）：删除路径表单残留的 "Name" 死文案与 `AssetBrowserCompositionAction.action` 的 Rename 默认值；资产改名键入与原名同后缀（不分大小写）时不再生成双扩展名，并加回归（第三次改名为 `rig.ductscene`，断言无 `rig.ductscene.ductscene`）；`ActionHandler::Folder` → `Panel`（现在同时服务资产 F2，名字不再滞后）。复核确认无 P1/P2；F2 按 selection 模型（只导航时改当前文件夹）保留现行为交人工手感；QueuePaneAction 入口无直测记 C41（ProductSurface 无夹具，不为此单建）。复核后全量 CTest（no-benchmark，`-j 4`）4333/4333、clang-format 全绿（除 C40 基线文件）。
人工测试反馈修正（`93fb6aee`，2026-09-20）：图一"只能在左侧改名"根因=原生输入框被先画的侧栏抢占；新增 `RenamePresentation`（Sources/Content）随 BeginRename 传递，模型 `RenameEditorStartsHere` 规定编辑器跟随触发呈现，另一呈现只镜像，触发呈现本帧不可见时另一侧兜底（避免草稿无人可输入）。验证：定向 281/281+282/282，全量 4333/4334（唯一失败为无关的 Jobs 关闭偶发用例，单跑 5/5 通过）。
左栏层级树（`de67d045`，2026-09-20，用户选择"完整层级树"）：模型新增 `treeAssets`（全内容资产，带 `parentFolderId`；资产排除 Trash 行），投影 `AssetBrowserProjector` 新增 tree 存储；surface `BuildSourceTreeRows` 按 文件夹→其资产→展开资产的子资产 生成混合行（空闲时展开文件夹下列父资产，搜索/过滤时在展开文件夹下摊平命中资产含子资产）；树资产行可选中、可展开子资产、右键/F2 改名（树菜单 presentation=Sources）；dispatcher 的 select/expand/reimport 用 `HasAsset`（`assets` ∪ `treeAssets`，Trash 内容行可选）；`SelectAssetIntent` 在选择落在当前文件夹子树外时揭示父文件夹（与 Reconcile 活资产分支同一 descendant 规则，不调用会清选择的 `Navigate`）。内容区候选范围不变（仍当前文件夹）。新增模型/投影/表面回归。全量 CTest 4333 全绿（14:46 运行，无失败）。
树查询与改名落点修复（2026-09-20）：`HasAsset` 并集；Trash 选择 + 跨文件夹树选择后 `Project` 可通过；内容区资产 `DrawRenameField` 走 `RenameEditorStartsHere`；F2 资产在内容区可见时 Content、否则 Sources。自动化验证见本批交付。人工 A6 仍待用户（含 Trash 点选、搜索后点树命中资产）。
一份身份（2026-09-20）：删除 `treeAssets` 双份拷贝，catalog 只投影进 `Model.assets`；内容区 `ProjectAssets` 与源树 `ProjectSourceTreeAssets` 都是查询。Select/Reconcile 共用 `AssetFolderNeedsReveal`；对账不走 `RevealFolder`，仅在 `currentFolderId` 变化时清 `contentScroll`。菜单呈现进 `UiState.contextMenu`。`beginRename` 按选中可改名资产，否则当前 content 夹。删除未实现的 `createMaterial`/`createPrefab` 与 `Action::NewMaterial`/`NewPrefab`。F2 呈现由 `RenamePresentationForAsset/Folder` 锁在 model 测试（不建 ProductSurface 夹具）。验证见本批交付。人工 A1/A6 仍待用户。
```

<a id="r15-4"></a>
### R15.4 — 资源淘汰：预算驱动的 LRU 与 pinning【有界裁定】

范围：residency/placed backing 的淘汰决策（预算、last-use、pin、churn 防护），淘汰执行走既有 retirement；不逐帧卸载，不改加载归属与产品交互。

调研（2026-09-18）：D3D12 Residency 库、UE 纹理流、Unity Addressables 的共同模式=预算驱动 + 最近使用顺序 + 使用中固定（pin）+ 安全点淘汰，并避免卸载/重载 churn；来源见 `docs/reference/memory/industry-practices.md`。

**R15.4 施工裁定（2026-09-18，负责判断者）：**
- **拆分**：**R15.4a** 淘汰策略/执行/pin/churn/计数（预算可注入、单测可证，不新增 RHI API）；**R15.4b** 生产预算接线（D3D12/Vulkan 预算查询 + application provider + GPU 门用例）。避免先留下无生产消费者的策略代码。
- **所有者**：策略归 `render_residency::Manager`（记录持有者），沿用 `03g-gpu-memory.md` 的“L2 发信号、上层选资产”，不新建 app 级 policy owner；新增 owner 线程、帧边界调用的 `ApplyMemoryPressure(snapshot, frameIndex)`。
- **当前触发**：产品和直接驱动入口共用 Runtime 的 1 Hz OS 预算刷新；每帧 `BeginFrame` 读取有效 local pressure，Normal 仍推进 last-use 时钟。Editor 内存采样不驱动淘汰。
- **资格与 pin**：命中 `GetOrUpload*`/`CreateExplicit*` 时 stamp `lastUseFrame`（touch-on-request，零调用方改动）；硬 pin：fallback 纹理、inert environment、共享 brdfLut；**Material 先于其 texture 淘汰，texture 仅当无 material 引用**；不淘汰本帧被请求者。
- **当前执行**：压力 tick 使用同一已提交 Graphics 前沿非阻塞排队；录制中的材质版本仍 pin，无合法前沿不改候选。Warning 每 tick 至多 1 项，Critical/OutOfBudget 至多 4 项；GPU 实际退休后才回收。
- **churn 防护**：最短年龄（300 帧）、压力滞回（≥Warning 才淘汰，≤Normal 停）、批量上限；`evictionsPerformed`/`evictedBytes` 进 metrics 与采样字段。
- **当前范围**：R15.4b 按实际 local 余量准入 transient 净增长，跨帧槽扣同一 revision 的新 backing，安全释放后只归还原 revision 的扣账。Critical 仅裁当前退休槽的闲置缓存；DeviceLost 沿用 Abandon。
- **验证**：MockDevice + 注入 budget 单测（LRU 顺序、pin、material→texture 级联、淘汰后重取、三档触发、lost）；GPU manifest 淘汰用例列入 R15.4b。

验收：预算变化/trim 触发可解释；使用中资源不被淘汰；淘汰后重取不 churn；不提前释放、不吞错误；device lost 沿用 M2c 合同。

**R15.4b 执行证据**：Vulkan/D3D12 在 RTX 5060 Ti 上以各自 OS 接口为已加载的
Sponza/Bistro 场景返回了非零预算和 usage；两端 Ray-build mesh lease 压力回归通过。
双后端真机的受控 Graphics 前沿在压力调用前后均未退休；三次重新显示与无压力基线
逐字节一致。另有关闭验证层的 20 对稳态/刷新 CPU 采样和净增长准入负例。
本机报告及原始日志位于 `build/verification/r15-4b/REPORT.md`。
验证开关、时序覆盖和未签项分列于报告，不以单测代替真实在途测试。

```text
R00.1 | 已验收 | HEAD 85426b2b / 本文件 §7.1
删除的维护障碍：后续包不再对着过期 HEAD 或空工作树假设开工。
保留合同：他人 dirty 不清空；html 浏览页不升格为合同；专题计划仍是各域唯一细则。
验证：git status / rev-parse / origin 对比；只读相关计划与现行源码抽样；git diff --check。未跑 C++。
阅读：从本表能看到 baseline、dirty、未完义务和下包。
缺口：Asset Browser 计划正文有过时“现在”；C-1/C-2 与 I-1～I-4 是否人工收口，R01 到达时按源码重核。命名 budget 工具仍在树内且 CI 未引用，交给 R00.4。
```

```text
R00.2 | 已验收 | HEAD 9a32ae2c / tools/check_error_policy.py
删除的维护障碍：`1'000` / `0xFFFF'FFFF` 不再把后续代码当字符字面量吃掉；形式正确的 raw string 内嵌引号不再误报 GetError。
保留合同：门禁规则本身未改；失败仍报告发现，不跳过读不懂的输入。扫描不是完整 C++ lexer（UCN、残缺 raw string 回退成普通字符串）。
验证：新回归先失败后通过；`test_check_error_policy.py` + `test_check_naming_budget.py` 39 passed；全仓 `python tools/check_error_policy.py --root .` 修前修后均为 0 条。抽查 codec / resource_binary_io / startup_session / mesh_import 无新增 GetError 命中。未跑 C++。
阅读：`sanitize_cpp()` 对数字分隔符、字符前缀和 raw string 的处理可直接读。
缺口：命名 budget 工具、`.workbuddy` 跟踪文件、`plans/evidence/**` 仍交给 R00.4 / 证据不搬约定。
```

```text
R00.3 | 已验收 | HEAD 9a32ae2c / tools/check_ui_architecture_boundaries.py
删除的维护障碍：布局文件里的域内 `HostId` 不再被当成原生窗口句柄；composition 对 `workspace::Session` / session 头文件的持有能被扫到，旧扁平名 `EditorWorkspaceSession` 仍算违规。
保留合同：未给 workspace 开白名单；未改 `HostId` 产品名；未改 Dock 模型。DGUI/ImGui/`EditorWindowHostId`/`NativeHost*` 泄漏仍失败。
验证：新回归先失败后通过；`test_check_ui_architecture_boundaries.py` 58 passed。真实 layout/dock 相关文件修前 11 条 HostId 误报、修后 0。全仓 checker 仍有 83 条既有其它规则命中，未为绿灯关掉扫描。未跑 C++。
阅读：`WORKSPACE_LAYOUT_BOUNDARY_RULES` 与 `IMMEDIATE_DOCK_VIEW_BOUNDARY_RULES` 可直接读。
缺口：全仓 UI checker 不是 CI 独立步骤（随 `pytest tools/tests`）；那 83 条不属本包。
```

```text
R00.4 | 已验收 | HEAD 9a32ae2c / naming 工具删除与 .workbuddy 退跟踪
删除的维护障碍：已退役的 `check_naming_budget.py` / baseline / allowlist / `check_rename_only_diff.py` 及其测试不再冒充门禁；`.workbuddy/memory/2026-09-10.md` 不再是 git 跟踪的事实入口。
保留合同：命名规则仍有效；未完义务仍在本表；`.codex` skills、`.cursor` 规则、构建设置未动。`plans/evidence/**` 本轮不搬。
验证：活跃消费者核查 CI/CMake/AGENTS/skills 无引用。V0：`test_check_error_policy.py` + `test_check_ui_architecture_boundaries.py` + `test_ci_workflow_contract.py` 84 passed；`git diff --check`。未跑 C++。
阅读：总计划仍是唯一活跃 master；html 浏览页 ignore；废弃命名计划在 archive。
缺口：日志里“CI 正在跑命名棘轮”是过时假事实，未写入正式合同。
```

```text
R01.1 | 已验收 | HEAD ecb9ffca / dispatcher 穷尽性
删除的维护障碍：新增 `asset_browser::Intent` 成员不再在 dispatcher / visual review visitor 里默默 `Ok()`。
保留合同：folder/file 仍显式交还 composition；非法动作仍 `Err`；原生 modal 不进 dispatcher；当时 NewMaterial/NewPrefab 仍无 owner（后续已从 enum 删除）。未改 C-1 产品功能、未搬 rename 流程。
验证：临时 `UnhandledIntentProbe` 使两处 visitor 报 `C2338` `unhandled asset_browser::Intent alternative`（含 `UnhandledIntentProbe` 实例化），不是缺头文件。撤探针后 `duct_editor_app` 构建通过；`duct_test_editor_utility_pane_integration` 91 passed。未跑 GPU。
阅读：visitor 按 variant 声明顺序一条 `if constexpr` 链，末尾 `kUnhandledIntent<T>`。
缺口：当时 `RequestActionIntent` 内 NewMaterial/NewPrefab 仍走 `CompositionOwnerMissing`；同一不可用错误文案仍重复。R01.2 再收 rename 流程。一份身份批次已删除这两个 Action 与 Capabilities 字段。
```

```text
R01.2 | 已验收 | HEAD ecb9ffca / folder_edit rename 归位
删除的维护障碍：开始/提交/失败恢复/catalog 回执不再写在 ProductSurface 的嵌套 if 里；“重命名失败保留输入并恢复编辑”在 `PollFolderEditAfterWrite` / `CommitFolderRename`。
保留合同：composition 仍拥有选择、form、`NotifyModalOpening`、原生窗口；未把 modal 或 `Impl&` 塞进 folder_edit；未改持久字段；create 启动与 trash 确认仍在 Surface（trash 已用既有 `PrepareFolderTrashConfirmation`）。
验证：`duct_editor_app` 构建通过；`duct_test_editor_utility_pane_integration` 97 passed（含非法名保留编辑、awaitingCatalog 拒绝二次提交、epoch 过期不改选择）。未跑 GPU。
阅读：Commit 里 Begin/ApplyDraft/Commit；Draw 里 Poll。失败恢复与过期清会话可在 folder_edit 直读。
缺口：当时 create 启动仍是 Surface 嵌套链；trash 打开 form 仍在 Surface。未把 create/trash/move 压成同一多布尔函数。create 启动后由 R01.2 leftover 收口。R01.3 处理 `"asset:"` 字符串身份。
```

```text
R01.3 | 已验收 | HEAD ecb9ffca / AssetId 业务边界
删除的维护障碍：`Reimport/Move/Trash/Restore/ResolveSource` 不再拼接或比较 `"asset:" + FormatGuid`。UI key 只在 projector 铸造，边界用 `AssetIdFromBrowserKey` 一次解析。
保留合同：文件夹仍是 `content:/` / `trash:/` 路径；未跟踪行仍用 `source:` 展示 locator；源/子资产仍按当前 catalog 回源；拖放继续用 payload 的 `AssetId` + epoch 再验证。未留字符串业务双接口。持久 schema 不变。
验证：`duct_editor_app` 构建通过；`duct_test_editor_utility_pane_integration` 103 passed（含合法 key、目录 key、展示 locator、非法文本、未知 AssetId、子资产回源）。未跑 GPU。
阅读：业务 API 收 `core::AssetId`；composition form 存 AssetId；dispatcher Reimport 先解析再调用。
缺口：UI 选择状态仍是 string key（展示层）。
```

```text
R01.2 leftover | 已验收 | HEAD ecb9ffca / BeginNewFolder
删除的维护障碍：New Folder 启动规则不再写在 ProductSurface 的嵌套 if；busy / 无 catalog / 未知 parent / CreateFolder 失败 / 成功写 edit 都在 `BeginNewFolder`。
保留合同：composition 仍应用导航与展开；soft reject 仍是 Commit `Ok` + feedback；`ContentRelativeFolderPath` 失败仍是硬 `Err`；CreateFolder 失败仍导航/展开但不写 edit；未传 `Impl&`；未把 create/trash 压成同一多布尔函数；trash 打开确认 form 仍在 Surface（C-2）。未改持久字段。
验证：`duct_editor_app` 构建通过；`duct_test_editor_utility_pane_integration` 107 passed（缺 catalog、busy edit、未知 parent、成功创建并要求导航）。未跑 GPU。
阅读：Commit 里 `BeginNewFolder` 后按 `parentId` / `navigateToParent` / `rejection` / `edit` 应用。
缺口：无。trash 打开 form 按 C-2 留在 Surface。
```

```text
R01.4 | 已验收 | HEAD ecb9ffca / SubmitWrite 去重复准入
删除的维护障碍：`SubmitWrite()` 在 `ValidateWriteAdmission()` 成功后不再死查 `!project_ || IsScanning()`；写入拒绝只从准入那一句出来。
保留合同：`CreateFolder`/`RenameFolder`/`TrashFolder`/`PreviewTrashFolder` 的空闲文案仍在各自入口；`ResolveSource` 仍要求快照；dispatcher/Surface 扫盘拒绝仍在；`Poll()` 仍是回执权威；`PollFolderEditAfterWrite` 与 `ApplyAssetOperationReceipt` 仍分开（匹配键分别是快照 epoch 与回执 epoch）；`FormatCatalogRefreshFailed` 继续共用；未做无失效 catalog 缓存。未改持久字段。
验证：`duct_editor_app` 构建通过；`duct_test_editor_utility_pane_integration` 107 passed（含恢复会话拒绝写入、catalog 刷新失败、改名失败恢复编辑、过期会话不改选择）。未跑 GPU。
阅读：改名提交 → `CommitFolderRename` 非法名/写失败留 edit+focus；写盘后失败恢复在 `PollFolderEditAfterWrite`。不必先读完整 ProductSurface。
缺口：无。
```

```text
R02.1 | 已验收 | HEAD afab0841 / pending 入口消费
删除的维护障碍：`Commit` 半路失败不再把上一帧 pending 留给下一帧 Draw；`ProductUiState` / 跨帧等待 / `PendingProductFrame` 的寿命写在类型上。
保留合同：`Draw`→冻结→`Commit` 时序不变；Abort 仍只丢 pending，不回滚 catalog/folderEdit/path form；未合并 reset/path 开着与本帧确认；未拆 ProductSurface；未改持久字段。
验证：`duct_editor_app` 构建通过；`duct_test_editor_product_projection` + `duct_test_editor_utility_pane_integration` 115 passed（含 `FailedCommitAllowsTheNextDrawWithoutAbort`）。未跑 GPU。
阅读：Draw 成功写入 pending；Commit 入口 move 走 pending；Abort 只 reset pending。改名失败留输入仍在 folder_edit。
缺口：无。
```

```text
R02.2 | 待验证 | HEAD 03bfce82 / FloatingToolWindows 运行态
删除的维护障碍：浮窗对照 accepted roots、Chrome 注册/注销、pointer host、placement 过滤和 Compose 不再散在 ProductSurface。
保留合同：Workspace / DGUI viewport / platform 三种窗口身份未合并；原生窗口创建销毁仍归 DGUI/backend；Workspace 不存原生句柄；未造 FloatingWindowManager。析构不 Unregister Chrome（chrome 比 surface 后死）。累加器当时仍由 Surface 创建。
验证：`duct_editor_app` 构建通过；`duct_test_editor_product_projection` 含 3 个浮窗用例（新 root 无平台窗、root 消失注销 chrome、关闭后不再回写 placement）。未跑 GPU/人工 UI。
阅读：`editor_product_floating_tool_windows.*`；Draw 调 Reconcile → ApplyRuntimeGeometry → Compose；Commit 用 FilterLivePlacements。
缺口：阅读/人工并入 R02.4 与门 A。未拆累加器合并队列。
```

```text
R02.3 | 待验证 | HEAD 0fe2435b / 累加器与场景样式归位
删除的维护障碍：`WorkspaceIntentAccumulator` 离开浮窗头文件；Absorb/Finish 顺序有行为测试；场景六套样式随 `BuildSceneProductUnitsStyle` 进 units。
保留合同：Finish 顺序未改（普通意图按吸收顺序，其后 tab 移动 → group 移动 → tab 释放 → group 释放）；有目标移动不能被无目标覆盖；两 host 合成一条序列。未抽 Draw 壳/route；未建 pane 字符串注册表；未拆合并队列；关闭/placement/浮窗身份未改。上下文工具条和状态栏样式仍在 Surface。`Draw` 仍是产品入口。
验证：`duct_editor_app` + `duct_test_editor_product_projection` + `duct_test_editor_workspace_session` + `duct_test_editor_utility_pane_integration` 构建通过；过滤后 178 passed（含 5 个累加器用例）。clang-format 仅改动文件；`git diff --check`。未跑 GPU/人工 UI。
阅读：累加器在 `product/composition/editor_workspace_intent_accumulator.*`；Surface 创建实例，浮窗 Compose 追加同一对象。
缺口：阅读/人工并入 R02.4 与门 A。
```

```text
R06.1 | 已验收（局部翻译重构） | HEAD 50f1690b / 启动失败结果翻译
删除的维护障碍：RunEditor 的 Create/Run 失败不再各自维护取消、active gate 与普通错误三路规则；两处立即调用已有 app-private detail 接缝中的 ResolveFailedWorkspaceRunOutcome。
保留合同：取消且有 pending abort 优先返回 UserExit；否则按当前 active gate 返回 StartupFailed 或传播原 Error。未预缓存事务状态；成功状态判定、Application 存活期和后端合同不变。
验证：duct_test_editor_run_outcome 及依赖 duct_editor_app 增量构建成功；CTest 15/15（8 个既有成功状态、7 个失败翻译用例）；error policy、diff check 通过。新增改动格式已核对；editor_app.cpp:117 的既有格式问题保留。未启动真实窗口/GPU，本批不以单元测试证明端到端启动。
阅读验收：DeepSeek 执行，Codex 核对实际 diff、两个产品调用点、事务查询及 Ninja/CTest 原始记录；失败规则集中，未向调用方转移新状态或协议。
摩擦：watchdog 需 PowerShell 7，Windows PowerShell 5.1 的 ArgumentList 不兼容；本批使用 pwsh 7 完成验证。
```

```text
R02.4 | 待验证 | HEAD 0fe2435b / 覆盖复核（无产品 diff）
删除的维护障碍：无。三个维护实验能落到已有职责，没有发现该再抽的产品壳或共有 Impl。
保留合同：`Draw` 仍编排整帧。局部 `BuildProductPalette` / 上下文工具条与状态栏样式仍服务当前主题，不升全局调色。C-2 对话框/folderEdit 所有权仍在 composition。Workspace 意图在 Commit 里逐类型转发，留给 R03.1，本包不提前抽 dispatch。未拆文件、未改外观数字、未造 ProductShell。
验证：`duct_test_editor_product_projection`、`duct_test_editor_utility_pane_integration`、`duct_test_editor_workspace_session`、`duct_test_editor_inspector_interaction` 过滤后 197 passed（含非法名保留编辑、写盘失败恢复、浮窗关闭 Session 用例）。`git diff --check`。未跑 GPU。门 A（追一条文件夹重命名）仍需人工。
阅读：三个实验如下。
- 文件夹失败恢复：规则在 `editor_asset_browser_folder_edit.cpp` 的 `CommitFolderRename`（非法名/写失败留 edit+focus）和 `PollFolderEditAfterWrite`（写盘未提交则恢复编辑）。Surface Draw 只应用 `FolderEditAfterWrite`（选择/feedback/清会话）；Commit 只调用 `CommitFolderRename`。测试 `CommitKeepsEditAndFocusWhenNameIsIllegal`、`PollRestoresExistingRenameWhenWriteDoesNotCommit`。
- Pane 模型字段：以 Inspector `emptyMessage` 为例。字段在 `inspector::Model`；赋值在 `InspectorProjection::Project`；Draw 只把 `next.inspector->Model()` 填进 `ScenePaneFrame`。改文案或加字段不必读 chrome/浮窗。绘制消费在 `editor_inspector_surface`。
- 浮窗关闭回调：chrome 关闭和 OS `closeRequested` 在 `editor_product_floating_tool_windows.cpp` 入队 `CloseFloatingWindowIntent`；累加器当普通意图保留；Commit 转发 `Session::CloseFloatingWindow`（恢复 blueprint + FinalizeCommand）；下一帧 `Reconcile` 注销 runtime，`FilterLivePlacements` 阻止回写。改“点关闭发生什么”读 Session；改“谁发出关闭”读浮窗 Compose。
保留子职责：帧 pending；主窗 chrome/菜单/工具条/状态栏；资产/重置模态；当帧投影组装；pane 功能 dispatch；浮窗运行态协调（原生仍 backend）；跨帧 catalog/folderEdit 等待。
缺口：门 A 人工未做。无失效 helper/include/CMake 可删而不伤职责。Workspace 意图分发已由 R03.1 收回 Session。
```

```text
R03.1 | 已验收 | HEAD 79bbb207 / Session::Apply
删除的维护障碍：ProductSurface Commit 不再按 press/move/release/close/show 逐个点名调用 Session；新增 Workspace Intent 未处理在编译期暴露。
保留合同：各操作原方法仍在，测试可直接调用。stale revision 行为未改。菜单 Show/Hide 仍先译成 workspace Intent 再 Apply；重置确认、chrome、浮窗最大化仍在产品层。`UpdateFloatingWindowPlacements` 不是 Intent。Apply 只收当帧 geometry / pane keys / metrics，未扩 Context。
验证：临时 `UnhandledIntentProbe` 使 `Session::Apply` 报 `C2338` `unhandled workspace::Intent alternative`（含 Probe 实例化），不是缺头文件；撤探针后构建通过；workspace 域 + projection 过滤后 159 passed。未跑 GPU。
阅读：`Session::Apply` 按 variant 声明顺序 `if constexpr`，末尾 `kUnhandledIntent<T>`。Commit 把冻结帧事实交给 Apply。
缺口：无。恢复算法仍在 ShowPane/ClosePane 内，R03.2。
```

```text
R03.2 | 待验收 | 已提交 0d6a503a / editor_workspace_recovery.*
删除的维护障碍：Close/Show/关闭浮窗的恢复规划从 Session 分到 `editor_workspace_recovery.*`。公开入口只有 `PrepareCloseCandidate`、`PrepareShowPane`、`PrepareCloseFloatingWindow`、`FindVisiblePaneLocation`（后者仍给 Detach 等「必须找到」的查找用）。`PrepareShowPane` 内直读兜底顺序；对手 pane 找不到是 `nullopt`，树损坏是 `Err`。容器已占用算不可用。头文件不再摊开内部扳手。
保留合同：成功布局仍只经 Session 接受；浮窗 ID 仍由 Session 在 `newWindowRect` 有值时分配；`Session::Create` 双校验保留。未建 RecoveryManager。
验证：见本批构建/测试记录。循环 blueprint 由 `CreateRejectsCyclicFloatingRecoveryBlueprint` 覆盖 Create 门，不伪装成 ShowPane 路径。
阅读：ClosePane / ShowPane / CloseFloatingWindow 都是门槛 → Prepare* → 提交。恢复顺序在 `PrepareShowPane`。
缺口：用户验收前不标已验收。
```

```text
R03.3 | 待验收 | 已提交 0d6a503a / 手势共享助手
删除的维护障碍：三个手势 press 的输入检查、三个 move 的阈值越过公式、两个 move 的 proposal 应用与两个 release 的 insert/split 提交判断各自只有一份实现（`PointerAndThresholdAreValid`/`CrossesDragThreshold`/`ApplyPaneDragProposal`/`Session::CommitPreparedPaneAction`）。`const auto*` 后 `std::move(candidate)` 的非预期拷贝（对 const 对象 move 实际复制）在 5 处修复为真 move。
保留合同：source identity（Tab 单 Pane 校验 vs Group 多 Pane 校验）、可 float 条件（DetachPaneTab/DetachPaneGroup）、hold duration 与 bottom strip coverage、Resize 的 baseAccepted/baseGeometry 结构、ResolvePaneTabProposal/ResolvePaneGroupProposal 各自保持；未造 GesturePolicy。公共 API 未变。
验证：新增 `PreparedDockCommitClearsTheActiveGesture`（提交后手势清除）。构建四目标通过；162 passed。clang-format 仅改动文件；`git diff --check`。未跑 GPU。
阅读：Move 段先求 proposal（含已 Finalize 的候选）再应用到反馈；Release 段 CommitPreparedPaneAction 匹配后才提交，一次提交只更新一次 revision 与 dirty。
缺口：用户验收前不标已验收。
```

```text
R03.4 | 待验收 | 已提交 0d6a503a / AdvanceAcceptedState
删除的维护障碍：AcceptCandidate/ApplyResizeCandidate 的提交核心重复（max 检查+move+revision+++dirty）收敛到 `AdvanceAcceptedState`；ClosePane/Reset/SetContextDeckExpanded 与 ShowPane 的 FinalizeCommand+ValidateCommandGeometry+AcceptCandidate 序列收敛到 `AcceptValidatedCandidate`。一次有效提交只更新一次 revision 与持久脏标记。
保留合同：失败路径（revision 到顶）仍取消手势并 Err；成功时 AcceptCandidate 取消手势、ApplyResizeCandidate 保留手势（resize 连续 move）。`Session::Create` 分配浮窗 ID 前后双校验保留（加原因注释）。预览候选不提前写 persisted state；AcknowledgePersistenceWrite 旧 ACK 不清较新 dirty。ActivatePaneTab（无几何验证）与 SetBottomStripCollapsed（验证在 ApplyBottomStripCollapsed 内）形状不同未强合并。未改持久结构。
验证：构建四目标通过；workspace 域 + projection 162 passed；editor_app 全量 1081 passed；clang-format 仅改动文件；`git diff --check`。未跑 GPU。
阅读：close/show/drag 三条流程均落到唯一提交核心：前置检查→准备/候选→（验证）→AdvanceAcceptedState。
缺口：用户验收前不标已验收。
```

```text
R04.1 | P1 已修、待复验 | 未提交 / composition 只读重构
删除的维护障碍：DrawPaneGroup 内 PaneTab/PaneGroupDrag 两组几乎相同的 Tab 插入目标判定（stripRect 命中→policy→incoming tabs→dropVisual）合并为 `ResolveTabStripDrop`；DrawSplitters 内 tree/shell 两组 splitter 交互绘制（光标/加粗线/press 意图）合并为 `DrawSplitterHit`。
保留合同修正（P1 已修，可读性已收口）：`incomingTabIds` 是 `dropVisual` 内 `dgui::Id`（string_view）所借用字符串的**所有者**，不是死代码。首版合并后 helper 返回的 `TabStripDropResolution` 在调用点被局部销毁，`PaneTabStrip` 读取悬空 id（use-after-free，MSVC 测试可绿）。最终形状：删除 `TabStripDropResolution` 结构，`incomingTabIds` 与 `dropVisual` 都声明在 `DrawPaneGroup` 作用域并由 helper 填充（注释写明所有权），helper 只返回「指针是否在目标条上」；无用的 `group` 参数删除；所有权与失效点在调用点直读。`dgui::Id` 未改。另 `layout_ops.h` 在 `FindNode`/`FindParentSplit` 旁注明是 const 布局查找，结构突变在下方操作。
保留合同：ComposeFrame 只读保证（acceptedState const&，变异仅经 intents）；EvaluateSceneDockPolicy 仍是绘制端与 Session 共享的唯一政策入口；HitTarget disabled 语义由 dgui DisabledScope 保证（核对，未改）；意图收集顺序与 KeepTargetedMove 语义不变。本包裁定不拆文件（合并后单文件区域顺序清晰，拆文件需共享 internal 头，成本>收益）。
验证：新增 `TabDragOverDestinationStripEmitsTargetedMoveIntent`、`GroupDragOverDestinationStripEmitsTargetedMoveIntent`、`ActiveSpanGripDisablesCollapseControlIntent`；构建四目标通过；1092 passed（editor_app 全量）。clang-format 新增区域合规（整文件为既有欠账）；`git diff --check`。未跑 GPU。
阅读：DrawPaneGroup=Tab 条绘制→两个 ResolveTabStripDrop 调用→意图收集；DrawSplitters=tree 循环→shell 循环→move/release 收集。
缺口：无。
```

```text
R04.2 | 待验收 | 未提交 / 几何算法内聚
删除的维护障碍：轴尺寸公式（AxisMinimum/AxisCrossMinimum/AxisLength/AxisCrossLength）内联散落 10+ 处全部改走统一助手；CollectSameAxisTiles/CollectSameAxisSplits 两次 DFS 合并为 `CollectAlignedRun`；目标槽矩形构造合并为 `MakeCenteredTargetRects`；SolveShell 工具站最小宽度二次求值去重。
保留合同：数值公式逐 token 一致（不换 double、不改 emergency/usable 分支顺序）；不可合并项保留（ResolveSplitRatio vs PlanSplit、ResolveRatioMinimum、EqualPaneSplit 祖先走查 vs preview runRoot 走查——语义不同）；candidate_solver 确认只是 SolveGeometry 失败重试循环，无第二份布局算法。跨文件同名助手（FindNode ×6、AxisMinimum ×3、ParentSplit 两名等）只报告未动，留待单独裁定（禁建公共头）。
验证：新增 4 测试（极窄整解拒绝、极高窗口 strip 贴底、浮窗负坐标保持、NaN/∞ 拒绝）；1 个新增测试 fixture 曾误用主布局重复 pane key（console 已存在），修正为独立 pane 后全绿；editor_app 全量 1092 passed。clang-format 通过；`git diff --check`。未跑 GPU。
阅读：SolveGeometry 现按"轴助手→树求解→shell 求解→目标解析"直读。
缺口：跨文件助手收敛方式待裁定（FindNode/AxisMinimum 等 6 份全同副本）。
```

```text
R04.3 | 待验收 | 未提交 / codec 职责收敛
删除的维护障碍：SplitAxis/SplitPlacement 枚举↔字符串映射内联 4 处合并为 `SplitAxisName`/`ParseSplitAxis`/`SplitPlacementName`/`ParseSplitPlacement`（对齐既有 Coverage/Container 惯例）；可空节点引用解码 ×3 合并为 `OptionalGraphNode`；EncodeGraph 内 lambda 与自由 `LocalIndex` 重复合并。
保留合同：schema/版本/字段名/错误分类/未知字段处理/布局恢复策略全部未动；kind 分派分支（recovery/placement/candidate）形状相似但领域不同，未泛化成通用 JSON 框架；recovery candidate 的组合校验与专有文案保留。
核对结论：职责分层干净（codec 不提供默认值，缺字段显式 Err；默认只在产品入口 editor_workbench.cpp）；持久不夹带原生窗口 ID（floatingRoots 只写 root 索引+logicalRect，windowId 由 Session::Create 解码后重分配，有测试 `FloatingTreeAndPlacementRoundTripWithoutPersistingRuntimeIdentity`）；"加载失败"非静默（WARN+保留源文件+deterministic 默认，符合 editor-workspace-runtime.md §9）。
验证：新增 4 测试（截断文档、错误标量类型、anchors 层未知字段、节点引用越界）；editor_app 全量 1092 passed。clang-format 新增区域合规（整文件为既有欠账）；`git diff --check`。未跑 GPU。
阅读：Encode/Decode 各段职责（字段解析→结构验证→ID 重建）可分层直读。
缺口：无。
```

```text
R04 收敛 | 待验收 | 未提交 / 跨文件同名助手归位
删除的维护障碍：TU 局部助手副本消除——`FindNode`（6 份→`layout_ops` 唯一）、`FindParentSplit`（3 份两名→`layout_ops` 唯一，geometry 的 `ParentSplit` 改名）、`FindNodeGeometry`（2 份→`geometry` 唯一）、`AxisMinimum`/`AxisCrossMinimum`/`AxisLength`/`AxisCrossLength`（多份→`size` 唯一）。测试 fixture 的 `test::FindNode` 副本删除后经 ADL 解析到公共版；`policy.cpp` 的限定副本一并收敛（计划的 grep 模式未覆盖，执行者全目录核对后处理）。
附带修正：`editor_pane_identity.h` 的无用 `size.h` include 删除（制造了 `state → identity → size` 假环）；`SizeTier`/`IsSizeTier` 从 `geometry.h` 归位 `size.h`；`size` 模块不再反向依赖 geometry（`size.h → state.h` 与 `geometry.h → size.h` 均单向）；`editor_pane_registry.h` 补显式 `size.h`（公共头自包含）。
保留合同：行为/数值/错误文案零变化；`CollectLocalSideColumns`、`FindNodeRect`/`FindNodeContract`（错误语义不同）未合并；codec 的 `FindNode(NodeArena)` 非同族未动；未建新头文件。
验证：9 目标构建通过；editor_app 全量 1092 passed；clang-format 改动文件通过（pane_identity.h 为既有格式欠账）；`git diff --check`。未跑 GPU。
阅读：布局查找在 `layout_ops.h`、尺寸换算在 `size.h`、几何节点查找在 `geometry.h`，各归其位。
缺口：无。
```

```text
R05.1 | 待验收 | 未提交 / PM 布局试点（spec A/B/C）
删除的维护障碍：`project_manager_responsive.cpp` 整文件删除并移出 CMake；`ResponsiveLayout` 公开结构与 resolver 收回为 layout.cpp 匿名 namespace 的 `ResponsiveMetrics`/`GetResponsiveMetrics`（无 Result），只由 `ResolveSurfaceLayout` 在入口有限性/760×560 成功后调用；六处入口已证明冗余的派生检查删除（Surface/Settings/SaveTemplate/Confirmation/Feedback/TemplateDetailActions，NewProject 第二个 if 按 spec 反例保留）；无生产消费者的 `ResolveActionContentLayout`/`ResolveAdaptiveActionContentLayout` 与三个私有常量删除；Navigation 改先水平后垂直两个 `DUCT_TRY_ASSIGN`，泛化根错误删除、子错误保留；Toolbar/Detail actions 改用已有 `ScaleLayout`。
保留合同：ResponsiveClass 枚举、ActionContentLayout 结构（CenteredContentLayout 仍返回）、五个 modal 入口与全部对外 Result/错误码/文案、视觉数字、Button/Canvas 生命周期；入口 `kMinimumWidth/kMinimumHeight` 单点；测试新增 6 场景（760×559、759 工具栏、Compact 搜索几何、2^34 NewProject 反例、两个真实 DrawNavigation 根错误）。可读性复查删除私有死字段 `ResponsiveMetrics::detailIsDrawer`（无读取点）。
验证：`duct_editor_surfaces` + 两个测试 target 构建通过；208/208 passed；error policy、clang-format（5 源文件）、`git diff --check`。未跑 GPU/全量 CTest/人工视觉。
阅读：入口检查 → `GetResponsiveMetrics` → 布局计算 → 输出；Navigation 两行解析后直接用；缩放一处 `ScaleLayout`。
缺口：人工视觉未签。
```

```text
R05.2 | 待验收 | 未提交 / Canvas 有效期裁定（无产品行为改动）
裁定（合同已证明，写入 dgui_canvas.h 类注释）：Canvas 在 `Create` 时绑定 frame + host frame serial + 当时的 active native window + 该 layer 的 draw list；每次绘制操作 `ValidateActive` 复验四元组。失效原因：帧结束/AbortFrame、跨帧 serial 陈旧、嵌套/切换到其他 native window、draw list 变化、无 ImGui context。跨窗口合法用法：`CreateForActiveWindow()`（同 frame/layer 重绑）或在新窗口内 `Create`；单个 Canvas 只对一个 native window 的连续绘制段有效。Clip 作用域绑定 canvas+scopeId，End 要求帧 active，Reset 在帧失效时放弃并记录清理失败。
结论：**不批量施工**。理由：无法静态保证"作用域内不切换 native window"（widget 可开 WindowScope/菜单）；把 `ValidateActive` 改为断言会把已由测试锁定的公共失败合同降级为 release UB；去掉每次操作的四元组比较收益不成比例。若未来出现具体热路径痛点，按本裁定在单个绘制区域论证后试点。
验证：`duct_dgui` + `duct_test_dgui` 构建通过；129/129 passed（含 CanvasBindsActiveFrameSerial / CanvasRejectsInactiveFrame / CanvasDrawRejectsAForeignNativeWindow / CanvasCreatedInsideAChildWindowDraws / ClipScopeClosesTheBoundDrawListWhenCurrentWindowChanges / CanvasDrawPrimitivesReturnResultAndValidateResources）。未跑 GPU。
缺口：无。
```

```text
R05.3 | 待验收 | 未提交 / 控件重复合并（A+B）
删除的维护障碍：A——PM 三个文本输入函数（Text/Path/Multiline）各自抄写的"填充+TransparentInput padding+native 输入+焦点边框"recipe 与 DrawControlFrame 的边框映射（共 4 处）合并为 `ResolveInputOutlineColor` + `DrawTextInputChrome`（模板复用两个既有 desc 类型），删重复约 107 行；三个函数现只保留各自差异（buffer/多行/path 浏览按钮）。B——Pane/Workspace 两个 Tab 条的插入点 midpoint 解析与插入线矩形几何合并为 `editor_widgets::detail::ResolveStripInsertion` + `InsertionLineRect`，调用点逐行直读；各条自身的 clamp、ghost、backdrop、drag 阈值保留。
保留的差异：duct_search_field（SurfaceSearch+icon 语义不同）、dock empty state 的按钮 chrome（raised+border 与 Button 家族不同）、global toolbar workspace tab、PM modal scaffold（候选 C，跨 8 文件，留第二刀）、PM toggle/checkbox 行。未造 facade/万能 StyleDesc。
验证：`duct_test_editor_widgets` + `duct_test_editor_surfaces` + `duct_test_project_manager_surface_layout` + `duct_test_dgui` 构建通过；448/448 passed。格式噪音已还原：pane strip 42/81→6/42、workspace strip 32/48→5/16、widget_internal.h 38/11→29/0（既有行与 HEAD 逐字节一致，新增行 22.1.4 合规）。未跑 GPU/人工视觉。
缺口：无。
```

```text
R05.4 | 待验收 | 未提交 / 主题路径收口 + 覆盖复核
删除的维护障碍：`ResolveSurfaceColors` 同表双写（RuntimeStore 版与 Context 版各抄一份 ~65 项 role→color 表）合并为匿名 namespace 模板 `AssignSurfaceColors` + 两个薄入口；入口检查与错误码/文案不变。`ui_runtime` 补 `duct_verify_ui_runtime_icon_manifest`（生成器 `--check`，构建期运行），与 ui_theme 的 role 检查对称，覆盖 manifest header/atlas/provenance 新鲜度。
复核结论：scale 未发现双乘实证（authored×userScale 一次、fb 只做光栅密度与像素吸附、icon variant 不参与布局）；`BuildProductPalette` 按 R02.4 保留为局部投影；`duct_toolbar` 私有色仍保留（未收进主题）；场景轴色当时只报告，用户随后裁定并由下一记录落地；preview-only 消费者清单（workspace host/empty surface、WorkspaceTabStrip、DockEmptyState、DialogButtonRow、profiler/material/animation 三 surface）只报告不删；generator 来源/许可/deterministic 记录完整，gallery/tool-shell 无残留。
验证：构建（含 CMake reconfigure 与新增 verify 目标运行成功）+ 四 target 448/448。未跑 GPU/人工视觉。
缺口：render 层人工视觉未签；工具条私有色仍待目视。
```

```text
R06.2 | 已验收（review 通过）、收尾已提交 / Application 局部所有权 + M2a 生命周期
M2a 修复（侦察确认的确定性 UAF）：`EditorRenderPath::Impl` 的 `retirementWaiter`/`lifecycle` 原声明在 `scene`/`uiHost`/`workbench` 之后，逆序析构时 lifecycle 先于 scene 销毁；失败默认析构链 `~Instance → PipelineInstance::Shutdown → transientPool_->UnsubscribeFrom(*frameLifecycle_) → UnregisterRetirementSubscriber` 向已析构的 lifecycle 写（Create 内 step 14/15 及 application.cpp:684 后 :688/:700-709 丢弃 renderPathRuntime 两条路径触发）。修复：两成员前置于所有借用者并加析构序注释；正常 Shutdown 显式序不受影响；顺清 `if (impl_->scene) {}` 死代码。提交 `8164e8f9`。
R06.2 复核：`Application::Create` 已是"局部 RAII → 成功后一次搬入 Impl"（config/plat/window/rhiDevice/runtimeState/gpuRuntime/renderPathRuntime 均局部，EngineContext 为借用组合点、每帧重建）；无 ReadyEngineContext/第二 coordinator；唯一半构造公布窗口 renderPathRuntime 由同一成员重排覆盖。未发现其他需修项。
缺口收窄（不宣称关闭）：两条真实失败路径（坏 defaultScene、缺 engine 资源）已由 A1 在 GPU 上演练并打到 bind 后默认析构窗口；仍未覆盖 Application::Create 在 render path 成功之后丢弃 renderPathRuntime 的窗口（application.cpp 约 681-686，仅编程错误可触发）、无 bind 断言、无 ASan，且 GPU 用例在默认 CTest（DUCT_ENABLE_GPU_TESTS=OFF）中为 DISABLED。路径 2 不可达判定保留。
```

```text
R06.3 | 已验收（review 通过）、收尾已提交 / 主循环职责
现状结论：`game_loop` 管事件/startup 守卫/resize 消费/sim/等待，`product_render_frame_driver` 管帧事务，`event_routing` 管分类与归属（不 Apply、不提交 GPU），resize coalescer 单消费者，supplemental 呈现由帧事务驱动；无同层重复转发、无 UI 直提 GPU；resize 事件被 coalescer 与 render path 双消费属阶段接缝（保留）。
原四项待裁定已按用户"解决问题不挂条件"要求全部落地（收尾记录）：①pacing→B1；②quit 原因→B2；③DPI→B3；④tombstone/fail-closed 边界保留。
缺口：无 game_loop 级集成测试（循环级行为由帧事务级用例 + B1 字段断言间接覆盖），记录不阻塞。
```

```text
R06.4 | 已验收（review 通过）、收尾已提交 / 帧事务终结归属修复
修复（侦察确认）：`CompleteInactiveBatch` 两条 malformed-fact 路径（facts 校验失败、inactive 缺 primary fact）原直接置 Aborted 返回，未终结 lifecycle 帧（`BeginPath` 已 BeginFrame）→ lifecycle 停留非 Idle、下帧 BeginFrame 被拒（渲染循环卡死）。改为走既有 `AbortUnsubmitted(error, ResizeRequired)`（lifecycle AbortFrame、原错误为首要、相关错误链附加）。新增 mock 注入 `SetForcedInactiveBatchForTest` + 用例 `InactiveBatchFactCountMismatchFailsAndStillEndsLifecycleFrame`（覆盖 fact-count 校验路径：原错误保留、无 RHI abort/submit、lifecycle Idle/InFlight=0、下一帧恢复呈现；缺 primary-fact 分支在当前 RHI 合同下不可达，保留为防御并加注释）。reviw 后按 P3 改名/注释已落。提交 `8164e8f9`。
小整理：`RetireFrame` 失败不再进 retirement waiter（成功才 track）；untrackable 分支加归属注释（物理化资源归 pool device-owned generation teardown，防误补 submit/abort 双释放）。
保留：紧急析构 fail-fast（abort+assert，兜底）、inactive reason 语义标注（无功能影响）、FrameOutcome/serial/token 形状未合并。
缺口：真实 submit/present 语义需双后端 GPU 门禁；move 语义由 unique_ptr 结构保证但无直接用例；路径 2 不可达（防御性，已保留）。
```

```text
R06 收尾（B1–B3 / A1 / D1）| 已提交、待用户验收
B1 帧节奏（`9321647b`）：`FrameNotPresented` 增 `supplementalPresented`；帧事务在 SubmittedTrackable 填"非 primary 已呈现"；`game_loop` 仅在本帧无任何呈现时 idle-wait。浮窗呈现不再被主窗陪等 16ms。
B2 关闭来源（`9321647b` + PM 修正 `6eebae4b`）：`CloseRequestOrigin{UserWindowClose,OperatingSystemShutdown}` 经 `IRenderPath::OnCloseRequested` 透传；编辑器 OS shutdown 走 `DocumentController::RequestOperatingSystemShutdown` 静默收尾（能无对话框保存则保存、异步 Wait→Defer、无法静默保存则放弃并 Proceed），不进交互 dirty 确认；Project Manager 的 `NativeDialogCloseGuard` 也已吃 origin：OS 关机即使有 native dialog 也不 Defer、清 deferred 后 Proceed（用户关窗 + dialog 仍走原 Defer/恢复路径）；其余实现/覆写同步签名（labs 忽略 origin 非产品入口）。模拟测试：event_routing origin、控制器静默保存/放弃/失败仍 Proceed、PM guard OS 分支。
B3 缩放事件（`9321647b`）：`WindowDisplayScaleChanged`（primary）触发 framebuffer extent 核对，与 Restored 同语义。
A1 GPU 失败演练（`ef474388`）：新 GPU 集成 target `duct_test_editor_render_path_startup_failure_gpu`（真实窗口+RTX 2060+Vulkan 1.4 + required validation）。坏 defaultScene 与缺 engine 资源两条路径均在 `BindFrameLifecycle` 之后失败（OpenStartupScene / editor box LoadResourceNow），走 Impl 默认析构且 validation clean——这两条打到 M2a 窗口；第三条成功 Create 走 managed shutdown，是 smoke 不是该窗口。3/3 通过（GPU gate 开启时）；未覆盖 Application 侧丢弃窗口、无 bind 断言、无 ASan。GPU 树 `build/debug-msvc-ninja-gpu` 保留复用。
D1 全仓格式化（`c0021c52` 工具测试常量修正 + `1097b8c2` 格式化）：657 个源文件按钉版 22.1.4 清账，生成文件排除；全量构建 1185 步 + 全量 CTest 4134/4135（唯一失败为既有 `kVersionV0/kVersionV1` 测试常量漂移，已修，`duct_py_tools_tests` 264 全绿）；此后 `check_clang_format.py` 从"假警报"变为真门禁。
阅读：帧等待条件一眼看到"什么都没呈现才等"；关机静默收尾的取舍写进 `RequestOperatingSystemShutdown` 注释；格式化后新增行不再与既有行打架。
缺口：浮窗 pacing 的真机手感与关机静默保存的产品味道待人工验收；GPU 树为独立验证树。
```

```text
R07.1 | 待验收 | 已提交 `d0fefb88` / 资源获取/借用/释放合同
删除的维护障碍：`Load`/`RegisterLoaded`（加引用）与 `FindLoaded`（借用）的所有权差异、`loadedCount` 是活槽数而非引用总数、handle `{index, generation}` 的 stale 规则、路径规范化、`Unload` 归零回收语义、两种解析入口（`ResolveRef` load-fallback vs `loaded_mesh_resolver` borrow-only）的并存理由，全部写进 `06-resource.md`；editor 放置资产引用不释放（整期驻留）声明为当前行为事实。
保留合同：不为接口一致合并 `Load`/`FindLoaded`；不合并两处解析入口（所有权语义不同）；不新增第二资源管理器；不改任何 API 行为。`WriteSourceMeta` 零生产消费者保留（测试消费者真实，属 R07.4 式裁定）。
验证：文档事实逐条对照源码；改动不涉及代码。
缺口：放置/`ResolveRef` 无配对 Unload，记入 R00.1 未完义务，不能在放置函数末尾卸（已由 R09.5 闭合）。
```

```text
R07.2 | 待验收 | 已提交 `fc465fe9` / 加载回滚修复（F12 证实并修复）
删除的维护障碍：`Registry::Load` 追加槽回滚的无条件 `slots_.pop_back()`——异路径重入（内层成功）后外层解码失败会删掉内层槽：内层资源被毁、外层槽泄漏、pathIndex/freeList 不一致。先失败证据：`inner resource destroyed by outer rollback`。
修复：reserve 记录 `appendedSlot`；rollback 仅当"本次追加且仍是尾部"才 `pop_back`，否则复用分支同形状复位并归还 freeList（重入追加的槽保持完好）。回滚仍不 `++generation`（与现状一致，无 stale-handle 风险）。
验证：新增 `ReentrantDifferentPathInnerSucceedsThenOuterDecodeFails`、`FreeSlotReuseRollbackKeepsSlotPathAndCountClean`、`LoadRollbackAllowsReloadSamePath`；resource 域 70/70。生产 Traits 均无重入，本修复加固的是合法扩展点契约。
缺口：无。
```

```text
R07.3 | 待验收 | 已提交 `bd4ddc58` / 文件事务收敛（WriteError 码 + 重复协议）
删除的维护障碍：`WriteError` 不再把一切折叠成 `InvalidState`——约 60 个调用点按来源显式传码（路径词法/符号链接→`InvalidPath`；平台调用失败/锁→`PlatformFailure`；超限与持久数据/JSON/journal→`InvalidData`；目录冲突→`AlreadyExists`；缺失→`FileNotFound`；取消保持 `OperationCancelled`），文案逐字节不变；混合/恢复冲突保留 `InvalidState`。发布前 sidecar 复核（Move/Trash/TrashFolder 三处逐行相同）收敛为 `ValidateSourceMetadataUnchanged`。importer `FileError` 随后按同一张表赋码（本会话 dirty），避免 WriteSession 有码、Move/Trash 仍全是 InvalidState。
保留（有实质差异/单转发，逐行核对后不合并）：locator 改写（Move 精确替换 vs RenameFolder 子树+碰撞检测+latestOutputPath）、before-hash 前置（仅一次调用，包装即转发）、`BeginExclusiveLock`/`Begin`、Trash/TrashFolder validate lambda、无 fsync（文档已承认）。
验证：新用例 `RenameFolderInterruptedAfterFilePublishRecoversOnRefresh`（发布后中断→RecoveryRequired 拒写→Refresh 恢复：目录回迁、assetId/catalog/默认场景一致、恢复可写）；tools+editor 235/235；error policy 通过。
缺口：编辑器级"真实 FS 占用/权限"注入不可靠（会连带阻塞 Commit 内联恢复），当前用既有 observe 接缝在 `FilePublished` 注入；WriteSession 级四阶段回滚已由参数化测试覆盖。
```

```text
R07.4 | 待验收 | 已提交 `d0fefb88` / 未消费设施裁定
裁定（写入 06-resource.md 与 06d）：`LoadPlan`/`BuildLoadPlan` 保留（真实集成消费者 `test_asset_to_frame_e2e`：batch 排序与环检测；对应 Planned Work）；`LoadQueue` 保留（v0、当前无 engine/editor/runtime 生产消费者、接线属 planned；引用 MEM-07 与 IG-026 已知缺口），不接进产品、不删除、不动构建面。importer 当前输入仅 glTF/GLB（Assimp+stb），副产物（.ducttex/.ductmat/manifest/journal）与临时 staging 分清；RF-12+ shipping cook 不在本包顺带补全。
验证：调用图与 CMake 证据齐备；文档落点核对源码；本包不涉及代码改动。
缺口：无。
```

```text
轴色收口 | 已提交 963999a8（随 R05 尾包）、待用户验收 / Gizmo 与 Inspector 共用主题轴色
删除的维护障碍：视口网格/3D gizmo 走 CAD 红绿蓝，Inspector 细条走 Accent + 另一组绿蓝。
保留合同：轴色数字只写在 `MakeEditorGraphiteSource` 的 `GizmoX`/`GizmoY`/`GizmoZ`；`GizmoX` 复制 `Accent`；Y/Z 为原 Inspector 细条 (104,160,108)/(98,130,186)；Inspector 与 Context Deck 读 `ProductPalette.gizmo*`；`duct_toolbar` 私有色不动；preview-only 表面不删。
验证：`duct_test_ui_theme` 9/9；`duct_editor` 重链。未跑 GPU；人工视觉待签。
阅读：改轴色只动主题 Gizmo 角色；产品侧从 palette 投影，不再手写 RGB。
缺口：人工视觉未签。
```

```text
R08.1 | 已提交、待用户验收 | `3249f3a9` / 错误构造 helper 收敛
删除的维护障碍：55 个同形状错误构造 helper（约 1080 个调用点、53 个文件）不再各自固定 ErrorCode/ErrorSubsystem/文案；调用点直接走 core 既有最小入口 `Result<T>::Err(code, message, subsystem)` / `Error(code, message, subsystem)`。engine 批 21 个（platform/startup_presentation/rendering rhi+d3d12+render_core/ui dgui+imgui_backend/application/jobs/tools editor_project），editor-app+tools 批 34 个（含 tools 的 FileError/WriteError/CacheError 等非 trailing 返回风格）。
保留合同：带额外职责的 helper 未动（native code、上下文字段拼接、异常 what、分类：MakeRenameError/MakePropertyError/MakeWin32Error/MakeHResultError/MakeSdlWindowError/MakeThreadExceptionError/InvalidState(ResourceState)/AttachCleanupError；labs 全部）。错误码、subsystem、文案逐字保留；未新增 core 转发层——用户裁定"收成一个公共入口"即已有 `Result<T>::Err`/`Error`。
验证：批 1 后全量构建 1344/1344（含 VS 14.51 更新后 --fresh 全量重建）；批 2 的 message-first helper（CacheError）内联参数顺序错误由构建拦截并修复 7 处，复建绿；两次全量 CTest 4140/4140、0 失败；clang-format 22.1.4 与 `git diff --check` 通过。
阅读：错误构造只有一个公共入口；helper 只在确有额外职责时保留。
缺口：机械内联对"message 在前"的 helper 形参顺序出过一次系统性错误（构建拦截，无测试影响）。
```

```text
R08.4-ASan（用户裁定的内存验证设施）| 已提交、待验收 | `3249f3a9` / CMakePresets.json + WSL 首扫
内容：Windows MSVC ASan 预设 `debug-msvc-vcpkg-ninja-asan` → `build/debug-msvc-asan`（独立树，`/fsanitize=address`、`/Ob0 /Od` 去 `/RTC1`、`/INCREMENTAL:NO`；test preset `debug-msvc-asan` 仿 Linux asan job）；WSL 复用既有树 `~/duct-verification/clang-asan-ubsan` 经 `tools/run_wsl_linux_verification.ps1 -Sanitizer asan-ubsan` 跑 ASan+UBSan+LSan。
调试信息：仓库全局策略是 Embedded(/Z7)（根 CMakeLists 在 `project()` 前设置），CMake 会剥掉 CXX flags 里的 `/Zi`；ASan 预设改用 `CMAKE_MSVC_DEBUG_INFORMATION_FORMAT=ProgramDatabase`，根文件加 `NOT DEFINED` 守卫后该覆盖生效（`build.ninja` 已确认 `-Zi`），默认树仍是 Embedded。
首扫：Windows 8 目标 201/201 通过、无地址错误（带 `/Zi` 复验）；冒烟确证 ASan 生效。
WSL 首扫：build 714/714，shader 校验/include 边界/audit 全过，integration 26/26；unit 3980 中 3934 过、46 失败 = 44 LSan + 1 UBSan + 1 Python 工具 Linux 兼容。44 项 LSan **全部是第三方 SDL3 3.4.10 X11 后端/libX11 全局**（`SDL_VideoInit`→`XrmInitialize`/`XSetLocaleModifiers` 等；第一方按合同调 `SDL_Quit()`），`SDL_VIDEODRIVER=dummy` 对照 0 泄漏；未发现第一方泄漏。证据：`build/wsl-verification/`（`run1.out.log`、`unit-leak-inventory.txt`、`repro-leak-*.out.log`）。
附带修复（武器扫出）：Linux-only 编译回归 2 处（`Session::Apply` nested NSDMI 默认实参 → 重载；`PreparedShowPane` optional 补 `= std::nullopt`）；`tests/unit/core/test_sha256.cpp` 空输入 `memcpy(nullptr,..,0)` UB（UBSan）→ 空输入跳过拷贝；`EditorStartupNativeProduct` 创建期布局随光标监视器变化 → 先注入固定 96 DPI 工作区再断言层级。
缺口：Windows ASan 无 LSan（已登 C2）；第三方 SDL3 X11 泄漏已裁定走 headless、不加 suppression；WSL unit 门禁存在 skip 正则掩盖泄漏 27 例、unit 失败即中止 integration、`.cmd` stub 在 Linux 不可执行（已登 C5）。
```

```text
R08.4 | 已提交、待用户验收 | `e508fcf1` / JobSystem 失败传播与生命周期
修复：① ProjectAssets Poll 先检查 Wait 失败；② 非本实例线程 `Submit`/`ParallelFor` 拒绝（owner 或正在执行本实例任务的 worker；不用 enki `GetThreadNum()` 当身份）；③ Wait 在锁内取出失败并回收槽，异常对象在锁外销毁。
保留语义（注释 + `01-core/job-system.md` 写明）：`IsComplete` 只表示任务体结束、消费语义是 Wait；失败槽不自动回收（未观测失败不能静默丢弃）；pinned 失败重复上报只记录；Wait 1ms 轮询、Shutdown 无取消、双 RAII guard 不动。
  验证：失败 counter 在未 Wait 窗口经其它 Submit 触发回收扫描后仍报原失败、旧 generation 不误伤仍在运行的新任务、worker 异常经 Wait 报 `JobExecutionFailed`、未观测失败在 Shutdown 报告、重复 Shutdown 幂等、非 owner 线程 Shutdown 拒绝、未注册线程与跨 JobSystem worker 提交拒绝、提交与 shutdown 交错且至少排空一条已接受子任务、单线程 owner 内联任务未退出时 Shutdown 会等待、单线程非 owner 常规 Submit 拒绝、16 轮单线程 scratch `live=0` 且高水位不涨。本轮精修后补跑 jobs 目标。
缺口：JobSystem slots/freeSlots 无只读计数 API，失败槽有界性无法在不新增产品诊断字段下回归（属 M1/R15.3）；B5-3 无可注入 Wait 失败接缝。
```

```text
R08.2 | 已提交、待用户验收 | `bf0767c5` / IO、路径与配置的边界去重
删除的维护障碍：三套相对路径 `..` 扫描、两套 IsContained、两套保留名、两套大小写折叠——按语义逐行核对后，通用词法谓词收敛进 `core/io/path_codec`（`ContainsParentTraversal`/`IsPathContained`/`IsPathStrictlyContained`），保留名与 host-case 策略留在写闸门模块 `tools/asset_database`（未扩大 engine 公共面）；`VFS::PathEscapesRoot`、`project_config::PathEscapesRoot`、folder/catalog 各特例因输入空间/规则集不同保留并记录。写路径三条证明链（产品资源根、项目 Content、场景保存）复核后不重开。
行为修复（隔离说明）：`editor_project_paths.cpp` 的 `%APPDATA%` 改 `_wdupenv_s` + 宽路径构造，消除非 UTF-8 代码页错解；`02-core-foundation.md` 与头注释写明四类配置语义（engine_config 缺失=默认+WARN、project 缺失=Err、非法=Err、unsupported=Err）；bool 接受集不统一（engine.toml 子集 vs cvar），只记录差异。
验证：新增 7 用例（词法包含/严格包含/父目录、保留名、EnvVar Unicode）；构建 5 库 + 20 测试目标；测试两轮 398/398、180/180；clang-format 与 `git diff --check` 通过。
缺口：symlink 包含性用例在本机 Access denied（新增 2 与既有 3 同样 skip），只有逻辑层证据；需在有链接权限的环境复跑。
审查修正（2026-09-15，`4da9a28c`）：`VFS::ContainsTraversalSegment` 恢复为虚拟路径文本按 `/` 切段（不再经 `std::filesystem::path` 的窄构造，并移除因此多余的 `path_codec.h` include）；写闸门补 UTF-8 上标设备名（`COM¹`）的 Commit 拒绝，用例经 `io::PathFromUtf8` 构造、不依赖活动代码页；path_codec 补前缀碰撞/字面大小写/UTF-8/drive/UNC/分隔符边界用例；`FixedStepAccumulator` 补 1001 Hz clamp 用例。同批修掉审查暴露的环境敏感混用：`project_asset_catalog` 用已 canonical 的 contentRoot 校验、importer 对绝对 input/output 做 weakly_canonical、共享 `TempDir` 返回 canonical 路径（8.3 短名 `%TEMP%` 下原先 24+87 个用例误报路径逃逸）。
```

```text
R08.2-审查修正 | 已提交、待验收 | `4da9a28c` / VFS 虚拟路径与工具路径包含性
删除的维护障碍：VFS 的 `..` 判断不再绕回 `std::filesystem::path`；catalog/importer 的 canonical 与 raw 拼写混用不再把合法路径判成逃逸（8.3 短名环境可复现）。
验证：全量构建 764/764；全量 CTest 4159/4160（唯一失败见 C8）；定向 path_codec/VFS/time 54/54、asset_database 84/84、importer 16/16；clang-format 与 diff check 通过。
缺口：symlink 用例仍需有链接权限环境复跑。
```

```text
R09.1-首批 | 已提交 `094858bb`、待用户验收 | Scene 写协议与命令收敛
修复：`SetTransform` 改为先验 `ValidateTransformDirtyTarget`（组件+queue 单例）再写值，单例缺失不再留下已改 Transform；`SetTag` 的 `AddComponent` 失败返回 Err 且不写 `tagIndex_`；OpenScene 删除建在即将丢弃的临时 wrapper 上的无效 `RebuildIndices`（其余重建保留，未证明可减不擅自减）；editor_documents 新增私有 `scene_command_support_internal.{h,cpp}`（`editor_documents::detail`），4 份 `ResolveSceneWorld`、2 份 `RollbackCreatedEntity`、2 份同形 Revert 序列合一，错误码/文案逐字不变；`CreateEntityCommand` 保留并标注无产品消费者（仅测试构造）。
验证：定向 7 目标 86/86；随后 5 目标 96/96；放置组 124/124；全量构建 764/764（本轮全量）；全量 CTest 4164/4165（唯一失败 `duct_py_tools_tests` 为本机 `.pytest-managed` ACL，C8）；clang-format 10 文件与 `git diff --check` 通过。
缺口：`SetTag` 失败分支与 `scene::World` 的"无单例世界"只能靠替换 ECS registry 构造，缺最小 fault-injection 接缝；`ClearParent` 弱校验与 `IsAncestor` 已有环时 fail-open 保留为记录项（本轮未动）。
```

```text
R09.5 | 已提交 `094858bb`、待用户验收 | 放置引用 lease 与失败回滚
关键事实：打开既有场景没有资源加载路径（`LoadPlan` 无 editor 消费者），重开场景能渲染依赖放置期的常驻引用——因此按 R09 裁定**不做"场景替换即释放"**。
实现：新增 move-only `PlacementResourceLease`（`editor-app/app/product/editor_placement_resource_lease.{h,cpp}`，只依赖 `engine/resource`），同 handle 只持一条引用（重复 Load 的多余引用立即 Unload）；`DomainSession::Impl` 持有会话 lease，`~Impl` 与 editorBox 释放并列；`PrepareMeshPlacement` 所有失败路径由局部 lease 析构回收（mesh/material/每个贴图 handle 不再丢弃）；`DomainSession::PlaceAsset` 失败不 Adopt；`MeshPlacementAssets` 携带 move-only lease（4 处测试编译点同步）。
合同：`06-resource.md` 写明放置引用归属/释放时机（会话、工作台关闭、进程退出）、`GetLoadedCount()` 口径、`ResolveRef` 调用方配对责任；"打开场景时加载 + 场景级释放"登记 Planned Work 指向 R15.3。
验收：放置后渲染始终能借到资源；工作台关闭/进程退出 `GetLoadedCount()` 回落；场景替换保持借用（无打开时加载，R15.3 承接）。
验证：定向 124/124（含重复放置单引用、会话关闭回落、PlaceMesh 失败基线不变、多子网格/缺 artifact 失败基线不变）；`ResolveRef` 测试补对称 Unload；全量 CTest 4164/4165（唯一失败 `duct_py_tools_tests` 为本机 `.pytest-managed` ACL，C8）；格式与 diff check 通过。
缺口：进程退出释放未单独测试（同一 `~Impl` 链）；`Registry` 无公开引用计数，单引用只能间接证明（`Unload`+`FindLoaded`）；`PlaceMesh` 失败借用可写 `sceneWorld` 测试字段而非专用接缝。
```

```text
R09.2 | 已提交 `9901f805`、待用户验收 | 快照与撤销覆盖
清理：`CaptureComponents` 的 SceneId 重复读取合并（接收已校验值，诊断不变）；`VisitSubtree`/`CaptureSubtree`/`RestoreSubtree`/`DestroyEntity` 的校验读与 singleton 取值按信任边界保留。语义锁定：snapshot 是捕获时点副本，Restore 只重建缺席身份、绝不合并（捕获后改名/加组件→`AlreadyExists`；先销毁再 Restore 得到捕获时状态与 siblingIndex）。
记录（未动）：三处 siblingIndex 上界/唯一序校验保留未去重（`engine/scene/scene_subtree_snapshot.cpp` 约 743/756/1042，行号以实际为准），理由与裁定一致。
新增用例：restore 失败后 unknown/id/tag/外部父 Children/dirty queue 精确恢复（2 例）；redo 分支失效（execute→undo→execute 新命令）；Apply 目标被外部删除→`EntityNotFound` 无副作用；撤销历史 40 条不截断。
验证：定向 83/83（与 R09.3 同批）；格式与 `git diff --check` 通过。
缺口：restore 回滚的产品级故障接缝仍缺（C9 同类），用 codec 回调注入脏状态。
```

```text
R09.3 | 已提交 `9901f805`、待用户验收 | 调度覆盖
无实现改动（裁定：不合 scheduler/jobs、不动数据结构）。新增 8 用例：组件 write-write、资源 read-write、资源 read-read 不冲突、`AddDependency` 失效 build、重复依赖去重、依赖成环 Build `InvalidData`、sync 回放对后续桶可见、非 sync ECB 命令帧末才可见。
记录（未动）：`SystemAccess::mainThreadOnly` 无执行语义消费者；render 路径直接 `Scheduler::Execute()` 不聚合 `System::LastError()`，仅 `SimulationDomain::Step` 聚合（见 C10）。
验证：定向 83/83；格式与 `git diff --check` 通过。
缺口：无新实现缺口。
```

```text
R09.4 | 已提交 `9901f805`、待用户验收 | 序列化与数学覆盖
覆盖：内嵌 binary checksum 破坏（外层记录 CRC 正确）可达并拒绝；`ComponentTypeMismatch`；stored-newer-schema 显式拒绝；磁盘旧 fixture `tests/data/scene_compat/v5/`、`binary_compat/v1/`（SHA-256 锁定，按合同拒绝）。收敛：`EntityHandle` pack/unpack 归 `serial::` 单份并加 golden 布局用例；reader 固定宽度族经 `SerializedCodecWidth` 取宽度（writer 逐类型 dispatch 保留）。
数学（行为修复）：相机 near 下界统一到 `kEpsilon`——旧校验会通过 (0,kEpsilon] 随后 TryPerspective 失败并清空视图；新用例锁定校验期跳过与低优先级接管；`orthoSize` 半高语义写入字段注释。其余数值/约定/精度/NaN 处理记录不动。
验证：定向 130/130；格式与 `git diff --check` 通过。
缺口：scene 外层 LE 与 serialization 低层游标/错误文案无法无损复用（需先裁定共享 span 游标 API）；NaN/Inf 持久化、`CameraView`/`RenderViewData` 复制、编辑器第二套 FOV 留缺口。编辑器第二套边界未对齐——`editor-app/app/product/editor_product_frame_snapshot.cpp` 的 `IsValidCamera` 仍 `nearPlane > 0`、`engine/ui/editor_framework/editor_viewport_camera_tuning` 钳到 `kNearMin=1e-4`；保留记录。
```

```text
R15.1-M1 | 已提交 `bcc6380f`、待用户验收 | 波次 A / staging 记录回收与分项读数
关键事实（recon 纠正）：记录区不是 `UploadBatch::Impl`（只持 copies/tickets），而是 `Runtime::State::stagingRingRecords`（`gpu_runtime_internal.h`），由 `StageUpload` 只 push；“只增无回收”成立，`CollectRetired` 是 gpu_runtime 内唯一 GPU 资源回收闸门。
实现：`LedgerSnapshot` 增 `runtimeAllocationLive/RetiringCount`、`stagingRingRecordCount/RecordCapacity`（CPU 记录数与容器容量分项）；上传提交/错误路径按 ticket 释放记录，`CollectRetired` 在 retired 证明后释放，失败提交路径 `erase_if` 回收残留；无 WaitIdle、不吞错、终止政策未动。
验证：回归先行——旧记录管理下 5 个新用例全红（记录数 64、容量 94 超期望），修后绿；`duct_test_gpu_runtime` 36/36；历史扫描规模从累计上传次数降为未释放范围数。
缺口：`RecordCapacity` 为 vector 高水位，峰值后容量保留但不随循环增长；严格归零需 idle 边界 shrink，属策略决定（C14）。
```

```text
R15.1-M2b/M2c | 已提交 `af4c58e2`、已验收（2026-09-16 用户对照合同与 diff；测试数字以执行者记录为准） | device-lost 关闭与健康终态（合同 `360a1d5b`）
合同（memory §4.3）：M2b 在 Application 析构补最终 `CollectRetired` + 终态 `LedgerSnapshot`（主呈现结果在 Application、浮动结果在 UI 视口 owner）；M2c 选 Abandon——路径 lost 关闭先 `NotifyDeviceLost` 进入 DeviceLost 再 `AbandonDeviceLostFrames`、跳过 drain 等待且不再 terminate；owner 级（residency `InvalidateForDeviceLost` 生产入口、MaterialBindings/FrameTargets/PostChain/pipeline pool/UI 视口）走 abandon（不发 token、不 Fatal、不触碰 lost 设备）；不放宽 drain Idle；无记账即时句柄（pass pipeline/layout/shader、UI 后端句柄）不强制门控。
实现：Application 终态收集/记录；editor/PM/scene adapter lost 关闭（含活动态清理、UI host 内部 `DiscardFramesForLostClose` 消除 FrameActive 残余 terminate）；新增 8 用例 + mock `NotifyDeviceLost`/`WaitIdle` 计数；四处多余门控按审查边界回退。
验证：application 51/51、PM surface route 30/30、forward pipeline 33/33（lost 分支实际执行）、postprocess 34/34、imgui viewport 32/32、residency 22/22、editor product UI host 17/17；GPU 目标编译链接可加载；格式与 diff check 通过。独立审查无 P1。
缺口：真实后端 lost 注入不存在（B6）；UI host lost-close 只能靠 GPU/集成层验证；`ShutdownAfterDrain` 在健康路径真损坏时仍 Fatal（保留合同）。Open-transaction 失败回滚与 Application WaitIdle 政策见后续「R10 审查修正 F1–F5」记录，不改写本块历史数字。
```

```text
R10.3 | 已提交 `3d92a1d9`、待用户验收 | GPU/Residency/Transient 状态归属与 C13（合同裁定 2026-09-16）
范围：M1/M2b/M2c 落地后的收尾——C13 入口校验、错误保留一致性、真同形收敛、读数拆分与补测；不重做 M1 回收，不新造 lost 语义。
实现：gpu_runtime staging 三处 Create→Write→Copy→清理收敛为一个 helper（repack 求值按需、定点修复）、batch 两段式收敛、`UploadRecord` 三个同值字段删除（ring record 单一来源；`retireToken` 经跨代论证保留双存）；`(void)Fail*` 全部改为 WithRelated 附加；`liveRuntimeAllocationBytes` 只含 allocation 记录、新增 `committedRhiMirrorBytes`（Application 终态记录同步、03g 文档同步）；residency C13 在 `CreateEnvironmentRecord` 校验（含 `maxPrefilterLod`/溢出防护，`UploadCube` 第二道防线与文案）、6-7 组 commit/rollback 收敛为一个模板 helper；pool/physicalize ledger 释放聚合「首错为根+继续释放+上下文可定位」，`Destroy` 日志带 owner/条目数/失败数/首错链；mesh_upload 主错误不被清理错误覆盖且两条清理都尝试；pipeline 健康 token 失败/退订失败有 Error 记录。
验证：gpu_runtime 38/38、residency 24/24、forward pipeline 34/34、mesh_upload 21/21、physicalize 24/24、application 51/51；`check_error_policy`、clang-format、`git diff --check` 通过。独立审查无 P1（4 个 P3 中 3 个已收口：`maxPrefilterLod`/溢出校验、`UploadCube` 文案、`Destroy` 首错上下文；1 个两处同形保留，见 C19）。
缺口：Application 终态无直测（无设备注入接缝，如实记录）；路径级关闭失败计数不可得（`Shutdown` 返回 void）；释放失败记录无重试材料（终态 Error，接受）；GPU 真机门 B5、真实 lost 注入 B6 不变。
```

```text
R10 审查修正 F1–F5 | 未提交（相对 `c51d64d6`）| 2026-09-16 GitHub Request-changes 最小修复
范围：不整批回退；不重写共享历史。F1 归因既有 M2c 终止政策未覆盖的 Open-transaction 回滚，不是声称 R10 首次引入该路径。
F2：`MergeAttempt` 两字段默认初始化（`bcc6380f`）。F3：提交 lambda `[&map, key]`（`3d92a1d9`）。F1：Submit/Abort/Destroy*Record/Shutdown 在销毁已登记 residency 资源前 `AbandonGenerationIfDeviceLost()`，只认 `Device::IsDeviceLost()`，不伪造 token、不把普通失败当 lost。F4：`WaitIdleUnlessAlreadyLost` 仅在后端未 lost 时等待，随后重读；FrameLifecycle DeviceLost 不替代该查询。F5：DXIL envelope 检查 offset≥offsets_end、PartSize 与重叠；保留哈希/name checks。
验证（本会话拆分）：MSVC residency 27/27、application_render_path 54/54、physicalize 24/24；shader pytest 9/9。Mock lost：Abort/析构/Submit 中途失败三条 + Application 已知 lost / WaitIdle 首次发现 / 健康仍等待。GCC/Clang 产品树未建；语法探针 WSL g++ 13.3.0、clang++ 18.1.3、Windows clang++ 22.1.4 通过。真实 Vulkan/D3D12/后端 lost/ASan 未执行。证据 `build/verification/r10-review-fixes/verification_results.txt`。既有 RTX 2060 / validation 5/5 与人工画面检查不冒充本会话复跑。
缺口：linux-gcc/linux-clang 产品目标仍未在本会话构建；真机 lost 仍 B6；C19 cube 尺寸双份镜像未下沉。
```

```text
R10.1 | 已提交 `bcc6380f`、待用户验收 | 波次 A / 帧阶段与数据收敛
收敛（真同形）：删 `activeSerial_`（与 `transactionSerial_` 同值双存）；editor `BuildFrameGraph` 同阶段两个等价 `rhi::FrameResourceContext` 合一次；同阶段一次 `GetPresentationTargetInfo`（去掉 setup 构建的二次查询与二次 extent 读）；`AspectFromExtent` 零回退（Capture 入口已拒绝 0 extent）。保留：`Extract` 的非零+等 output extent 是两个合同；outputSet 每帧重建（输入会变）；Physicalize/Submit/Abort 属不同 phase；capture/pipeline request 不同域。
修复：`AbortFrame` 三处实现（editor、`scene_render_path_adapter`、审查补的 `ProjectManagerRenderPath`）在 `lifecycle->Abort` 失败后不再用过期 serial 推进，保留输入层 invalidate/UI discard 后转 `NotifyDeviceLost` 明确终止；PM `AbortPreparedFrame` 与 `CompletePreparedFrameAbort` 对齐（无 pipeline EndFrame，属路径差异）；`SubmittedUntrackable` 完成证明主体查清——lifecycle slot 停 `SubmittedPending` 且不派发订阅者，pool 条目保持 active、`Lookup` 判 in-use 不复用，真正回收在 owning pipeline `Shutdown`（`WaitIdle`+整代 `Destroy`），无需事务内归还。
记录：pipeline registry `Find` 有生产消费者（`Create`）保留；`Size` 无树内消费者但为扩展形状保留。
验证：`duct_test_render_runtime` 46/46（错误 output id、stale token、重复 EndFrame）；`duct_test_application_render_path` 50/50（adapter 直测、Abort 失败→下一帧 `DeviceLost`）；`duct_test_project_manager_surface_route` 30/30；GPU 整链 2 用例已于 2026-09-16 在 GPU 树真机执行（`duct_test_editor_render_path_startup_failure_gpu` 5/5，夹具补 `CrossWindowDrag` 路由 `7f71a27f`）。
缺口：MockDevice 无 forward physicalize/Execute 先例，纯场景产品链直测停在 GraphBuild/Abort；PM path 无故障注入接缝，失败合同由 scene adapter 直测代表（C18）。
```

```text
R10.2 | 已提交 `bcc6380f`、待用户验收 | 波次 A / FrameGraph 编译与 physicalization
口径统一：`AnalyzeAliasPlan` 跳过无 post-cull 生命周期的 transient，与 `BuildPhysicalizationPlan` 逐字一致；`RequiresTransientPhysicalization` 恢复 live-demand 语义（`ConservativeNoReuse` 注释同步）。
修正：`AliasBarrier.before/after` 注释与实现自洽（均为同组已放置成员；invalid before 是后端可接受形态而不是 physicalize 产物）；sole-occupant group 补 `rejectionReason`（带 RHI 真实拒绝原因）。
验收按模型语义：无依赖图；顺序=声明序+Cull；新增菱形声明序、环由 read-before-write 拒绝、cull-only 图不要求 physicalization、Execute barrier 解析失败不留半批；默认 Forward CompilePlan DebugDump 全文 golden 已锁（现有设施，未新建）。
诊断逐字段核对：`rejectionReason`/`RequiresTransientPhysicalization` 有消费者；`budgetSnapshot`、`PhysicalizeResult::diagnostics`、`CompilePlan::validationErrors` 无 producer/consumer，`AliasHazard` pass 索引无 producer，如实记录（C15）。
alias 语义引用官方文档（Vulkan Memory Aliasing、D3D12 `D3D12_RESOURCE_ALIASING_BARRIER`），不要求改公共合同；Vulkan buffer/AS state barrier 缺口记录给 R11。
验证：`duct_test_frame_graph` 70/70、`duct_test_frame_graph_physicalize` 23/23、`duct_test_render_runtime` 46/46。
缺口：texture/buffer initial-state 白名单差异未去重（状态域不同，保留）；live `ScratchBuffer`/AS 计入 live demand 后由 planner 显式报错（存储未实现，fail-loud 保持）。
```

```text
R10.4 | 已提交 `bcc6380f`、待用户验收 | 波次 A / Pipeline、Shader、Postprocess、Overlay
manifest：反射名漂移修复（名称必须为 shader 标识符，`emissiveTexture` 等）；package 行新增 `artifact_sha256`，格式升 `version|2`（裁定者复裁：10 字段与 `version|1` 不兼容，升版本保持身份诚实），运行时强制哈希校验（不一致 `FileCorrupted`）。
工具：`validate_shaders.py` 锁 (stage,binding,name)、4 个 Material 采样槽与同源 group↔set 一致性；`validate_shaders.py` 侧执行完整 DXIL 容器校验（magic/头/大小/偏移/主版本+manifest 哈希，按官方 `DxilContainerHeader`）；运行时在 Library 强制哈希后仅查 DXBC magic/大小，反汇编/验证器留缺口；新增工具测试含漂移/哈希/DXIL/group↔set 负例。
收敛：6 处 backend→bytecode 映射合为 `shader::ExpectedBytecodeFormatForBackend`；组角色名/编号三轨合为一表。保留：`ui.imgui` 名（外部消费者合同）、push/格式常量、skybox 5 条无 shader 对应资源行、tonemap 的 `TonemapParams` 与 manifest 无 push 行（记录）。
outline：补 device 侧创建/销毁配对证据（mock 计数+断言），帧安全依赖 `EditorRenderPath::Shutdown` 先 drain；无 gpu_runtime retirement token，收敛需越界 `*CreateDesc` 消费者，记录未做。
验证：shader 15/15、d3d12 contract 3/3、forward_pipeline 30/30、grid 6/6、outline 8/8、postprocess 32/32；`validate_shaders.py` 全量通过；工具测试 7/7（新增 group↔set 漂移负例）；archmap 生成物同步。
缺口：真实 GPU 输出与人工画面比较已做（2026-09-16，B5）；名称锁新增同源 group↔set 一致性，manifest 仍无 set 列、跨文件 group 语义与 HLSL/GLSL 拼写未锁（C16）。
```

```text
R08.3 | 已提交、待用户验收 | `954af546` / 日志、时间、内存与反射复核
结论：tickRate `[1,1000] Hz` 收敛为唯一来源（`core/time/fixed_step_accumulator.h` 常量，config 侧派生整型边界）；config Err 与 accumulator 静默 clamp 的差异按裁定保留（行为不变）。`log_ring_buffer` 标注为测试/bench 设施（产品历史归 `recent_log`）。复核并记录：日志类别无重复注册（补最小重复 Init 用例）、`FrameLifecycle::Diagnostics` 无容量与 OutputLogStore 频道增长归 R15、四类反射注册表用途不同不合并、allocator/GPU 计数产品零调用归 R15、swizzle 生成入口与已提交 `.inl` 逐行一致。
验证：定向 66/66；构建、clang-format、`git diff --check` 通过。
缺口：game_loop 无独立运行时测试，tickRate 以数值/顺序等价 + config/time 回归证明，未做真机帧循环。
```

### R00.1 未完义务索引

**仍未完（行为 / 人工门 / 已裁定未施工）**

| 义务 | 唯一合同 | 状态（2026-09-11 对照源码） |
|---|---|---|
| 输入预算与来源约束（实现完成，H11 待人工验收） | [engine-hardening-plan.md](engine-hardening-plan.md) | 2026-10-03：按批准方案施工；Windows/Linux、D3D12 启动、导入与浏览器技术验证通过；刷盘耗时已记录，H3 保留已知限制，H11 待用户签核；未提交 |
| 内存 M1 staging 记录、M2a 启动失败析构序 | [memory-observation-plan.md](memory-observation-plan.md) | M2a 已施工（R06.2）且两条 bind 后失败路径已 GPU 演练（A1）；Application 侧丢弃窗口/ASan 未覆盖；M1 已提交（R15.1 波次 A）；M2b/M2c 合同已补并实施（待用户验收） |
| PM 布局试点 A/B/C | 已施工并提交 | R05.1 |
| Asset Browser 穷尽分发、文件夹编辑归位 | 本计划 R01 | R01.1–R01.4 已落地 |
| Asset Browser 工作区产品面 | 源码已有文件夹、Trash、改名和保存登记 | 产品接线 AB-1～4 已落地 |

**已完成，不重做：** Result 批次；命名空间改名与自我限定收口；全仓词表/baseline 流程（计划已废弃）；命名棘轮工具与跟踪的 agent 日记退出；editor 放置/`ResolveRef` 引用配对（R09.5，[06-resource.md](../architecture/02-systems/06-resource.md)）——放置引用由编辑器会话 lease 持有，会话/工作台关闭与进程退出成对释放；场景替换按裁定保持借用（无打开时加载，R15.3 承接）；`ResolveRef` load-fallback 为调用方配对 `Unload` 合同（单测已配对）。

**纯历史：** 已废弃的全仓命名整改计划已离开 `plans/`；`docs/archive/**`；专题 `plans/evidence/**` 本轮不搬。

### R00.1 模块级范围摘要

first-party：`engine/`（application/camera/core/ecs/jobs/networking/platform/rendering/replication/resource/scene/serialization/tools/ui）、`editor-app/`、`runtime-app/`、`labs/` 五个 opt-in、`tests/`、`tools/`、`cmake/`、`docs/` 七类、`resources/` `shaders/` `config/`。第三方与生成输出只查接入：`extern/`、vcpkg、generated icon/atlas、`build/`。完整目录枚举在忽略的 `build/verification/r00-1/scope.md`，不另建治理设施。

后续每条施工记录格式：

```text
R01.1 | 已验收 | actual HEAD / 对应diff
删除的维护障碍：新增Intent不会静默成功。
保留合同：C-2动作交还composition、非法动作Err、modal归属不变。
验证：实际目标/过滤器/非零数量/结果；未运行项明确列出。
阅读：主要入口与实现位置。
缺口：无；或具体阻塞与负责裁定的人/任务。
```

## 7.2 跨会话恢复顺序

读取本文件的进度和当前包；确认当前实际HEAD/diff；读取已改变的源码与该包相关专题，复用未改变的已裁定事实；检查上次验证对应的配置与产物；只补未完成的必要工作。不得因为压缩上下文又重开全仓审计、Result迁移或旧命名计划。

如果当前源码已经解决本包问题，核对消费者和证明后记“已由其他变更解决/复核通过”，不为了本计划再重做一次。其他会话在同文件施工时先协调责任，不stash/覆盖/撤销他们的工作。

## 7.3 最终模块覆盖表

下表是必须闭合的**范围**，不是本次已完成审计状态。R00.1/R17.3按实际树补齐新目录。每一行最终写“已整理并验证/有理由保留/阻塞/未完成”，附短理由与证据；不要求逐函数建立永久表。

| 范围 | 对应主线 | 不能遗漏的子面 |
|---|---|---|
| editor-app bootstrap/startup/manager | R01、R05、R06 | PM对话框/扫描/启动失败/设置 |
| editor-app product/workbench/workspace/render | R01～R06、R10、R12 | document/command/viewport、编辑权限、frame提交 |
| engine/application | R06、R10、R12 | main/aux事件、启动、帧事务、退出 |
| engine/core | R08 | error、identity/hash、IO/config、log/memory/profiler、math/time/reflection逐域 |
| engine/jobs | R08、R15 | submit/wait/pump/shutdown、slots与异常 |
| engine/ecs | R09 | World、ECB、scheduler、simulation、各registry |
| engine/scene + camera | R09 | hierarchy、dirty、快照、serializer、数值与稳定身份 |
| engine/serialization | R09 | schema、reader/writer、reflection、unknown/compat |
| engine/resource | R07、R15 | asset注册、引用、load/queue、资源格式 |
| rendering/rhi/rhi_dispatch | R11 | 描述/句柄、选择、呈现、失败 |
| rendering/vulkan/d3d12 | R11 | native资源、copy/draw、descriptor/pipeline、同步/退休 |
| rendering/frame_graph/render_core/render_runtime | R10 | compile/physicalize、帧/数据有效期 |
| rendering/gpu_runtime/residency/transient | R10、R15 | allocation/upload/ticket/retire、计数与capacity |
| rendering/scene_renderer/pipelines/postprocess/overlays/shader_system/gpu_upload/render_assets | R10 | 默认产品consumer、shader格式、pass生命周期 |
| engine/platform | R12、R15 | SDL/Win32、event/input、dialogs、startup_presentation冻结 |
| engine/ui | R05、R09 | DGUI/backend、theme/runtime、widgets/surfaces/framework/documents/tools |
| engine/tools | R05、R07、R09 | editor-project等实际职责，不从目录名推断生产地位 |
| engine/networking/replication | R13 | packets/schema/id map/pilot系统 |
| tools生产工具/生成器/治理 | R07、R14、R16 | importer/database/manifest与CI/archmap/脚本不同责任 |
| runtime-app / labs | R14 | 当前每个注册入口、opt-in与隔离 |
| tests / cmake / .github | R16 | compile/unit/integration/benchmark、shared/support、discovery与配置 |
| resources / shaders / config / extern接入 | R14、R10 | 来源、生成、许可、staging和依赖；第三方不手工清理 |
| 根配置 / agent入口 / docs | R00、R17 | IDE/MCP实际用途、当前/历史分层、未完义务 |

## 7.4 最终完成条件

必须同时满足：所有first-party领域得到明确处置；已确认的重要正确性风险已修复并证明或明确未完成；现有用户行为、格式、身份、平台支持不被暗改；当前声明通过的测试与实际源码/配置相符；六道集成门无被隐藏的缺口；维护阅读实验能顺读；当前规则与活跃专题只有唯一来源。

有未完成风险可以交付阶段成果，但不能称“全仓清干净”。相反，一个模块经过真实审查后有理由保留原结构，完全可以算覆盖完成。**彻底清理的单位是职责和行为，不是删除量。**

## 7.5 清完后如何防复发

普通feature开发沿本次验收过的生产样板，不写另一份反Slop宏大规范。每次review只追问：这个新增状态谁负责；这个抽象当前服务谁；新增失败怎么结束；是否让同一个行为需要多处接线；原测试能否说明行为。遇到基础能力不够用，就在真实管理处补齐，不让每个调用者继续绕行。

反复出现同一种摩擦时，修代码或合同；不要只追加一条禁止事项。每个阶段完成后删除已经被实际代码取代的临时清单/桥接入口，保留必要兼容合同和最少历史依据。

### R15 / R17 与遗留项收口执行（2026-09-20～21）

用户已批准整体修正：以维护完整行为所需的状态、入口和同步点为验收依据，不按行数或类型数量整改。基线 `19636cda`；保留人工签收、当前交付 SHA 的 hosted 结果及 Vulkan 原生 device-lost 认证的独立完成条件。

执行顺序：Asset Browser Session 替换二次命令协议和跨帧编辑交接；residency 指标单一来源及 Sampler 有界异步写出；Scheduler / cube 校验 / FrameGraph 诊断 / replication 准入；UI 门禁校准与死入口清理；共享测试装配及集中平台验证。各项完成证据回写本节和下表，不另建平行登记。

实现已提交为 `fe33909c`，提交后自审与修正记录见下方；人工、hosted 与原生 fault 认证边界见 §7.6：

- Browser：`AssetBrowserSession` 直接消费 typed intents，统一 F2/菜单命令、改名、路径表单和回执等待。删除 dispatcher、name-edit helper 和 CompositionAction。Surface 负责绘制、窗口服务与整帧提交；ProjectAssets 继续负责实际事务。新建文件夹后再改名的用例发现并修正回执 kind 未切换导致的选中丢失；创建提交帧取消后，回执使用同一导航实现重新揭示父目录，让已提交操作仍能完成命名。
- Residency：`render::ResidencyMetrics` 是 Manager/Forward/Runtime 的同一份值合同，当前占用与累计计数分开。删除候选专用 pressure API/counter；保留 GPU Runtime 的不同压力诊断。Sampler 内单一写线程和 600 槽队列替代 owner 线程写盘，屏障测试覆盖阻塞、溢出、顺序和计数；析构排空由文件与 summary 用例覆盖。
- 基础合同：Scheduler 在 ECB 成功收尾后按注册顺序聚合 LastError；SimulationDomain 不再另存系统列表。resource 提供共用 cube 校验；BuildSchema 拒绝不可写 replicated property；FrameGraph 删除无出口诊断，失败 DebugDump 使用实际 physicalization 分组。
- UI：逐项裁定基线 41 个命中（下方详表）；native-style 操作归位；删除无产品消费者的 DialogButtonRow/WidgetAction 家族；ToolRail 使用半开区间；CommandMenu 保留 popup 内输入查询。两个 checker 共用窄范围授权数据，UI checker 已作为手动 CI 的独立步骤。
- 测试：ForwardGpuScene 统一两后端 Forward 场景装配、预算输入与清理；同合同的空 render path、scene document/context、TempDir 和 scoped 环境变量恢复合并。命令序列记录器与有失败行为的 PostprocessCommandList 保留不同合同。CMake 直接拒绝重复链接 duct_test_shared，负例 configure 已验证。
- 补证：增加事务 move/借用/重复终结用例、三种真实产品 path 的共同 early-abort/bind 拒绝合同、真实 Application 最小化/浮窗循环，以及双后端 tracking failure 与 D3D12 原生 RemoveDevice。后两类已在 GPU 树通过，见下方证据。事务和后端测试仅授权精确测试文件/私有头配对，未开放 Application 内部或通用故障 API。

本轮补证发现的生产缺口：主窗最小化事件未发布零尺寸，D3D12 在双窗最小化后继续出帧；修正在现有 WindowResizeCoalescer，保留浮窗独立呈现，覆盖最小化后的陈旧 resize/DPI 事件及同泵 restore。没有新增循环管理者。

维护场景复核：改 rename 工作流进入 Session；加 residency 运行时指标只改 render_core 定义（应用 optional 输出仍需显式选择）；增加 Forward GPU 场景复用现有装配，不复制初始化和清理。

集中验证记录：

- Windows 日常：完整构建通过；CTest 4345 项中 4340 通过、5 skip，零失败。5 项均因当前进程缺创建符号链接权限而跳过；默认树另有 129 个 GPU 用例 Disabled，未计为执行通过。日志 `build/watchdog-logs/20260921-001903-with_msvc_env.out.log`（构建）、`20260921-010750-with_msvc_env.out.log`（CTest）。最后的窗口夹具能力判断已单独增量构建，Windows 四例 4/4 通过且无 skip，日志 `20260921-011545-with_msvc_env.out.log`。
- Windows GPU：57 个不同用例已分批取得通过证据。`build/watchdog-logs/20260920-233357-with_msvc_env.out.log` 中有 38 个本轮后续修改未影响的通过项；修正回归失败并准备 manifest 指定、SHA-256 核对的模型资产后，`20260921-001521-with_msvc_env.out.log` 的其余 19/19 通过、无 skip。覆盖双后端 Forward/压力保护、真实模型、三产品 path、Application 最小化/浮窗、受控 device loss 和 D3D12 原生移除。不是单次全矩阵 57/57 的声明。
- Linux GCC / Clang：两组七阶段均通过，各自 unit 4174 项中 4141 通过、33 skip；integration 26/26 通过。33 项都是当前窗口系统缺 Required multi-viewport 能力，不能记为已执行覆盖。日志 `build/watchdog-logs/20260921-002208-run_wsl_linux_verification.out.log`（GCC）、`20260921-003025-run_wsl_linux_verification.out.log`（Clang）。
- Headless ASan / UBSan / LSan：七阶段通过，unit 3968/3968、integration 26/26，无 skip 或 sanitizer 错误。运行环境为 `SDL_VIDEODRIVER=dummy`，未关闭泄漏检测、未添加 suppression。`sdl3_event_converter`、`imgui_viewport_backend`、`application_resource_root`、`editor_product_ui_host` 四个目标按既有门禁排除，不计入 sanitizer 覆盖。日志 `build/watchdog-logs/20260921-004345-run_wsl_linux_verification.out.log`。
- 工具：`pytest tools/archmap/tests tools/tests -q` 230/230；含 UI/include 正反例 79 项。CMake 重复链接负例按预期拒绝，记录在 `build/verification/r15-r17/cmake-duplicate-link/result.txt`。
- 静态：clang-format 22.1.4 检查 1640 个文件；error-policy 1151 个生产文件；include checker 1646 个源文件；UI checker 和 `git diff --check` 通过。
- 架构：`archmap check`、`generate` 已通过。提交前 `check --generated` 的三项失败均是生成文件尚未提交，无内容过期项；`fe33909c` 提交后该门禁已通过（`archmap: clean`）。
- 早期定向子集：Browser/metrics/Sampler/Forward/Runtime 402/402；Scheduler/schema/cube/FrameGraph 187/187；UI 408/408。后加用例以本轮集中结果为准，不由这些数字代验。

验证期间的环境处置：多树同时链接导致内存与磁盘队列竞争，停止本任务的日常构建后按单并发恢复；未改构建 preset。GCC 发现旧测试中 `if` 包住 ASSERT 宏缺花括号，已修正。WSL X11 缺 Required multi-viewport 能力；输入夹具仅对该精确能力拒绝报告 skip，其余初始化错误仍失败。窗口 skip 与 headless 排除均不算已覆盖。

提交后自审（2026-09-21，相对实现提交 `fe33909c`，不是独立审查）：

- **P2 / 中，已修：Sampler 退出竞态。** 写线程先读空队列，再观察停止标志时，可能漏掉两次读取之间提交的末批样本。改为先 acquire 读取停止标志，再读取已发布队列末尾，保留唤醒计数协议。此项由线程读写顺序审查发现，未声称用时序测试稳定复现。
- **P2 / 中，已修：schema 缺失写入 accessor 仍获准入。** `CanWrite()` 只表达 Hidden/ReadOnly 限制，不能证明 accessor 存在。BuildSchema 现在同时要求 offset 写入或非空 callback setter；保留有效 callback，不扩反射公共合同或世界回滚。新增负例在修正前对 None、无 setter 的 Callback 均复现错误放行，日志 `build/watchdog-logs/20260921-013001-with_msvc_env.out.log`。
- 修正验证：Sampler Windows 11/11，日志 `20260921-012706-with_msvc_env.out.log`；Linux ASan/UBSan/LSan 11/11，无 sanitizer 报告，日志 `20260921-012816-wsl.out.log`。Replication 的 schema、capture/apply、system 三个重建目标 26/26，包含有效 callback 正例及上述负例，日志 `20260921-013133-with_msvc_env.out.log`。变更 C++ 的 clang-format、error-policy、diff check 通过。此前全量矩阵为实现提交的证据，这两项修正使用受影响目标补验，不宣称又跑了一次全量矩阵。
- 复查覆盖 Browser 的命令/帧候选/回执接线、指标消费者、Scheduler 错误优先级、cube 校验、physicalization 诊断、UI 门禁授权与共享 GPU 夹具清理。未发现其他可执行问题；不据此关闭人工、hosted 和 Vulkan 原生 fault 缺口。

## 7.6 未决摩擦登记（集中处理入口）

状态以本节及上方本轮执行记录为准；旧批次的测试数字保留历史含义，不自动成为当前 diff 的证据。

**A. 真机交互与视觉签收**

2026-09-21 按用户授权，由 agent 使用 Computer Use 操作正式 Editor，单独记录可观测交互，不代签用户的视觉与手感裁决。受测基点 `7c614016`，先增量重建 `duct_editor`；Windows 10 Pro 19045、RTX 2060、Vulkan validation、100% 应用缩放。只使用 `build/verification/r15-r17/interactive/My Project` 临时项目，未打开或修改原有 `DuctTest2`。原始截图与 `editor-run.log` 位于同一忽略目录。

| 本次实测 | 结果与边界 |
|---|---|
| PM → Workspace | 原生目录选择器打开、Esc 取消、New Project 创建 Empty Project、切入正式 Workspace 成功。 |
| Browser 文件夹 | Add → New Folder 自动揭示并选中；内容网格内 Enter 提交、F2 进入、编辑后 Esc 取消、右键 Rename；树与内容区镜像草稿。重名 `Scenes` 与非法名 `bad/name` 被拒绝，继续编辑与取消可用，原目录保留。复验时来源树 F2 → `AcceptanceFolder` → Enter 成功并揭示新目录。 |
| Browser 资产 | 原生 Import 成功导入隔离的最小 glTF；列表 F2 改为 `RenamedTriangle` 后 `.gltf` 与 `.ductmeta` 同步保留；菜单 Delete → 产品确认 → Trash → Restore → 产品确认后回到原目录并选中。Trash 内仅有 Restore，Add/Import 禁用。 |
| 导航与呈现 | 内容区网格/列表切换、双击进入 Scenes、Trash 与源目录间跳转可用。从 Content 搜索 `Renamed` 命中 Scenes 子目录资产；网格 F2 输入 `RenamedTriangleCase.GLTF` 后落盘为 `RenamedTriangleCase.gltf`，未重复扩展名；资产仍选中时把焦点移到搜索框，F2 不启动改名。滚动、点走与全部焦点组合未穷举。 |
| Unicode | `Acceptance测试` 正确写入文件系统，原生对话框可读；产品 UI 显示 `Acceptance??`。现行 `imgui-backend.md` 明确默认 Latin coverage、lab 中文子集不等于产品 fallback，故保留产品中文显示缺口；Unicode 注入不算 IME 组合证明。 |
| 主窗最小化/恢复/退出 | Sky 点击最小化，OS `IsIconic` 确认为 true，进程仍响应；恢复后 Browser 状态保留。正常关闭退出码 0；日志报告 GPU healthy、live/retiring allocations、staging、tickets、descriptors 均归零。未由此推断浮窗节奏、忙循环或系统关机行为。 |
| 150% 应用缩放 | 发现顶部 `Main.ductscene` 与 Help 标签重叠。局部修正按实际菜单文字与 Project 区之间的空间限制标题位置并裁剪，保留有空间时的窗口居中；删除固定 360 宽的重叠区域，不增加 helper/owner。遵守控件目录 Command Menu 的现有字号、间距与 Window 芯片合同。重建后相同 1591×1020 窗口内 150% 标题不重叠，恢复 100% 后仍居中；截图 `title-fixed-150.png` / `title-fixed-100.png`。应用缩放不是跨显示器 DPI 证明。 |
| 原生对话框关闭 | 工具条 Import 打开后，Alt+F4 关闭原生对话框，产品反馈 `Asset import cancelled.`；主窗继续可操作。没有据此宣称验证了 pending 时强制关闭主窗的生命周期。 |
| Computer Use 限制 | Sky 截图在本机返回 `SetIsBorderRequired … 0x80004002`；使用只读截图观察，输入仍走 Sky。附属原生对话框点击校验失败后改用可观察的键盘操作完成。正式拖出要求在主窗外释放；Sky 拒绝窗外终点 `point (1680, 180) is outside window bounds …1591×1011`，因此 agent 未完成拖出释放及依赖浮窗的交互。随后用户亲测 `afc016e4` 确认无法拖出浮窗，现记为实际产品失败，不能继续只记工具限制。 |

此次补修验证：`duct_editor`、`duct_test_editor_app_services` 增量构建通过（`build/watchdog-logs/20260921-020201-with_msvc_env.out.log`）；经仓库 CTest runtime wrapper 执行 ProductLayout / MainMenu / ViewportController 10/10（`20260921-020511-with_msvc_env.out.log`），没有把直接运行 exe 的缺 DLL 或空过滤结果计为通过。clang-format 22.1.4、UI architecture、error-policy、diff check 通过。重建产物 SHA-256 为 `630C98CA2AC66B896BD210743A8239045FE9F1CE03B866C99B40308EE2B2FF35`；`editor-fixed.log` 无 Error/Critical/VUID，正常退出时 GPU 收尾计数归零。两次会话均已正常关闭；用户 editor settings 与 recent-project index 已恢复为测试前备份并核对 hash。只做本次局部修复的相关补验，不重述先前全量矩阵为新一轮通过。

用户浮窗失败的后续修正：捕获事件把来源主窗写成 hovered viewport，而有序输入批次跳过实时坐标时也错误跳过了物理悬停身份。现由既有 backend 逐帧发布真实悬停身份，保留排队坐标；不在 Workspace 增加判断副本或 owner。新增完整 backend 用例在修复前确认窗外释放仍得到主窗 ID（`20260921-022108-with_msvc_env.out.log`）；同次另一用例因夹具漏调用 `UpdateAfterRender` 断言中止，补正后重跑，不作为产品失败证据。修复后 backend/input 58/58、Workspace 161/161（`20260921-022309-with_msvc_env.out.log` / `20260921-022332-with_msvc_env.out.log`），覆盖捕获源与实际悬停窗口不同、窗外释放、原坐标保留及既有拖拽提交/取消。四个相关目标增量构建、clang-format、UI architecture、error-policy 与 diff check 通过；新 Editor SHA-256 为 `5B9B370A0BDA3297A486B1D31F43CA1FD2DD430BAFB1E4DF4D9FCF9101BAC099`。用户随后明确确认拖出恢复（`45dc2c55`）；其余浮窗/DPI 人工矩阵没有因此标为通过。

用户反馈的三个视觉问题继续在此登记（2026-09-21）：

- **Tab / Tab group 拖影抖动：已修正可复现的移动回执冲突。** 同一预览窗由 UI 帧定位，随后
  `WindowMoved` 又被解释成 OS 主动移动，ImGui 因而覆盖下一帧 `SetNextWindowPos`。在既有
  viewport 后端忽略 NoInputs 预览窗的移动回执；普通窗口移动、物理悬停身份、排队坐标、透明
  framebuffer 与呈现/退休协议保留。连续移动回归在修复前稳定失败（期望 x=100，实际仍为 80），
  修复后 backend/input 59/59（`build/watchdog-logs/20260921-025135-with_msvc_env.out.log`）。
- **Browser 信息浮层：已替换底栏，用户确认可用。** 用户否定了双行装饰和随后仍近似实心栏
  的呈现。当前在内容绘制后叠加按文字宽度收紧的 28px 圆角半透明浮层，不先垫不透明底色，
  不画描边/分隔线/图标，不预留底栏高度；操作反馈和诊断优先，平时显示所选资产路径。
  沿用现有内容区裁切和颜色/文字能力，没有新增 owner、状态或通用控件。前轮测试暴露空 `string_view`
  传给原生文字测量会崩溃；修正放在 `Canvas::MeasureText`，保留字体与帧校验，调用方不用各自
  兜底。DGUI 与指针预览合同 138/138（`20260921-025615-with_msvc_env.out.log`）。浮层版本的
  surface / Editor 构建通过（`20260921-032616-with_msvc_env.out.log`、
  `20260921-032749-with_msvc_env.out.log`），Browser 53/53（`20260921-032719-with_msvc_env.out.log`），
  包括选择不改变内容滚动范围、窄宽度反馈与路径。clang-format、UI architecture、error-policy 和
  diff 检查通过。新版已实际启动（`interactive/editor-info-overlay.log`），SHA-256 为
  `0BD8B831575F446E3C5CA898A617A806264E7F0D8B38469E3FF056AEE12C694A`；用户随后确认此版浮层可用，
  不代表其余 DPI、主题及浮窗人工矩阵一并通过。
  先前直接运行测试 exe 缺少 DLL 搜索路径，已回到模块 CTest 的既有 runtime launcher。
- **首次显示的圆角边框小角：未解决。** 原生窗口检查确认隐藏创建、首次 Show、最大化还原时
  region 都排除四角，边界与 client 尺寸一致（`20260921-024537-with_msvc_env.out.log`）。这只能排除
  简单的 region 缺失，不能证明 DWM / GPU 首次呈现无边框残影；本批没有加入猜测性的重刷补丁。
  本轮用实际 Vulkan Editor 对比：主窗最大化还原前后 region、client origin 和尺寸相同，小三角
  却随 DWM non-client rendering 状态变化消失。删除命中数据提交时的无效 DWM 重配置后，新启动
  主窗仍有小三角（`interactive/chrome-fixed-corners.png`），因此不记为修复。未强制关闭系统阴影、
  重建窗口或增加首帧重刷机制；按用户的成本上限保留此项。当前 Computer Use 的拖拽终点被限制
  在主窗内，未完成新版浮窗外拖复验；这不是产品拖拽失败证据。用户随后按 Esc 停止桌面接管，
  此后只完成代码与文档工作。

本轮维护性复查（2026-09-21）已修正两个实际问题并简化一处重复：

- 空文本修复此前只覆盖 `Canvas::MeasureText`，菜单和 Project Manager 使用的独立测量入口仍会
  崩溃。现在两入口共用文件内的原生测量实现，保留各自的帧/窗口/字体校验。补入既有空文本回归，
  修复前稳定触发 `0xc0000005`（`20260921-034220-with_msvc_env.out.log`），修复后通过。
- 命中数据提交/清除不再重配 DWM，删除 frame 函数未使用的 provider 参数；主窗和浮窗继续共用
  平台边框能力，没有新增 owner 或同步状态。此项是职责修正，不冒充上述小三角的视觉修复。
- 信息浮层直接复用已测量的宽高和既有裁切，移除重复测量及嵌套裁切；接受的外观、滚动范围、
  反馈优先级和输入归属保持不变。

六个受影响测试目标及 Editor 增量构建通过（`20260921-034438-with_msvc_env.out.log`、
`20260921-034542-with_msvc_env.out.log`）。DGUI 134/134、Browser/PM 145/145、菜单/浮窗标题栏
15/15、SDL platform 137/137、viewport/input 59/59，共 490/490；对应日志分别为
`20260921-034607-with_msvc_env.out.log`、`20260921-034609-with_msvc_env.out.log`、
`20260921-034611-with_msvc_env.out.log`、`20260921-034606-with_msvc_env.out.log`、
`20260921-034644-with_msvc_env.out.log`，均在 `build/watchdog-logs/`。clang-format、UI architecture、
error-policy 和 diff check 通过。
新 Editor SHA-256 为 `BD11487C01A50704B256B18A7137F9610628E78291576B18B4F3D2A8E07D7489`，
已实际启动核对主窗（`interactive/editor-maintainability-review.log`）。本轮未改渲染/退休合同，
没有据此追加或宣称 GPU 全矩阵、Linux、hosted、完整人工验收完成。

提交 `a0c480a5` 后自查补正一处裁切边界：移除嵌套裁切时保留浮层自身的矩形，防止多行诊断
越出固定高度底色；继续复用已测量的尺寸。surface 重建通过（`20260921-035238-with_msvc_env.out.log`），
Browser 53/53（`20260921-035309-with_msvc_env.out.log`），格式、UI architecture 和 diff check 通过。
用户退出 Editor 后，最终程序重链通过（`20260921-035440-with_msvc_env.out.log`）；未重新启动或
恢复桌面接管，边角结论仍以上述实际复现为准。

2026-09-21 用户报告 dock 容量限制和截图时退出后的修正（基点 `5c921cc1`）：

- 退出日志在 `interactive/editor-user-floating-reopen.log:138` 明确记录
  `SDL_CaptureMouse(true) failed: No window has focus`；这是未分类的正常失焦条件进入错误退出，
  不是本轮已证实的 GPU crash。SDL capture 现在在调用前及失败后检查 keyboard focus；真实平台错误
  仍返回。窗口焦点 receipt 保留来源，应用焦点在平台事件泵后的有序交付边界判断，内部窗口交接不
  提前清空拖动。DGUI 显式报告指针有效性，产品在失焦或按键区间结束时取消手势、候选和拖影。
- dock 先完成移出/移入后的拓扑，再测量与分配；删除 EqualPaneSplit 及专用祖先等分补偿协议。
  50/50 仅为偏好，主窗和各浮窗独立采用 usable / emergency minimum；方向和 scope 不替换。
  浮窗紧凑下限仍放不下时，可在 monitor work area 内扩至最小足够尺寸；hover 不改窗口，提交后由
  既有 FloatingToolWindows 经 DGUI/backend 请求一次 placement，并防止旧帧回写覆盖请求。
  超出原生窗口的候选使用现有无输入桌面预览；Tab 插入线只绘制已准备的落点。
- 同合同的浮窗测试装配进入既有 workspace fixture，没有新增生产 owner、持久字段或窗口后端。
  Windows 受影响目标验证：Workspace 164、product projection 26、widgets 107、DGUI 134、DGUI dock
  contracts 52、SDL 138、ImGui input 20、viewport backend 40，共 681 项通过。覆盖 340×446 浮窗四向
  拆分、404px 最小横向扩容、屏幕边界、取消不改尺寸、预览与提交一致、尺寸请求/平台同步、失焦取消
  与恢复不重放。日志在 `build/verification/dock-*.log`，构建使用唯一 Windows 日常树。
- 摩擦/缺口：标准 UI checker 递归扫描进忽略的 `.kilo/worktrees/checker-emmental`，产生 50 条该
  checkout 的路径归属误报；仅排除这个外部 checkout 后，本工作树同一 checker 为零违规。未改其规则
  或其他任务文件。clang-format、error-policy、archmap check/generate/check --generated、13 项 archmap
  测试及 diff check 通过。Linux、hosted、GPU 全矩阵和本轮最终鼠标手感/跨 DPI 人工验收没有据此标绿。

提交 `0e65615b` 后自查补齐 Tab 合并的扩容预览：中心落点和 Tab 栏插入都复用已求解的 Candidate
几何；仅尺寸发生变化时显示，正常 Tab 合并保持既有呈现。新增两入口验证并重跑 Workspace
165/165、product projection 26/26；本轮受影响 C++ 回归合计 682 项。最终 Editor 重建通过
（`build/watchdog-logs/20260921-234934-with_msvc_env.out.log`），SHA-256 为
`FD6429FA0C68362A5D1B77EAE62D8A3DBB43DA864CA09DE691D7F0D65999B942`。
这是提交后自查，未另行委派独立审查；未恢复用户此前停止的桌面接管。

前轮历史证据保留：构建 `duct_editor`、Browser/DGUI/viewport/platform 相关目标通过；Browser 51/51 加新增窄栏
反馈用例 1/1（`20260921-025844-with_msvc_env.out.log`、`20260921-030059-with_msvc_env.out.log`），
加上述后端 59、DGUI 138 与 region 1，共 250 项相关检查通过。clang-format 22.1.4、UI architecture、
error-policy、diff check 通过。Editor 产物 SHA-256 为
`908F7B56C800CD68287143ABC6312130DD83DDE79812B6ABCBB5AE7702B84CAB`。
构建沿用 Windows runtime dependency 扫描对 `HvsiFileTrust.dll` / `PdmUtilities.dll` 的未解析提示；
该产物随后已实际启动；当前信息浮层的构建证据见上。没有因只改 UI 定位/文字测量而
重跑 RHI GPU 矩阵。圆角本轮另建 `Corner Capture` 临时项目复现首次显示；截图被其他窗口遮挡，
不能作为圆角像素证据。Computer Use 再次收到物理 Esc 后停止桌面操作，未完成最大化还原对比，
也未加入平台补丁。用户随后关闭两个测试 Editor，浮层新版重建后只打开 My Project，不再打开
旧版圆角对照程序。

另保留一条待复现证据：旧交互日志 `interactive/editor-floating-fixed.log:193` 出现一次 pointer
preview 非正矩形导致的 recoverable frame abort。尚未证明其触发条件，也未将它等同于连续抖动。
人工签收、跨 DPI、当前 SHA hosted 结果及原生 Vulkan fault 认证继续独立保留。

| 登记项 | 一次真机验收中的动作与判断 |
|---|---|
| A1、A6、C41 人工部分 | 在侧栏、内容区网格和列表分别用 F2/右键开始文件夹和资产改名；Enter/Esc/点走、非法名/重名、同后缀大小写、跨文件夹树选择、Trash、搜索后命中及 Refresh 滚动。确认另一呈现镜像草稿；只导航时 F2 改当前夹的手感仍由用户签。 |
| A2、A3、A5 | 从 PM 进入 workspace，检查 PM 布局、主题、工具条色彩与三包交互；历史自动结果不代替视觉签收。 |
| A4、B7、B9 人工部分 | 真机跨 DPI 屏幕、拖出并释放浮窗、IME 组合、原生对话框成功/取消/关窗 pending、主窗最小化且浮窗可见、所有窗口最小化及退出，以及系统关机时的静默保存。检查节奏和保存行为；自动循环用例不签体验。aux 原生创建失败仍只有 budget/target 失败代理，无直接注入证明。 |

**B. 补证与独立限制**

| 登记项 | 本轮裁定与证据边界 |
|---|---|
| B1、B2 | 已补 RuntimeContract 服务借用和 move、事务 move/赋值/单次 Run 与重复终结拒绝。紧急析构 fail-fast 仅编程错误可达，仍不声称有直接 death-test；既有 Editor 创建失败在真实 Application 中验证成员析构顺序。 |
| B3 | 新增两后端 Application::Run 真窗口用例：主窗最小化仍有浮窗呈现，双窗最小化后继续循环并退出；OS 实测等待下限仅证明该次没有忙循环，不承诺精确帧率。回归发现并修正 WindowResizeCoalescer 在最小化时未发布零尺寸、D3D12 继续出帧的缺口；既有 coalescer 管理该状态，恢复时重新同步实际尺寸。结果见集中验证记录。 |
| B4 | 现有 WriteSession 阶段观察接缝覆盖 JournalPrepared、DirectoryRelocated、FilePublished、CommitMarked 的中断后重开恢复；这是四阶段中断证明，不冒充每个文件系统调用返回失败的直接覆盖。OS 锁会同时破坏恢复，不能算单阶段故障证明；不新增完整文件系统接口。 |
| B5、B9 GPU 部分 | 保留 2026-09-19 三目标 15/15 历史记录；本轮相关矩阵集中重跑，结果写上方执行记录。 |
| B6 | 用户已批准“双后端受控 tracking failure + D3D12 原生 RemoveDevice”。测试进入真实后端排空/通知/拒绝后续资源请求路径；D3D12 由生产 WaitIdle 观察原生移除。Vulkan 原生 GPU fault 仍属专项认证缺口，普通返回值注入不等价。 |
| B8 | 已知远端旧手动 CI 有失败记录，当前交付 SHA 尚无成功 run URL。用户已授权本地提交；尚未推送、未触发工作流。后续在获准推送/触发后记录实际 SHA、URL、结论及失败项。 |
| C9 | 保留 registry/命令接缝，不加 RemoveSingleton/faults 注册表。`PlaceMeshFailureReleasesPreparedPlacementReferences` 破坏 sceneWorld 前置条件后验证引用释放；缺必要单例、无效 handle 等同样归前置条件破坏，不能算 OS 或资源运行时故障；SetTag 内部 AddComponent 极端失败的间接覆盖仍不是直接覆盖。 |
| C18 | 三条产品 path 保留实际职责；同一 early-abort/bind 拒绝合同直接用于真实 scene、editor、PM；prepared abort 的失败聚合仍由 application 共享接缝覆盖。PM/Editor concrete lifecycle 内部损坏的直接注入未增加，不能宣称全分支直接覆盖。 |
| C4、C5、C20、C26、C35–C37 | Windows daily、Linux GCC/Clang、shader、headless ASan/LSan 分项报告；WSL 脚本已独立汇总 unit/integration，不再因 unit 红项掩盖后续结果。CTest 经 with_msvc_env 使用匹配工具链。headless 排除四个窗口目标，真实窗口和 hosted 结果另记。 |

**C. 本轮修正（已实施，验证见本轮记录）**

| 登记项 | 最终处置 |
|---|---|
| C1、C28 | 基线 41 条逐项裁定；现行 UI/include checker 共用 native 授权数据，正反例齐备；UI 独立 CI 步骤，workflow_dispatch 政策不变。 |
| C10 | Scheduler 统一聚合 LastError，ECB 失败优先；删除 SimulationDomain 系统副本。mainThreadOnly 保留未来并行语义，当前所有系统顺序执行。 |
| C15 | 删除无生产者或无出口的诊断字段；DebugDump 读取实际 physicalization 的 alias 拒绝信息。transient budget 0 表示未配置专属限额。 |
| C19 | 环境 cube 校验归 resource；加载与 residency 两入口共用算法，保留各自必要准入。 |
| C21 | ToolRail 共享边使用 ContainsPoint 半开区间；CommandMenu 的输入查询在 popup scope 内，有实际窗口边界，保留。 |
| C23 | BuildSchema 提前拒绝不可写 replicated property；packet-level 原子性边界不扩成世界回滚。 |
| C29 | 合并空 render path、scene document/context、TempDir、scoped 环境变量恢复。生命周期记录器、平台对象、专用失败行为保留；后处理替身命名为 PostprocessCommandList，区别于命令序列 recorder。 |
| C30 | duct_add_gtest 在 CMake 配置时拒绝显式重复链接 duct_test_shared；真实仓库配置与专门负例均检查。 |
| C38 | 现有 Sampler 内有界异步写出；600 槽满丢新样本，单写端保持次序与轮转，析构排空/join/summary。不新增日志框架。 |
| C39 | tests/shared/rendering/ForwardGpuScene 复用 Forward 场景装配；CreateOptions 传入真实 pressure provider；两后端测试正文保留场景和断言。 |
| C40 | 指定 asset importer 文件按 pinned clang-format 修正；无格式豁免。 |
| C41 自动部分 | F2/Menu 走 Session::QueuePaneAction，再由 Apply 处理 typed intents；直接测试提交/取消/两处呈现，composition 既有测试核对接线。Surface 不另造大型夹具。 |

**D. 保留的区别与限制**

- C11：线格式跳过宽度和解码内存宽度不同，保留两种语义及一致性测试，不合并成模糊 width。
- C14：vector 高水位容量保留；无观测依据不加每帧 shrink。
- C16：保留当前 shader manifest/GLSL 名称合同；真实多 set/权威源改变再按格式版本迁移。
- C27：仍有消费者的 debug/release 继承基与 profiling preset 保留；旧 build/debug 目录清理不混入整改。
- LoadQueue planned 接线、WriteSourceMeta 的真实测试消费者、WorkspaceIntentAccumulator 合并顺序、labs close origin、迟到 SDL 事件 WARN、无 fsync/断电保证，均保留原裁定。不得因收口重新引入 planned 产品能力。

**E. 已完成登记（移出活动欠账）**

| 登记项 | 当前核对及保留限制 |
|---|---|
| C2 | 保留 Windows 无 LSan；headless 泄漏门已由 run_wsl_linux_verification.ps1 接线，四个窗口目标明确排除。 |
| C3 | 既有 MSVC/GPU 树已恢复；本轮沿 canonical preset 增量构建，不重建无关旧树。 |
| C6 | 历史环境故障已由用户卸载软件解决；本轮不改系统软件。 |
| C7 | duct_add_gtest 现有 DISCOVERY_TIMEOUT 30；沿用现有 CMake 工具链。 |
| C8 | pytest.ini 已使用 build/pytest-managed；旧 ACL 目录无门禁消费者，不强删。 |
| C12 | residency 释放断言使用实际返回的 texture/buffer handle.index；本轮累计计数回归继续复用真实 handle。 |
| C13 | 环境零尺寸/溢出准入已实现；本轮 C19 收成两入口共用的 resource 校验。 |
| C17 | EditorRenderPath lost 关闭分支已有 Abandon/跳过健康 drain；健康 GPU 回归不冒充原生 loss。 |
| C22 | tab/workspace 已使用 dgui::ContainsPoint；本轮 C21 补 ToolRail。 |
| C24 | watchdog 保留独立 stdout/stderr，输出可被管道接收；现有工具测试覆盖。 |
| C25 | labs include/build-target 正反例已存在；不增加第二套规则。 |
| C31 | ResolveShaderDirectory 已检查 manifest 并给出旧 shader_dir 配置迁移提示。 |
| C32 | SampleGpuLedgerIfDue 已在 RenderOneFrame 收尾之后；持续出帧的 retiring 基线不能误读成泄漏。 |
| C33 | 采样存活期读盘已有用例；异步版本通过 WaitForWrites 同步证据，不靠时间猜测。 |
| C34 | shader_library.h 已导出 kPackageManifestName；旧“待导出”登记销项。 |

已删除的 NewMaterial/NewPrefab、DialogButtonRow/WidgetAction 和候选压力接口只保留历史记录，不保留兼容胶水；NewMaterial/NewPrefab 产品功能仍未实现。

**F. C1 基线逐项裁定（`19636cda`，41 条）**

以下行号属于基线。复跑原 checker 的完整输出位于 `build/verification/r15-r17/ui-baseline.txt`；现行源码由校准后的 checker 检查。

| # | 基线位置 | 裁定与动作 |
|---|---|---|
| 1 | `editor-app/app/workbench/editor_workbench.cpp:611` | 真实归属问题：消费 ProductUiHost 传入的 ScaleEnvironment，删除 Workbench 重建比例的算法。 |
| 2 | `editor-app/app/workbench/document/editor_dirty_document_dialog.cpp:107` | 误报：调用 DGUI Context 按主题角色解析字体是合法入口；删除旧名称宽匹配，私有 resolver 仍禁止。 |
| 3 | `editor-app/app/workbench/document/editor_dirty_document_dialog.cpp:109` | 误报：调用 DGUI Context 按主题角色解析字体是合法入口；删除旧名称宽匹配，私有 resolver 仍禁止。 |
| 4 | `engine/ui/dgui/dgui_canvas.cpp:560` | 真实边界问题：对应 push/pop 迁入已有 dgui_native_style，Canvas 使用既有 style token。 |
| 5 | `engine/ui/dgui/dgui_canvas.cpp:561` | 真实边界问题：对应 push/pop 迁入已有 dgui_native_style，Canvas 使用既有 style token。 |
| 6 | `engine/ui/dgui/dgui_canvas.cpp:562` | 真实边界问题：对应 push/pop 迁入已有 dgui_native_style，Canvas 使用既有 style token。 |
| 7 | `engine/ui/dgui/dgui_canvas.cpp:563` | 真实边界问题：对应 push/pop 迁入已有 dgui_native_style，Canvas 使用既有 style token。 |
| 8 | `engine/ui/dgui/dgui_canvas.cpp:565` | 真实边界问题：对应 push/pop 迁入已有 dgui_native_style，Canvas 使用既有 style token。 |
| 9 | `engine/ui/dgui/dgui_canvas.cpp:566` | 真实边界问题：对应 push/pop 迁入已有 dgui_native_style，Canvas 使用既有 style token。 |
| 10 | `engine/ui/dgui/dgui_canvas.cpp:574` | 真实边界问题：对应 push/pop 迁入已有 dgui_native_style，Canvas 使用既有 style token。 |
| 11 | `engine/ui/dgui/dgui_canvas.cpp:575` | 真实边界问题：对应 push/pop 迁入已有 dgui_native_style，Canvas 使用既有 style token。 |
| 12 | `engine/ui/dgui/dgui_canvas.cpp:597` | 真实边界问题：对应 push/pop 迁入已有 dgui_native_style，Canvas 使用既有 style token。 |
| 13 | `engine/ui/dgui/dgui_canvas.cpp:599` | 真实边界问题：对应 push/pop 迁入已有 dgui_native_style，Canvas 使用既有 style token。 |
| 14 | `engine/ui/editor_surfaces/editor_workspace_empty_surface.cpp:164` | 误报：调用 DGUI Context 按主题角色解析字体是合法入口；删除旧名称宽匹配，私有 resolver 仍禁止。 |
| 15 | `engine/ui/editor_surfaces/project_manager_surface_runtime.cpp:37` | 误报：调用 DGUI Context 按主题角色解析字体是合法入口；删除旧名称宽匹配，私有 resolver 仍禁止。 |
| 16 | `engine/ui/editor_surfaces/project_manager_surface_runtime.cpp:38` | 误报：调用 DGUI Context 按主题角色解析字体是合法入口；删除旧名称宽匹配，私有 resolver 仍禁止。 |
| 17 | `engine/ui/editor_surfaces/project_manager_surface_runtime.cpp:39` | 误报：调用 DGUI Context 按主题角色解析字体是合法入口；删除旧名称宽匹配，私有 resolver 仍禁止。 |
| 18 | `engine/ui/editor_surfaces/project_manager_surface_runtime.cpp:40` | 误报：调用 DGUI Context 按主题角色解析字体是合法入口；删除旧名称宽匹配，私有 resolver 仍禁止。 |
| 19 | `engine/ui/editor_widgets/duct_button.cpp:243` | 误报：调用 DGUI Context 按主题角色解析字体是合法入口；删除旧名称宽匹配，私有 resolver 仍禁止。 |
| 20 | `engine/ui/editor_widgets/duct_command_menu.cpp:133` | 误报：调用 DGUI Context 按主题角色解析字体是合法入口；删除旧名称宽匹配，私有 resolver 仍禁止。 |
| 21 | `engine/ui/editor_widgets/duct_feedback.cpp:39` | 误报：调用 DGUI Context 按主题角色解析字体是合法入口；删除旧名称宽匹配，私有 resolver 仍禁止。 |
| 22 | `engine/ui/editor_widgets/duct_feedback.cpp:40` | 误报：调用 DGUI Context 按主题角色解析字体是合法入口；删除旧名称宽匹配，私有 resolver 仍禁止。 |
| 23 | `engine/ui/editor_widgets/duct_panel_shell.cpp:70` | 误报：调用 DGUI Context 按主题角色解析字体是合法入口；删除旧名称宽匹配，私有 resolver 仍禁止。 |
| 24 | `engine/ui/editor_widgets/duct_panel_shell.cpp:126` | 合法 primitive：FramebufferScale 只作现有 DGUI 像素吸附函数直接参数；调用方自行运算仍禁止。 |
| 25 | `engine/ui/editor_widgets/duct_pane_tab_style.cpp:39` | 误报：调用 DGUI Context 按主题角色解析字体是合法入口；删除旧名称宽匹配，私有 resolver 仍禁止。 |
| 26 | `engine/ui/editor_widgets/duct_search_field.cpp:153` | 误报：调用 DGUI Context 按主题角色解析字体是合法入口；删除旧名称宽匹配，私有 resolver 仍禁止。 |
| 27 | `engine/ui/editor_widgets/duct_select.cpp:95` | 误报：调用 DGUI Context 按主题角色解析字体是合法入口；删除旧名称宽匹配，私有 resolver 仍禁止。 |
| 28 | `engine/ui/editor_widgets/duct_structured_modal.cpp:176` | 误报：调用 DGUI Context 按主题角色解析字体是合法入口；删除旧名称宽匹配，私有 resolver 仍禁止。 |
| 29 | `engine/ui/editor_widgets/duct_tab.cpp:191` | 误报：调用 DGUI Context 按主题角色解析字体是合法入口；删除旧名称宽匹配，私有 resolver 仍禁止。 |
| 30 | `engine/ui/editor_widgets/duct_toolbar.cpp:221` | 误报：调用 DGUI Context 按主题角色解析字体是合法入口；删除旧名称宽匹配，私有 resolver 仍禁止。 |
| 31 | `engine/ui/editor_widgets/duct_workspace_tab_strip.cpp:284` | 误报：调用 DGUI Context 按主题角色解析字体是合法入口；删除旧名称宽匹配，私有 resolver 仍禁止。 |
| 32 | `tests/unit/editor_app/CMakeLists.txt:195` | 真实原生输入测试依赖：仅授权该测试 CMake 与对应测试文件，不开放产品 target。 |
| 33 | `tests/unit/editor_app/CMakeLists.txt:205` | 真实原生输入测试依赖：仅授权该测试 CMake 与对应测试文件，不开放产品 target。 |
| 34 | `tests/unit/editor_app/test_editor_dirty_document_dialog.cpp:165` | 测试输入注入：授权精确测试文件；与 include checker 共用数据，生产调用仍拒绝。 |
| 35 | `tests/unit/editor_app/test_editor_dirty_document_dialog.cpp:171` | 测试输入注入：授权精确测试文件；与 include checker 共用数据，生产调用仍拒绝。 |
| 36 | `tests/unit/editor_app/test_editor_dirty_document_dialog.cpp:172` | 测试输入注入：授权精确测试文件；与 include checker 共用数据，生产调用仍拒绝。 |
| 37 | `tests/unit/editor_app/test_editor_dirty_document_dialog.cpp:193` | 测试输入注入：授权精确测试文件；与 include checker 共用数据，生产调用仍拒绝。 |
| 38 | `tests/unit/editor_app/test_editor_workspace_composition.cpp:705` | 测试输入注入：授权精确测试文件；与 include checker 共用数据，生产调用仍拒绝。 |
| 39 | `engine/ui/editor_surfaces/project_manager_surface.cpp:1` | 旧名误报：唯一 renderer 已为 DrawSurface，校正定义检查与 qualified 调用检查。 |
| 40 | `engine/ui/editor_widgets/duct_widget_action.h:10` | 无生产消费者：删除 WidgetAction 与 DialogButtonRow 家族、helper、测试和接线。 |
| 41 | `engine/ui/editor_widgets/duct_workspace_tab_strip.h:18` | 合法领域身份：WorkspaceTabId 表示 workspace 页签，不由整数底层类型判定为 widget id；授权精确类型/文件。 |

摩擦/缺口：人工签收、当前交付 SHA 的 hosted run、Vulkan 原生 fault 认证独立保留；Windows 的 5 项符号链接 skip、Linux 的 33 项窗口 skip、headless 四个排除目标均不算已覆盖。archmap 生成内容已同步，提交后的生成文件门禁已通过。

<a id="sources"></a>
# 八、源码与合同索引

所有代码位置默认指向远程基线 `f320596e746fd6e232c8744f65d2533a1c208169`。路径是仓库相对路径；行号会漂移，按符号定位。一个条目包含多个文件时，只表示本次读到相关片段/接口/接线，不表示这些文件都已全文审计。

| 引用 | 实际来源 | 本计划依赖的证据与范围 |
|---|---|---|
| <a id="e01"></a>E01 | `AGENTS.md`、`docs/engineering/code-maintenance.md` | 角色/授权、当前构建树、局部验证、内容归属、维护目标 |
| <a id="e02"></a>E02 | `docs/plans/codebase-renovation-plan.md`（本次修订前版本） | 已有Result工作、未完内存/布局义务、唯一来源与不使用skill等历史决定；不是本次测试证据 |
| <a id="e03"></a>E03 | `docs/engineering/project-coding-overrides.md` | RHI/渲染基础边界、startup与DGUI冻结、新库准入、测试规则；开工读作用域匹配的完整条款 |
| <a id="e04"></a>E04 | `tools/check_error_policy.py`；`tools/check_ui_architecture_boundaries.py`及各自`tools/tests/`测试 | sanitize_cpp、域内HostId误报、旧词法规则与执行接线；独立最小复现范围已注明 |
| <a id="e05"></a>E05 | `editor-app/app/product/editor_product_surface.*`；`dispatch/editor_asset_browser_intent_dispatcher.cpp`；同域composition/projection树 | 产品组合、pending frame、浮窗运行态、二次动作交接、visitor穷尽性 |
| <a id="e06"></a>E06 | `editor-app/app/workspace/editor_workspace_session.*`、`editor_workspace_intent.h`及geometry/codec/composition/layout_ops/accepted_state家族 | 唯一mutable owner、手势、恢复、候选、版本与持久化；大文件长度仅作导航 |
| <a id="e07"></a>E07 | `editor-app/app/product/editor_project_assets.h`；`.cpp`中`ValidateWriteAdmission/SubmitWrite/ResolveSource/Reimport/Move` | receipt与epoch、重复准入、字符串身份、源资产/子资产解析 |
| <a id="e08"></a>E08 | `editor-app/app/bootstrap/editor_app.cpp`；`tests/unit/editor_app/test_editor_run_outcome.cpp` | 重复失败翻译和成功状态合同 |
| <a id="e09"></a>E09 | `engine/application/internal/render_frame_transaction.h`；`editor-app/app/render/editor_render_path.cpp`；application目录接线 | move-only单次终结、scene/lifecycle声明及应用帧组织；实际事务实现仍需按R06深读 |
| <a id="e10"></a>E10 | `engine/resource/resource_registry.h`（Load/RegisterLoaded/FindLoaded/Get片段）与resource目录 | 获取/借用、generation、加载 reservation/rollback；F12 已由 R07.2 修复 |
| <a id="e11"></a>E11 | `engine/jobs/job_system.h`、`job_system.cpp`的Impl/guard片段 | owner-thread/Shutdown、TaskRecord、SchedulerUse与ActiveWait；不是全并发正确性证明 |
| <a id="e12"></a>E12 | `engine/scene/scene_world.h`、`scene_subtree_snapshot.cpp`的操作/备份结构；`engine/ecs/scheduler.cpp`前段 | 持久身份、SetParentAt、回滚、dirty与调度顺序 |
| <a id="e13"></a>E13 | `engine/rendering/render_runtime/render_runtime_instance.*`；`frame_graph/frame_graph_compile_plan.cpp`前段；`gpu_runtime/gpu_runtime_upload.cpp`前段 | runtime阶段、资源描述/initial-state约束、upload batch所有权 |
| <a id="e14"></a>E14 | `engine/platform/native_dialog.h`与platform目录 | Begin/Poll、Pending/Completed、取消与blocking工具wrapper；原生实现按R12深入 |
| <a id="e15"></a>E15 | UI 边界 checker；`labs/README.md` | DGUI/PM 分工、实际跨层限制、实验隔离；具体 UI 条款仍从现行合同读取 |
| <a id="e16"></a>E16 | `.github/workflows/ci.yml`；`tools/tests/test_ci_workflow_contract.py` | 手动触发被保护、固定path分类输入、真实当前CI结构 |
| <a id="e17"></a>E17 | `docs/plans/memory-observation-plan.md` | M1/M2a等状态、MEM风险与撤回结论、观测边界；专题静态结论不冒充本次运行 |
| <a id="e18"></a>E18 | `docs/engineering/naming-contract.md` | 撤销全仓命名扫描。命令交接和布局删除范围以已经落地的源码为准 |
| <a id="e19"></a>E19 | `engine/core/`目录树；`engine/core/error/result_macros.h`；既有工程规则 | 基础子域覆盖与宏作用域；其余Core源码按R08补读，不能由目录树推断缺陷 |
| <a id="e20"></a>E20 | `engine/serialization/binary_reader.h`与serialization目录；`tests/unit/scene/CMakeLists.txt` | 文档/对象/字段解析分层及当前Scene验证接线 |
| <a id="e21"></a>E21 | `tests/unit/rendering/CMakeLists.txt`读取范围1～430 | 已确认的RHI/D3D12/FrameGraph/runtime/pipeline/shader/overlay测试目标及条件；未读部分开工核对 |
| <a id="e22"></a>E22 | `engine/networking/packet_reader.cpp`；`engine/replication/replication_system.cpp`及目录；`tests/unit/replication/CMakeLists.txt` | Blob游标事务、void错误adapter、pilot限制、实际测试目标 |
| <a id="e23"></a>E23 | `runtime-app/`目录；`labs/README.md`；根目录树与tools树 | 当前runtime入口、opt-in labs合同、资源/配置/生成来源的待审查范围 |
| <a id="e24"></a>E24 | `tests/unit/editor_app/CMakeLists.txt`相关读取范围；`tests/unit/resource/CMakeLists.txt`；`tests/unit/jobs/CMakeLists.txt`；docs目录与CODEBASE_REALITY片段 | 已确认测试接线、聚合target区别、现状文档混合快照和计划分类 |

补充历史输入：用户保存的《codebase-renovation-plan.md》共1593行版本已读取，作为路线与保护约束参考。本文件重新按当前远程源码/合同核对并补齐底层范围；历史输入中的未验证统计、猜测、旧目标名不直接继承。

---

**这项工作的终点：Duct仍然是同一个引擎，但维护者更容易理解它，也更不容易在改一个功能时破坏另一个。每一刀都应减少真实负担，而不是增加下一轮需要清理的规范、接口和计划。**
