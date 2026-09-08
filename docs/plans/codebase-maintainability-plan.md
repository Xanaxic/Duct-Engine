# 全仓可维护性整改计划

状态：UI / Editor 两批命名已验收并提交。当前只启动 **Rendering / Platform 命名审计**；新名字由 Codex 集中裁定后执行，不允许边审边改。

## 已完成与当前责任

- `68f8ba78`：UI / Editor 两批最终源码合并提交，380 项与后续 780 项迁移已验收。最终代码复用对应源码的构建证据；后续批 43 个目标、953 项测试通过。两个批次测试有重叠，不累加成唯一覆盖数。
- `1036532b`：命名规则与扫描提示修正；针对该脚本的 19 项 Python 测试通过。命名扫描始终是候选提示，不能据字数或后缀自动改名。
- 原始日志保留于 build/verification/maintenance-ui-editor-rename/ 与 maintenance-ui-editor-followup/，不进 Git。历史文档误替换已纠正；未声称 GPU/WSL/人工 UI 通过。
- Codex 负责语义裁定、正式映射、验证范围和独立验收；Grok 负责完成有证据的整批审计和按批准表执行。用户不承担逐项挑名字和来回整理日志。
- 全仓治理尚未完成。UI / Editor 剩余 cpp 内部 helper 保留未审记录；正确性、内存、重复设施等 findings 不在命名批次中顺手修复。

## 下一批：Rendering / Platform 命名

### 起点与范围

从当前 main 的实际 HEAD 和工作树状态开始，先记录，不依赖本文短 SHA 推断工作树干净。遇到其他任务修改完整保留，不 reset/clean/stash。本次无 commit/push 权限。

当前源码枚举合计 **321 个 .h/.cpp**，仅作为开工校验，文件增减以实际工作树记录。

| 根目录 | 子范围 | 文件数 |
|---|---|---:|
| engine/rendering | rhi 23、rhi_dispatch 1、vulkan 52、d3d12 47 | 123 |
| engine/rendering | gpu_runtime 10、gpu_upload 3、render_residency 4、render_transient_runtime 6 | 23 |
| engine/rendering | render_core 22、frame_graph 6、render_runtime 6、pipelines 28 | 62 |
| engine/rendering | scene_renderer 27、render_assets 4、postprocess 5、overlays 4、shader_system 6 | 46 |
| engine/platform | 根目录 20、sdl3 25、win32 3、startup_presentation 19 | 67 |

- 所有项目自有声明、函数、常量和 cpp 内部 helper 都纳入审阅，不只匹配 Render/RHI/Editor 前缀。编译器/平台宏分支内的源码也要读。
- application、editor-app、runtime-app、tests、labs 只追踪实际消费者并在执行阶段同步引用，不独立整改这些目录。tools 的 ProjectIndex 留给基础/tools 批次；生成图标枚举留在其生成合同内。
- 复查当前表的 Render*、RHIDevice/Rhi*、BackendPresentationTarget*、Vulkan Manager/CopyService、CreateInfo 等类型、两条 AdvanceUploadSubmitted* 待补证据家族。历史 FrameGraph/retirement 已验收名称以当前代码为准，不因换一条短名规则再次改回。
- EditorSelectionOutlineConfig 属于本批真实 owner；不能再把 editor-app 的引用位置当其定义。

### 不变量与判断标准

遵守 AGENTS.md、[命名合同](../engineering/naming-contract.md)、[验证边界](../engineering/code-maintenance.md)、适用 overrides 和模块架构事实。CodeGraph 优先；队列阻塞/索引不可用时使用 scoped rg 和定向阅读，说明限制，不为本任务重建索引。

1. 目标是准确、自然的调用。参数类型、namespace 已表达的重复解释可以删除；没有更好名字就保留。不能为缩短发明 enum、helper、wrapper、alias 或迁移 namespace。
2. 保留必须区分的 CPU/GPU、frame/view、submitted/completed/untracked、imported/transient、borrowed/owned、lease/token/generation、坐标空间与单位。例：已提交资源与未提交 abort 不能都改成 Release；If/After/Until 不是禁用词。
3. RHIDevice 的大小写、Vulkan/D3D12 的前缀、Manager/Service/Provider/Info/Result 不是自动缺陷。后端名往往表达真实原生对象区别；以实现与当前消费者判断，不把全仓大小写统一当收益。Result 不统一改 Outcome。
4. 禁止改变 RHI/FrameGraph 访问声明、同步、图资源身份、scene/view 提取、GPU residency/retirement、提交顺序、错误链和任何算法。Deferred、Bloom、TAA、设备丢失修复等均不在本批；不回归旧 backend。
5. Vulkan/D3D12/SDL/Win32 的外部 API、宏、枚举，shader 入口/资源绑定、reflection/serialization 名称、文件路径、稳定 ID、用户文本和所有字符串 literal 不属于普通符号替换。发现 #token/stringification、反射名称、导出符号或生成器关系时单列来源证明，未明前不提自动替换。
6. 前缀删除后仍要判断谁拥有它：同 namespace 真冲突、类型与 accessor/工厂遮蔽、同名不同 owner 分开记录。跨 namespace 同名不等于应该合并，不能为了全局字符串唯一拼出新长名。
7. 类型、配套函数、返回结果、常量、friend/forward、测试 fake 一组处理。必须覆盖 Compute/Make/Run/Find/Capture/Place/Compose/Route/Normalize/Load/Save/Apply/Handle/Encode/Decode 等真实动词；不再用有限前缀生成器宣布整批已审。

### Grok 本次交付：一轮完整审计

本次执行到本节为止：不改 C++、shader、CMake 或规范合同，不构建、不跑 CTest/GPU、不提交、不推送。目标是交给 Codex 一张可集中裁定的完整表。

- 复用 [全仓命名表](naming/repository.tsv)、[模块覆盖表](naming/repository-coverage.tsv)。按“真实 namespace + owner + old”区分身份，不按 old 字符串全局去重。历史 Result→Outcome 否决行与已应用的前缀迁移不是同一决定，不执行旧提案。proposed_new 保留原提案，new/status/review_note 承载当前裁定。
- 新候选状态为待裁定；记录真实定义位置（不能是参数使用/forward）、职责、完整实际调用前后对照、可读性收益、真实消费者、新名冲突和稳定合同风险。普通合理短名不需要几千条 KEEP 报告；命中扫描而保留的争议项简述原因。
- 在 build/verification/maintenance-render-platform-audit/ 保存逐文件覆盖与必要检索。区分仅枚举、已读声明、已核实现/调用、未审；脚本枚举不能自动写“语义已审”。不用整仓 zip，不贴完整源码/日志到聊天。
- 自查遗漏：每个拟改类型核对同头配套和 cpp 内部使用；每个“假阳性”先证实不是实际声明/成员；选真实消费语句，不能拿错误字符串、240 字符截断片段或生成调用示例当证据。清理错误 namespace、注释命中、重复身份后再交付。
- 结构/正确性问题只追加 [findings](maintainability/findings.tsv)，不改变行为，不把推测写成已证实缺陷。遇到单项争议继续审其余范围，一次交齐，不再每几项停下来。
- 同批给验证建议：从实际 CMake 读取 owner/test targets、测试模块目录、预计消费者与必要平台边界。此时只读接线，不运行 discovery/dry-run/configure。不能复制 UI 的 43 项，更不能默认完整 GPU/WSL 闸。
- 完成摘要只给实际覆盖、候选按 owner 分组、关键争议、未审范围和证据位置。允许没有改名收益，不以候选数/扫描分数验收。

### 后续执行与验证（本次不启动）

Codex 集中核实上述候选后，落明确 approved 映射、字符串处理、限定名例外和具名验证表，才交 Grok 连续修改。

| 验证项 | 预定边界 |
|---|---|
| 现在的审计 | 内容/身份/覆盖/diff 核对；构建、测试为零 |
| 后续纯改名 | 开工快照+映射等价+字面量/TEST保护，当前符号引用同步 |
| 构建 | 所有批准组完成后，在现有 canonical tree 对具名目标一次增量；先直接 Ninja -n |
| 测试 | 对应 owner 的具名测试一次，模块目录隔离 discovery，每个过滤器非零；首跑保存完整原始输出 |
| 预算 | 默认 10 分钟；真正确定映射后，Codex 依据重编范围预先定更大预算。超预算不自动追加命令 |
| GPU/平台 | 不因目录叫 rendering 就自动全量 GPU/WSL。原生后端代码若发生语义、宏/模板/可移植性变化，已超纯改名边界，另定真实平台闸；不能静默豁免 |
| 失败 | 分类后只补跑受影响目标；不清 cache、不换树、不用旧二进制验证新代码、不重复全量 |

## 后续全仓范围

Rendering / Platform 验收后再进入 core 非 log 部分、scene/resource/camera、ECS/jobs、networking/replication、serialization、tools 的集中命名。UI 内部 helper 残留按实际证据收口，tests/labs 随真实消费者迁移。全仓可维护性中的重复设施、生命周期与错误处理另分行为批次，不与命名混成一次大改。

完成定义：每个项目自有范围已审、改名已核实或明确保留；真实未审和争议保持可见；源码与验证对应。文件枚举数、几千条测试、已有提交和 scanner 分数都不能代替这个定义。
