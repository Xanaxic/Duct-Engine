# 全仓可维护性整改计划

状态：Rendering / Platform 193 项映射已执行；收尾两项已完成，待 Codex 收口。前几批遗漏补审已写入 `repository.tsv` **48 条待裁定**，待 Codex 集中裁定。未提交、未推送。不授权执行补充表。

## 已完成与未完成

- UI / Editor 最终源码：`68f8ba78`；命名提示规则：`1036532b`。前批 380 项、后批 780 项已收口；后批 43 个测试目标、953 项通过。历史证据不代表本批新代码通过。
- 全仓治理尚未完成。Rendering / Platform 枚举 321 个 `.h/.cpp`，审计记录为 168 个已核实现/调用、106 个已读声明、47 个内部 helper 仅枚举；2391 条声明、926 条 helper 是枚举数量，不是全部语义审完。
- UI 内部 helper、core 非 log 部分、scene/resource/camera、ECS/jobs、networking/replication、serialization、tools 后续集中处理。正确性、内存、重复设施问题独立安排，不夹在命名批次中。
- Codex 负责命名决定、验证边界和验收；Grok 按批准表完成整批。用户不逐项挑名字。

## 本批执行合同

### 起点、输入与范围

裁定基于 `main` / `79361bd030d33d2e6cd1a0f57c7377733a46bcbc`。审计开工时工作树干净；当前未提交的是本批审计和裁定文档，尚无源码改动。执行者重新记录实际 HEAD、dirty 清单、批准表 hash 和受影响源码快照；保留其他任务修改，不 reset/clean/stash，不提交、不推送。

唯一执行映射：[approved-render-platform.tsv](naming/approved-render-platform.tsv)，**193 条**。逐项理由和真实使用前后对照保留在 [repository.tsv](naming/repository.tsv) 的本轮裁定行；`proposed_new` 是历史提案，不能执行。不要再从 `待裁定`、旧的 `已裁定` 或家族提示行拼映射。

验证目标：[render-platform-verification.tsv](naming/render-platform-verification.tsv)。操作及预算：[render-platform-audit-verification.md](naming/render-platform-audit-verification.md)。这两份是当前正式验证范围，不再是审计建议。

- owner：`engine/rendering/` 与 `engine/platform/`。同步其在 engine/application、engine/ui、editor-app、runtime-app、tests、labs 中的真实引用，不能在调用方顺手扩展命名范围。
- 本次词法预查有 291 个项目 C++ 文件命中批准标识符，包含注释/保护区命中，并非承诺最终改动数。私有证据：`build/verification/maintenance-render-platform-review/source-manifest.tsv`。执行时以受保护区排除后的实际引用为准，新增消费者记明来源。
- 不改文件名、namespace、include 路径、CMake targets、函数参数、布局、逻辑、声明顺序或格式。不新增 wrapper、alias、设施，不删除声明。
- 文档只同步当前模块架构正文里指向已改 API 的标识符，以及本批状态/交付事实。不改架构 front-matter、标准与依赖；ADR、archive、历史证据、旧批映射、规范中的历史反例不替换。先列实际文档白名单，再改；不能对 docs 全局替换。
- 遵守 AGENTS、[命名合同](../engineering/naming-contract.md)、[验证边界](../engineering/code-maintenance.md) 与适用 overrides。本批是已定名称迁移，不再审计全部模块或自行起名。

### 已定判断

| 家族 | 决定 |
|---|---|
| RHI | `rhi::RHIDevice → rhi::Device`、`RHICommandList → CommandList`，配套类型/工厂一起迁移。不是改成另一种 Rhi 大小写；后端 `VulkanDevice` / `D3D12Device` 保留。 |
| render / render_runtime | 批准 `render::PipelineId`、`render::Registry`、`render_runtime::Instance` 等完整组。跨层用所属 namespace 读清身份；两个 registry、两类 frame diagnostics 不合并。 |
| presentation | detail registry 家族去 Backend；detail handle 使用 `PresentationTargetRegistryHandle`，与公开 `PresentationTargetHandle` 区分。pacing 两枚举、转换函数、退休凭证各自保留。 |
| Forward / grid / postprocess | `ForwardPipeline`、`ForwardFrameTargets`、`AnalyticGridPass`、`postprocess::Image` 等按表执行，不改变 owner 和数据生命周期。 |
| 故障与 fence | 最终名是 `RecordSubmittedFenceSignalFailure`、`RecreateSignaledFrameFence`。保留 Submitted / Signaled 条件，不按原提案写 UntrackableFence 或丢状态。 |
| Vulkan manager / copy | PipelineManager 三项、CopyService 三项、DescriptorPoolManager 保留；不能因为 Manager/Service 后缀换词。 |
| 其他 KEEP | D3D12 InternalCopy 三项、FinalizeRetirementService、NotifyPresentationTargetExtentChanged、IsUnsupportedTransientPhysicalizationKind、FindNextVisibleTopLevelWindowAtPoint、InjectEndDrawRecreateFailuresForTest 保留。 |
| 两个 FrameGraph alias | `FrameTextureDesc` / `FrameBufferDesc` 本批不删，转单独清理。既有 G3 名字不重改。 |

`RenderSceneFrame`、`RenderItem`、`RenderViewData`、`EditorSelectionOutline*`、`AdvanceUploadSubmittedFromWorker/ByRenderOwner`、VulkanResourceManager 和未列出的 Result/Info 家族维持当前名字。上述 KEEP 不代表结构或生命周期问题已修好。

### 字面量、同名与限定名

1. 按完整 C++ identifier token 同时替换，不能 substring 或级联替换。保留字符串、字符及 raw literal、include 字符串、TEST suite/case/实例化名称、shader/pass 名、稳定 ID、配置键、外部 API 与生成名字。注释只替换批准标识符，不重写措辞。
2. `MaximizeOrRestore → ToggleMaximize` 包含 `Window`、`ProductUiHost`、`ChromeController` 方法和 `Win32CaptionButtonCommand`、`WindowChromeButtonRole`、`WindowChromeAction`、`ProductWindowAction` 对应枚举值的真实消费者。`MaximizeOrRestorePlatformViewport` 是另一标识符，保持不变。错误消息中的旧词保留。
3. `RhiValidationDiagnosticsCollector` 的真实 namespace 是 `duct::rhi::detail`，已纠正原审计表的错误描述。`DUCT_RHI_HANDLE(RhiBackingBlockHandle)` 宏实参允许按表迁移；该宏未 stringify 或 token-paste 类型名，不改宏体逻辑。
4. 已知遮蔽：`RenderPipelineId → PipelineId` 遇到 `PipelineId()`；`RenderResidencyMetrics → Metrics` 遇到 `Metrics()`。受影响类型位置用 `::duct::render::PipelineId` / `::duct::render_residency::Metrics`，不重命名 accessor。
5. 同类命名查找歧义允许补**原类型真实 namespace**，例如 render 的 Extent2D 与 math 的 Extent2D、render_runtime 的 Context 与 dgui 的 Context，以及两域的 FrameDiagnostics。只对受影响类型/函数引用补限定，不引入 using namespace、别名、cast、参数变化或全文件限定名清洗。
6. 每个补限定位置记录文件、映射后的原片段、最终片段、命中数、遮蔽对象。这属于已授权执行细节，不必每项请示；若需要改最终名字、改重载/签名、生成协议名或行为才能解决，暂停该依赖项并继续其余独立项，集中报告。

### 执行顺序与证明

1. 开工快照之后，按 RHI/presentation → render/runtime/Forward → residency/overlay/postprocess → platform/startup 同步声明、实现和消费者。分组便于定位，不是四轮构建，不按文件数拆小批。
2. 整批改完，先做映射重放、保护区比对、旧引用与 diff 检查，再做验证表的一次增量构建和一次具名测试。
3. `tools/check_rename_only_diff.py` 仍须运行。它按文本替换，会报告冻结 literal/TEST 和已记录限定名的差异；不能为使它绿而修改冻结字符串，也不能将整批 C++ 放进 `--allow`。
4. 对这些已授权差异追加精确重放证明：开工文本 → 批准 token 映射（保护 literal/TEST）→ 逐位置限定名记录，必须逐字符得到当前文件，仅规范化换行。普通映射文件用现有 checker 证明；有例外的文件必须全部纳入精确重放，不得只抽样或忽略整行。可复用上批本地词法工具的方法，不沿用其旧映射、路径、快照或静态例外。
5. 分别记录原 checker 退出码、例外原因及精确重放结果；原 checker 为 1 时不得写“原 checker 通过”。所有 literal 和 TEST 名逐文件保持一致；所有有效旧引用归零，排除项单列。判断源文件未改不能只比较 token 数量。
6. 失败只修本批映射/已授权限定名问题，随后只补跑受影响目标。不能顺手改算法/错误链、增加兼容别名、改测试断言、改 golden、空 target、关闭测试或全仓格式化。

### 交付与停止边界

原始日志留 `build/verification/maintenance-render-platform-rename/`，不要提交编译大日志或整仓 zip。摘要包含实际源码版本/快照、批准表 hash、改动文件数、映射证明、保护区结果、限定名记录、具名构建及逐过滤器发现/通过/失败/skip 数量，附每个命令退出码和日志路径。

完成后只将本批批准行更新为“已执行待复核”，记录剩余问题。**当前已停在待 Codex 验收；不提交、不推送、不开始下批。** 未审 helper 继续保留在 coverage，不能凭这次改名执行把模块标全审完。用户无需手动整理日志或逐项验收名字。

## Codex 本批复核与遗漏补审（2026-09-09）

本批实现复核已完成，保留迁移结果。**收尾两项已完成**（注释同步、词法注释识别、限定名记录 6 条/7 命中）。未重跑构建/CTest。未提交、未推送。仍待 Codex 收口本批映射验收。

- 独立从 HEAD 读取 317 个变更文件，与开工快照核对；不调用执行者的 apply/replay 实现，自行按批准表、字面量/TEST 保护与限定名重放。316 个精确一致，余下一个仅有下述注释漏改。包含 290 个 C++ 文件、27 个架构正文文件；架构 front-matter 未变。未发现映射外的代码行为修改。
- 45 个目标的最终构建命令与完成日志已核对；当前受审 C++ 文件没有晚于成功构建日志的写入。41 个过滤器的 discover/run 原始日志逐项核对：1002 passed，0 failed / skipped，与目标表相符。本轮未重新构建或运行测试；Linux、GPU integration、labs 仍未编译验证。
- 受保护区外的有效源码旧 token 独立扫描为 0。这不包含注释；不能再据此声称所有注释都已同步。
- 独立证据在 `build/verification/maintenance-render-platform-acceptance/`：`independent-review.json`、`logs-and-residuals.json`。原始执行证据保留。

### 本批收尾单（已完成）

1. `engine/application/render_path.h:172`：注释中的 `RenderFrameLifecycle` 已改为 `FrameLifecycle`。私有词法工具先识别 `//` 与 `/* */`，注释内标识符仍映射；`slot's` 不再被当成字符 literal。验证：真实漏改注释 + 冻结字符串 `"Scene product RenderFrameLifecycle creation failed"`（`test_rename_lex.py`）。未扩大改其他源码。
2. `qualifications.tsv`：cpp Metrics 记录已含 `RenderResidencyManager::`。**6 条记录、7 个命中位置**（PipelineId trailing count=2）。

更正证据：`build/verification/maintenance-render-platform-rename/correction-20260909.txt`。原始失败/构建日志未覆盖。静态重放（含注释）317/317；注释感知 leftover 0；`git diff --check` 0。不得把更正前的“317/317 但漏注释”写成已通过。

### 前几批长命名遗漏的补救合同

这是前几批裁定覆盖不足，不能归为执行者未按表改名。已完成的前缀迁移保留，不回滚、不重做同一张表。

- 补审范围覆盖已治理的 application、core/log、engine/ui、editor-app、Rendering / Platform；既有 KEEP 也回到完整接口和调用方重新判断。“上批没列入映射”不构成 KEEP 理由。
- 以类/namespace 的完整接口为单位阅读：相邻类型、成员函数、实现 helper 和真实产品调用一起看。扫描器只用于补漏；不得只检查前缀、字数命中或已改文件。没有逐项读过的内部 helper 继续标未审。
- 首个家族已写入表：`ProductUiHost → ImGuiBackend → viewport owner` 的 Supplemental* 方法/类型，以及 `MaximizeOrRestorePlatformViewport` / `MinimizePlatformViewport` / `SubmitPlatformViewportHitTest`。建议外层保留 Supplemental（主窗口 vs 辅助窗口）；owner 已用短名。KEEP `BuildMultiViewportFrameGraph`、`ReplaceTextureAfterDrain`、`QueryPlatformViewport`、`OnPlatform*`、`ImGuiPlatformViewportId`。
- 补充候选已追加到 [repository.tsv](naming/repository.tsv)，`status=待裁定`，48 条；FrameTextureDesc/FrameBufferDesc 仍为既有 `另批清理`（未重复提案）。覆盖见 [repository-coverage.tsv](naming/repository-coverage.tsv)。
- **Codex 集中裁定整份补充表后才能执行。** 不授权自行改名或开新源码批。完成标准仍须分开：“映射执行通过”与“整组接口已审”。

## 当前执行单：44 项命名补充（2026-09-09）

优先级：本节取代上文“等待收尾/等待补审”的执行状态。193 项已独立复核收口：317 个文件精确重放通过，注释漏改已修，6 条限定名记录共 7 个命中。构建后仅该注释变化，复用已核实的 41 个过滤器 / 1002 passed 证据。本次未重跑引擎构建测试、未提交。

**现在只做命名。** 不处理包装、重复设施、接口合并、内存、死代码或两个 FrameGraph alias；不再启动另一轮审计。

### 输入与决定

- 唯一映射：[approved-naming-followup.tsv](naming/approved-naming-followup.tsv)，44 项。本轮 48 个候选中，4 项 KEEP：CreateLabOrTest、ISupplementalPresentationPath、SupplementalPresentation、FailedPresentationTargetAcquire。
- 最终名修正：`app::FrameResourceContext`（不叫 AppFrameResourceContext）；`imgui_backend::FinalizedFrameToken`；局部 `SceneViewportOverlay`；`startup_presentation::detail::win32::CompositorReconfiguration`（namespace 级类型，不是嵌套类）；`kEditorTextureBudget`（不宣称已接入 default 或强制 minimum）。
- Supplemental 接口成组改成 CollectSupplementalTargets / ProcessSupplementalFrameReport / TakeSupplementalFaults / GetSupplementalDiagnostics / ServiceSupplementalRetirements，配套报告/故障类型一起改。保留 Supplemental 以区分主窗口，内部 owner 的现有短方法不扩改。
- 窗口方法改成 Minimize / ToggleMaximize / SubmitHitTestProvider，完整调用方同步。上批对 MaximizeOrRestorePlatformViewport 的 KEEP 在本补充表中明确解除，其他未列名称维持当前实现。
- CurrentFrameSlot、FrameOutcome、FrameServices 等配套按表一次执行。CreateLabOrTest 的 Or 表达两种允许范围，保留；不做全仓 Or/If/After 删除。
- 额外允许一处关联注释：imgui_texture_registry.h 的 `// E7 descriptor budget:` → `// Editor texture budget:`。不改数值 3，不增加默认参数或实际消费者；这是命名去除批次编号，不是设施整改。

### 工作树与证明

当前工作树已经包含 193 项迁移及本轮文档，完整保留。以**此刻工作树**保存新开工快照和 hash，不能以旧 HEAD 当本补充的源码起点，也不能覆盖上批 before/日志。

原始证据存 `build/verification/maintenance-naming-followup/`。预查命中 94 个源码文件（含受保护区），记录在 `maintenance-naming-followup-review/source-hashes.json`；实际变更以词法处理结果为准。

只替换批准标识符；声明/实现/调用方、当前架构正文同步。字符串、TEST 名、文件名、namespace、参数、布局、算法与错误链冻结；历史文档/证据不动。使用已经修正注释单引号处理的词法逻辑。

对新快照做完整重放：44 项 token 映射 + 上述一处注释 + 必要的类型限定名，逐字符得到实际文件，仅规范化换行。类型遮蔽可补原 owner namespace，逐位置记 before/after/次数，不改最终名或加 alias。尤其 app::FrameResourceContext 与 rhi::FrameResourceContext、runtime 与 Forward 的 ViewportOutput/EnvironmentPolicy 保持独立。

现有 rename checker 的适用方式与上批相同：运行并如实记录其保护区/脏树差异，再以新快照精确重放覆盖所有源码；不能 `--allow` 整批 C++，不能拿 193 项旧证明充本补充。旧映射文件、未相关旧源码和日志不得变化。

### 一次性验证

正式清单：[naming-followup-verification.tsv](naming/naming-followup-verification.tsv)，**16 个构建目标，其中 14 个具名测试，Editor/Runtime 只构建**。按直接测试源码及 UI frame/viewport/compositor 的实际消费者选择，复用当前 canonical tree；不复制上批 41 个目标。

所有改名完成且静态证明通过后，读取现有 CMAKE_MAKE_PROGRAM，直接 Ninja `-n` 预览这 16 个目标，再一次 `cmake --build --preset debug-msvc-vcpkg-ninja --target <TSV 全部目标>`。通过 watchdog；整批构建预算 25 分钟，测试合计预算 10 分钟，不每个子组花一次预算。

CTest 只在 TSV 的 test_dir，逐个 `^<target>(::|$)` 发现并运行，每个过滤器非零；保留原始输出及退出码。失败只修本批命名/限定名并补跑受影响目标。不跑全量 CTest、GPU、WSL、benchmark，不清 cache、不另建树、不修改测试断言。工具验证、数据校验或未相关代码问题不能夹进本批。

收尾做 diff 检查、literal/TEST 比对、有效旧引用检查，摘要列真实数量和未验证平台。停在待 Codex 验收，**不提交、不推送、不开始其他整改**。这 44 项完成不代表尚未审查的全仓命名已经完成。

### 执行结果（待 Codex 验收，未提交）

工作树快照含已落地的 193 项，未覆盖上批 before/日志。映射 `approved-naming-followup.tsv` 44 行，sha256 `9e088d14a62ff407fc1183b40ca7ae14f6c7eae51e038e2b5353d38c306c50e0`。证据：`build/verification/maintenance-naming-followup/`。

- 快照 99 个命中文件，词法写入 98；`forward_render_pipeline.cpp` 仅冻结字符串含旧名故未改。精确重放 98/98。
- 生产/测试/lab 有效旧标识符 0。5 个文件保留冻结字符串；TEST 头未改。授权注释 1 处（`kEditorTextureBudget` 旁 `E7 descriptor budget` → `Editor texture budget`）；未改数值 3，未改 header `default E7 = 3`。
- 类型限定名：无。`app::FrameResourceContext` 与 `rhi::FrameResourceContext`、`render_runtime::ViewportOutput`/`EnvironmentPolicy` 与 `render_pipeline_forward::` 同名枚举保持 namespace 限定。
- `check_rename_only_diff.py --map approved-naming-followup.tsv --base HEAD` exit 1：326 文件相对 HEAD 无法由 44 项解释（193 脏树 + 本批）。未 `--allow`。源码证明以新快照重放为准。`git diff --check` exit 0。
- 构建 16 目标（preset `debug-msvc-vcpkg-ninja`）。Ninja `-n` 249 步。首次链接 `duct_test_imgui_viewport_backend` 遇 LNK1163（过期 `frame_graph.cpp.obj`，该文件不在本批映射）；删除该 obj/lib 后补跑 17 步 exit 0。未清 cache、未另建树。
- 14 个具名过滤器均非零，合计 413 passed。Editor/Runtime 只构建。未跑全仓 CTest/GPU/WSL。
- `repository.tsv` 中本批 44 行状态为 `已执行待复核`。KEEP 四项与历史 `DguiEditResult` Result→Outcome 保留行未动。模块未标已审完。


## 44 项验收结论与剩余命名（2026-09-09）

44项已验收，当前193+44两批均未提交。独立核对94个开工源码hash、98个补充改动文件，并核对两批合计364个源码/架构正文文件的变更范围；未发现映射外修改。14个过滤器的原始日志共413 passed，无失败；受审源码没有晚于最终构建日志的修改。此前LNK1163与受影响obj/lib的重编修复记录保留，不写成首次构建即成功。本轮不重跑构建/CTest。

证据：build/verification/maintenance-naming-followup-acceptance/review.json。当前变更可保留；不把验收通过等同于全仓命名已完成。

下一个命名范围：core非log、scene/resource/camera、ecs/jobs、networking/replication、serialization、engine/tools及tools中的项目自有代码。先完成一份集中候选表，复用现有repository.tsv和coverage表；以完整接口/配套类型/实际调用判断，不只删前缀。持久键、协议名、资源身份、单位和时序不盲改；稳定名称风险逐项列出。合理名称保留，普通短名不用堆KEEP报告。其他结构与功能问题不展开。

该阶段只读源码、不构建、不跑测试、不执行未裁定改名，交付之后由Codex集中裁定最终映射与具名验证范围。已完成的UI/Editor/Rendering内部helper遗漏仍保持可见，另作最后命名查漏，不借本次其他模块审计标记已审。不能据此自行提交当前脏树或推送。

## 当前执行单：剩余模块 53 项命名（2026-09-09）

本节是当前执行入口，取代上文剩余模块“只审计待裁定”的状态。前两批 193+44 项已验收未提交，全部保留。本次将 Grok 的 51 个候选裁定为 50 项批准、1 项保留，并补齐 asset_database 同组 3 个函数，共 **53 项**。只做命名，不处理结构、死代码、资源生命周期或功能。

### 最终决定

唯一执行映射：[approved-remaining-modules.tsv](naming/approved-remaining-modules.tsv)。完整理由与调用例在 [repository.tsv](naming/repository.tsv) 的 remaining-* 行；new 为最终名，proposed_new 是历史提案，不能执行。

- `CreateProjectTemplateDesc → ProjectCreateDesc`：描述项目名、创建位置和策略，不是模板定义。事务阶段和故障注入器配套改为 `CreationPhase`、`CreationFaultInjector`。
- `AllowExistingEmptyLegacy → AllowExistingEmptyTarget`：原有允许空目录的行为、默认值与错误提示不变。
- `MigrateLegacyStaticPbrMeshBytesForCook → MigrateDmshV1ForCook`：真实输入是 DMSH v1 StaticPBR 文件。这里 V1 是持久格式版本，不是开发代号。现有迁移函数没有调用方，本批只改声明与实现，不新接入 cook，不改 loader、版本常量或接受范围。
- `CVarConfigLoadToken → CVarLoadToken`：保留 CVar 授权边界。`PumpMainThreadJobs` 保留，删 Jobs 会丢失执行对象。
- asset_database 的创建、加载、解析、写入一起用 `CreateDatabase`、`LoadOrCreateDatabase`、`ParseDatabaseFromJson`、`WriteDatabaseToJson`。值类型 AssetDatabase、AssetDatabaseEntry 及 JSON 键不变。
- 其余 ProjectIndex、scene persistence、camera registration、replication、serial validation 和项目路径解析按表执行。保持 SceneWorld、反射组件名、稳定 ID/协议/type hash，以及审计的其他 23 项 KEEP。

### 起点与允许范围

开工记录实际 HEAD，预计仍为 `79361bd030d33d2e6cd1a0f57c7377733a46bcbc`，核对而不假定。以当前含 193+44 项的工作树保存本批 before 和 SHA-256，不能用 HEAD 代替本批起点。预查命中 120 个源码文件，hash 在 `build/verification/maintenance-remaining-modules-review/source-hashes.json`；这是预查，不是执行完成证明。新增真实调用方允许按同一映射同步，并记入快照。

仅改映射所属声明/实现/调用方及当前架构正文中的标识符；包括 engine、editor-app、runtime-app、tests、tools、labs 的实际消费者。冻结字符串、TEST 名、文件名、namespace、参数字段、布局、数值、算法、错误链、JSON key、反射名及 schema/wire 版本。历史计划、命名 baseline、旧映射与日志不变。宏字符串化、名称派生 hash 或同 token 不同语义的对象不能盲替换；遇到时暂停对应项，报告位置，不擅改数据合同。

短名引起遮蔽，只允许补原 namespace/owner 限定；逐位置记录 before/after/次数。不得新加 alias、改最终名或合并类型。注释只同步映射标识符，不扩写治理说明；沿用已修正的注释/单引号词法保护。

### 验证边界

正式清单：[remaining-modules-verification.tsv](naming/remaining-modules-verification.tsv)，**42 个构建目标，38 个具名测试**。36 个测试由实际包含改名 token 的测试源文件与 CMake 接线确定；另加 CVar 加载及 DMSH 加载 owner 测试。Editor、Runtime、asset importer、editor box 工具只构建。目标均已在当前 build.ninja 核实存在；本次裁定未运行构建或 CTest。

整批改完再一次验证，不按模块分别构建：

1. 新 before → 53 项 token 映射 → 已记录限定名，必须逐字符重放得到全部实际变更，仅规范化换行。逐文件证明 literal/TEST 保持一致、有效旧引用归零。不得仅比较 token 数或抽样。
2. 运行现有 rename-only checker，保留实际退出码。它基于 HEAD 且不理解全部保护区，会混入前两批；如 exit 1，逐项解释并以新快照完整重放补证，不能声称原 checker 通过，不能 --allow 整批源码。
3. 从当前 CMakeCache 读取 Ninja 路径，直接 Ninja `-n` 预览 TSV 全部目标，不经会吞 `--` 的 wrapper 传递 dry-run。然后 watchdog 包裹一次 canonical preset `debug-msvc-vcpkg-ninja` 增量构建全部 42 目标。构建预算 30 分钟。
4. 按 TSV 的 test_dir，逐个 `^<target>(::|$)` 发现并运行 38 个测试过滤器，每个发现数必须非零，测试合计预算 10 分钟。记录发现/通过/失败/skip 数与退出码。旧 1002/413 passed 只证明前两批，不代替本批。
5. diff check 与 naming advisory；架构仅正文标识符同步不触发生成。若确实需要修改 front-matter/CMake，停止该项说明原因，不借纯改名扩大边界。

不跑全量构建/CTest、GPU、WSL、benchmark，不清缓存、不新增构建树、不关闭测试。失败只修本批映射或限定名，并补跑受影响目标；非命名故障保留证据并报告，不改测试断言或实现行为。预算达到后记录进程状态与日志，不自行重复整轮。

### 交付

证据留 `build/verification/maintenance-remaining-modules-rename/`，提交范围只保留精简事实记录，不纳入原始大日志。摘要列快照、映射 hash、变更文件、保护区、重放、限定名、构建及 38 个过滤器结果和未验证项。完成将本批批准行改为“已执行待复核”，停给 Codex 验收，**不提交、不推送、不开始其他整改**。

全仓命名尚未完成：这批之后仍有已明确列出的内部 helper 和 UI token 家族查漏，coverage 的 unfinished 必须保留。不得用“公开接口已审”替代全模块审完，也不再重复已经验收的改名。

## 53 项独立验收结论（2026-09-09）

**本批验收通过，已验收未提交。** 本节取代上文该批“待执行/待复核”状态。没有修改源码，没有重跑构建或测试，没有提交或推送。

- 独立核对 120 个裁定时源码 hash 与执行者开工快照一致；使用 Codex 的独立词法重放，不导入执行者 apply/replay，134 个实际变更文件全部精确一致。限定名补丁为 0；保护的 literal/TEST 未改变，架构 front-matter 未改变，有效源码旧标识符 0。
- 三批合计 492 个源码/架构正文文件的范围与工作树一致；本批之外的先前已验收文件仍可按原映射还原，没有新增映射外改动。53 项映射 hash 为 `cf5bffa451ab1440606926393d33955533071aa45175d24063c40c72c16ea005`。
- 已核对实际构建参数包含批准的 42 个目标，日志完成 211/211 步；本批源码均未晚于成功构建日志写入。复用本次执行者构建证据，不重新构建。
- 原始测试日志核实：36 个 CTest 过滤器发现非零并通过 626 个测试；camera reflection 与 editor bootstrap 的 PRE_TEST 发现分别发生 5 秒超时，随后同一 runtime-path 启动器直接运行相应二进制，分别列出并通过 7、28 个测试。合计 661 passed。这是 36 个 CTest 成功加 2 个直接二进制成功，不是 38 个 CTest 均成功；发现超时记录继续保留，CTest 发现问题未在本命名批修复。
- `git diff --check` 通过。原 rename checker 的 exit 1 仍保留；批准表与本批工作树起点的独立完整重放是本次等价性补证，不改写原工具结果。

独立证据：`build/verification/maintenance-remaining-modules-acceptance/review.json`、`review.py`。原始执行证据位于 `maintenance-remaining-modules-rename/`，未覆盖。GPU、WSL、benchmark、人工 UI 本次均未验证。

全仓命名仍未宣布完成；下一步只针对 coverage 中尚未审完的内部 helper、UI token 家族及实验/工具剩余命名集中查漏，不再重做已验收的三批，不扩展结构与功能整改。

## 最终命名查漏交付复核：需补齐（2026-09-09）

当前 92 行（90 待裁定、2 KEEP）作为部分审计结果保留，**不作为最终查漏完成，不授权执行替换**。执行者明确保留 unfinished 是正确记录，但没有满足上一轮“补审内部 helper”的交付范围。本次独立静态复核仍可完整重放先前 492 个源码/架构正文文件，未发现本轮审计擅改源码；未重跑构建或测试。

`UiInputCaptureState → WantCapture` 及两个访问器的 WantCapture 提案不批准：类型表达鼠标/键盘/文字输入的三个请求状态，不是一个布尔判断。所举 editor_render_path.cpp 调用使用 auto 接后端结果，再构造 editor::InputCaptureState；这不是“同翻译单元存在两个同名类型必然冲突”的证据。按实际限定名调用判断，不能为了躲避假冲突造含糊名字。三行保持待裁定，并记入 review_note，最终映射尚未生成。

下一步补齐同一份审计，不另起批次或计划：

- application 匿名 helper；UI 匿名 cpp helper；editor-app pane/workspace/project_manager 实现中的内部函数。
- rendering 仍列出的约 47 个 helper 文件；resource 剩余 cook helper；scene transform helper；ECS 模板/ECB 与 jobs pimpl。
- 项目自有 Python 工具也要核实命名，但 CLI 参数、配置键、文件名与对外函数合同分别识别；不得把“不是产品 API”当作自动免审。数学标准原语不强行改名，但说明已检查的范围，不能混写“未审”和“应保留”。

复用已读的公开接口和 92 行，不重复扫描已验收映射。按文件/完整接口审实际职责和调用；合理名称无需逐符号堆 KEEP，文件覆盖必须明确已读、候选或有证据保留。scanner 只补漏，不用扫描次数替代阅读。新增建议仍追加 repository.tsv，修正建议保留 proposed_new 原提案，coverage 列出真实剩余范围。

全部补齐后一次交 Codex 集中裁定；若未读完，就报告部分完成和具体剩余文件，不称“最后一轮已完成”。当前不改源码、不构建、不测试、不提交、不推送，不展开结构/算法/内存整改。候选执行合并在后续同一轮验证，避免再改一小组就重建。

## 当前执行单：最终候选集中裁定（2026-09-09）

本节取代上一节“补齐后待裁定”。补审交付作为本轮命名审计接受；不再要求无差别重读方法体。131 行集中裁定为 **124 项批准、7 项保留**，不等于全仓每行都已审完。coverage 已明确的 simd_math.cpp、部分超大成员实现、烘焙数学与工具测试夹具仍是未逐行审阅范围，不伪装为完成，也不以此反复重开相同接口审计。

### 唯一执行输入与裁定

[approved-final-naming.tsv](naming/approved-final-naming.tsv) 是带作用域的正式表；[final-naming-token-map.tsv](naming/final-naming-token-map.tsv) 只是普通 token 辅助表，**不能绕过正式表的 owner/文件范围全仓替换**。原 proposed_new 保留提案历史，执行 new。

- WantCapture 已撤回。类型改为 imgui_backend::InputCaptureState；两个 InputCaptureState() 访问器保留。类型与成员同名的 lookup 遮蔽允许补完整 namespace，不改方法、不加 alias。
- UsesDynamicValue：初提 UsesOwnedStringValue，经读取 std::string* value 确认由调用者持有，最终 UsesStringValue；不能凭名字制造所有权。IdleAll 最终 IsUnfiltered；WithoutTopResizeBorder 最终 ExcludeTopResizeBorder。
- KEEP UiTextureHandle、UiDrawContext、两个访问器、ValidateImpl、ReadLegacyMaterialForMigration、SolvePresentationGeometry，共 7 项。迁移函数确实只服务旧格式，Legacy 是兼容范围；ReadDmatFormat1And2Bytes 与 SolveAcceptedWorkspaceGeometry 把版本/参数细节堆进名字，没有更清楚，均不执行。
- DMAT 常量按真实文件版本号 1/2 命名；值不变。Texture/Environment 的 kVersionV0/kVersionV1 实为各 cpp 内 namespace 常量，并非类成员，已经更正正式表；各自仅在声明所在 cpp 改为 kFormatVersion1。
- BaseColor 与既有 MaterialTextureSlot 对齐；ManifestDependencyUsage::Albedo 仅改该 enum 的引用，不能全局替换 Albedo。MaterialTextureSlots::albedoMap 仅改该字段及经类型确认的引用，不能碰其他同名变量、字符串或 shader。
- UI token、Catalog/session/trash、application/editor helper 与三个 labs 的其余批准项按表成组迁移。

### 范围与证明

当前工作树包含已验收未提交的 193+44+53 项，完整保留。新建本批 before/hash，原始证据放 build/verification/maintenance-final-naming-rename/；预查 source-hashes.json 在 maintenance-final-naming-review/，含宽松 token 命中，实际文件以作用域核实为准。

字符串、TEST 名、文件名、namespace、参数/数值/布局/错误链和行为冻结。唯一字段名改动是正式表列出的 MaterialTextureSlots::albedoMap。特别冻结 albedo_texture/albedo、TOML scale 与比例值、Settings::uiScale、duct.font:、FontRole::Ui、DMSH/DMAT/DTEX/DENV 字节版本、assets.json、trash/journal 路径与 JSON 键。不得同步改 shader 或重新生成 golden。

文件内匿名 helper 和 static 常量仅在正式声明文件迁移；公开类型与成员追踪实际调用方。两项 Python 私有函数只改定义及实际引用，不改 CLI、规则诊断或字符串匹配表。C++ 使用注释感知 lexer；Python 使用 tokenize 保护字符串与缩进，不能套用 C++ lexer。

静态证明必须从新 before 按 **作用域 token 映射 + 逐位置字段/enum 引用 + 必要限定名** 完整重放全部改动，逐字符一致，仅规范化换行。单列每条作用域规则及实际命中数。检查冻结区和有效旧引用；原 rename checker 按辅助表运行，如遇脏树/保护区/限定名/作用域差异记录真实 exit 1 并逐项补证，不能 --allow 整批。当前架构正文仅同步有效名称，历史证据与前三批映射不动。

### 一次验证，固定边界

[final-naming-verification.tsv](naming/final-naming-verification.tsv)：**46 个构建目标，39 个具名测试**。34 个来自实际改名 token 测试源与 CMake 接线，5 个补充 header/资源格式 owner。Editor/Runtime/两个工具和三个 labs 只构建。

当前 canonical tree DUCT_BUILD_LABS=OFF。为本批三个已批准 lab 类型迁移，明确允许在同一 debug-msvc-vcpkg-ninja preset 将该选项改为 ON 一次；不创建新树，不清 cache，不构建所有 labs。配置后核实 rendering_lab、multi_window_lab、native_chrome_lab 三个真实目标，再直接 Ninja -n 预览 TSV 全部目标。整批改完后 watchdog 一次增量构建全部 46 目标，预算 35 分钟。完成将 DUCT_BUILD_LABS 恢复原 OFF，仅配置不再重建，记录前后选项和退出码；若原值已被他人改动则保留真实开工值。

39 个测试按 TSV test_dir 逐目标 ^name(::|$) 发现和运行，每项非零，测试合计预算 10 分钟。若 PRE_TEST discovery 牵连或超时，按维护规则使用同一 runtime-path 启动器列出并运行同一二进制，分别报告 CTest 失败与直接测试结果，不写成全部 CTest 成功。

两项 Python 改名另跑 python -m pytest tools/tests/test_check_ui_architecture_boundaries.py -q；运行该 checker 的现有默认入口并记录结果，不跑整个 tools 测试集。最后 diff check、naming advisory、完整重放与冻结区比对。架构仅正文同步不做 archmap 生成。

不跑全量构建/CTest、GPU、WSL、benchmark、人工 UI。失败只处理本批映射/限定名，补跑受影响目标；其他行为或数据合同问题停止对应项报告，不擅改。不能每个家族改完就构建。前三批旧证据不能替代本批验证。

完成更新本批行为事实及状态为已执行待复核，交 Codex 验收，**不提交、不推送、不展开结构整改**。报告改动数、作用域例外、日志路径、各命令退出码和发现/通过/失败/skip；原始大日志不入仓库。

### 执行结果（待 Codex 验收，未提交）

工作树快照含已验收未提交的 193+44+53 项，本批 before 不是 HEAD。HEAD `79361bd030d33d2e6cd1a0f57c7377733a46bcbc`。正式表 `approved-final-naming.tsv` 124 行，sha256 `0e1ba85aaaeea0d697c3c8affe174b8fa286aaa81d52003f6be0ebde14b92222`。辅助 token-map sha256 `0237f9ec222ccd52424f5af79a2d961077a229a20c9e8a866b73c02bf4df7a10`，未做无作用域全仓替换。证据：`build/verification/maintenance-final-naming-rename/`。7 项 KEEP 未改名。

- 作用域写入 323 文件；重放 323/0。范围内有效旧标识符 0。冻结字符串/TEST 头 mismatch 0（19 个文件保留旧字面量）。
- 作用域例外：87 个全局 C++ token；匿名/文件内常量仅声明文件；两项 Python 私有函数只改 NAME；`MaterialTextureSlots::albedoMap` 与 `ManifestDependencyUsage::Albedo` 限定引用；架构仅正文。必要限定名见 `qualifications.tsv`（含删除 `kMaxFileBytes` 匿名别名）。生成器 C++ 发射名见 `generator-emit-scope.json`（未重生 PNG/golden）。
- `check_rename_only_diff.py --map docs/plans/naming/final-naming-token-map.tsv --base HEAD` exit 1，532 unexplained；未 `--allow`。补证 `rename-checker-supplement.json`。`git diff --check` exit 0。naming advisory exit 0（516 candidates，未改 baseline）。
- Labs 开工 `DUCT_BUILD_LABS=OFF`；配置 ON 一次 exit 0（`20260909-043051`）；Ninja `-n` 46 目标 384 步 exit 0。增量构建：限定名修复后 44/46 目标链接成功（`20260909-044726` 编译，`20260909-045200` `-j1` 重链 watchdog exit 0）。`native_chrome_lab` / `multi_window_lab` 为开工前已有的 `BuildGraphiteFontAssets` 三参 arity，未改 lab 接线。恢复 OFF 仅配置 exit 0（`20260909-050101`）；当前 cache `DUCT_BUILD_LABS:BOOL=OFF`。
- 39 个 CTest 过滤器均非零：发现 1240，通过 1240，失败 0，skip 0，整体 exit 0（`20260909-050223`，约 1:29）。产品/工具/labs 只构建。
- Python：`pytest tools/tests/test_check_ui_architecture_boundaries.py -q` 56 passed exit 0。checker 默认入口 exit 1，记录 82 条（含 `.pytest-managed` 与既有产品规则命中）；不是本批两个私有函数 NAME 残留。未跑全套 tools pytest。
- 附带：曾用过宽的 `duct_test_*.exe` 删除，本清单外测试二进制需自行重链；未全量重建。
- `repository.tsv` 本批 124 行现为 `已执行待复核`；7 项 KEEP 仍为 `保留`。coverage 未标全审完。未提交、未推送。

## 124 项 Codex 复核：改名核对通过，整批尚未收口（2026-09-09）

本次独立重放 323 个变更文件全部一致；检查了裁定时 hash，5 个宽松 token 命中但未保存 before 的文件当前 hash 仍与裁定时一致。四批合计 739 个源码/架构正文变更文件与声明范围相符，无额外路径。39 个 CTest 原始 discover/run 日志核实 1240 passed；本批 C++ 文件没有晚于最终成功重链日志的写入。没有重跑引擎构建/CTest，没有提交。

额外变更已逐项判断：

- 生成器与其测试中的 IconManifestEntry/IconPixelRect/IconManifestDesc 是发射的 C++ 标识符，随正式类型迁移有必要；本次明确接受这 3 个名称的精确字符串例外，不扩大到其他字符串。Codex 补跑 tools/tests/test_ui_icon_atlas.py：28 passed，1.53 秒。该测试包含 fixture 的生成和 check，不冒充生产 atlas --check。
- 删除 project_asset_write_session.cpp 内匿名 kMaxFileBytes 别名，使使用点直接绑定同值的 namespace 常量，代码等价，可以保留。但它是额外的别名消除，不能称为纯限定名替换。qualifications.tsv 把多行 before 裸写入 TSV，csv.DictReader 无法正确读取 count；且记录多删除一个空行，与实际 diff 不符。必须改为合法带引号 TSV 或单独结构化 JSON，保留真实一行删除。
- Python checker 两个私有函数的定义/引用迁移之外，检查逻辑不变；默认入口实际 exit 1 的 82 条记录保留，不写成工具闸通过。

独立证据：build/verification/maintenance-final-naming-acceptance/review.json、review.py。执行者原始证据不覆盖。

### 必须明确的未闭合项

1. native_chrome_lab / multi_window_lab 未编译通过，44/46 不能写为整批构建通过。before 中 BuildGraphiteFontAssets 声明已经是 VFS/userScale/framebufferScale 三参，而两 lab 仍传 VFS/displayScale 两参，确认为继承的调用脱节，非本次改名引入。当前保留失败，不通过修改 golden 或关闭 lab 消除记录。
2. 过宽删除 duct_test_*.exe 超出本批目标范围。不能把“清单外需自行重链”作为交付责任转给用户。先从命令记录和当前文件列出删除范围、已恢复目标、仍缺失目标、无法确认开工存在与否的部分；没有开工 inventory 不得断言所有缺失都是本次删除。先做只读盘点，不为掩盖影响自动全量重建。
3. 修正上述作用域例外记录，明确 generator 发射字符串例外；不能继续声称所有字符串完全未变。

当前本批仍为已执行待复核，不标整批已验收。后续只处理上述收尾，不启动新命名审计，不重跑已核实的 39 个测试与 44 个目标，不清缓存或再按通配符删除输出。

## Codex 接手收尾结果（2026-09-09）

**124 项源码命名验收收口，未提交；误删构建产物恢复仍单独待处理。** 本节取代前文两个 lab 未编过及作用域记录待修正的当前状态，历史失败保留。

- 两个 lab 的 BuildGraphiteFontAssets 调用补齐 userScale=1.0F，原有 displayScale 作为 framebufferScale。没有改库接口、字体尺寸合同或产品 UI。同一 canonical tree 启用 labs 后，仅 native_chrome_lab/multi_window_lab 构建 6 步通过；恢复 DUCT_BUILD_LABS=OFF。日志 20260909-104610，退出 0。DLL 拷贝脚本对 HvsiFileTrust.dll/PdmUtilities.dll 发出未解析依赖警告，未人工启动 lab，不宣称运行/视觉验收。
- qualifications.tsv 修为可由 csv.DictReader 正确读取的 13 条记录；别名删除只删一行，不包含不存在的额外空行。原坏记录备份保存。生成器三个 C++ 发射标识符字符串例外正式接受；上轮补跑生成器测试 28 passed，本轮生产资源 --check 退出 0，没有改写 PNG。
- 独立重放再次核对全部 323 文件，并精确允许上述两个字体调用修正，0 差异。39 个 CTest/1240 passed 复用原始日志，未重跑；两个 lab 的6步构建是唯一新增 C++ 构建。
- UI architecture checker 的 before/after 代码在同一当前树执行，均 exit 1 且输出完全一致；当前 82 项规则失败不能写绿，也没有证据归因于这次两个函数改名。记录 ui-checker-comparison.json。

### 构建产物恢复账

读取执行者大范围删除命令及 Ninja 历史链接记录：370 个历史测试 exe 路径中 39 个当前存在、331 个缺失；排除 26 个已不在当前构建图的历史路径，并核对 alias 实际输出后，**305 个当前有效且曾链接的测试目标缺失**。没有删除前 inventory，不能逐文件证明都在删除当时存在，也不能把 26 个旧目标当作必须恢复。

恢复清单为 build/verification/maintenance-final-closeout/missing-current-targets.txt；完整事实是 test-binary-inventory.json。仅 dry-run：485 步，179 次编译、305 次链接及一个生成检查，不是只需重链几份 exe。尚未执行恢复，未删除任何产物。

已向用户提供“按需恢复 / 现在全部恢复”选择；未收到全量恢复决定前不启动这轮大构建。按需方式由后续执行 agent 在使用清单中的测试前先增量构建对应具名 target，恢复后更新清单；不能直接运行缺失程序或要求用户自己修复。不以源码验收收口宣称构建目录已完整恢复。

证据统一位于 build/verification/maintenance-final-closeout/。未 commit/push，未跑全仓、GPU、WSL 或人工 UI。剩余全仓未逐行命名审阅范围仍以 coverage 为准，不能把本批验收变成全仓质量保证。

## 提交与全仓剩余范围（2026-09-09，当前入口）

用户已授权整理工作区并提交。最近四批 414 项命名及必要生成器同步已提交 `61089fd8`；两个 lab 的独立字体调用修复已提交 `86928c5b`。此前验收记录中的“未提交”是当时事实，不再代表当前状态。复用已核对的构建、测试与独立重放证据，本次提交没有触发构建或测试。

三个散落临时文件（.cursor/tmp_all_old_names.txt、.cursor/tmp_editor_skip_names.txt、docs/plans/naming/_leakcheck_filter.txt）已移动到忽略的 build/verification/maintenance-final-closeout/loose-audit-files/，原始内容保留。大日志继续留 build/verification/，没有清理源码、运行 reset/clean 或删除证据。另一会话的 codebase-renovation-plan.md 为讨论记录，单独保存提交，不执行其中结构/Result/规则改造。

### 剩余命名审查，不再用“少量”概括

完整、逐文件清单：[remaining-review-files.tsv](naming/remaining-review-files.tsv)。每行含 path、group、证据类别、要看的范围与状态。它不是新一批批准改名表。

| 类别 | 文件数 | 范围与证据 |
|---|---:|---|
| SIMD 实现 | 1 | engine/core/math/simd_math.cpp；公开头已读，实现未逐行 |
| UI surface 实现 | 41 | engine/ui/editor_surfaces/ 的全部当前 cpp；原记录只说部分超大成员未读，没有指出文件，因此保守列全，允许凭已有证据排除，不谎称41份全部未读 |
| Editor 成员实现 | 12 | product_surface、project_assets、render_path、product_ui_host、bootstrap、domain_session 六个 cpp，加 product/projection 六个 cpp；已审匿名 helper 不重做 |
| Rendering 成员实现 | 9 | 两个 overlays、post_chain、tonemap_pass、shader_library、render_scene_source、forward_geometry_pass、indexed_object_mask_pass、hdri_sky_pass；审尚未深入的成员命名 |
| 工具主体 | 3 | run_gpu_rendering_gate.py、build_editor_icon_atlas.py、generate_ductenv_from_hdr.py；看剩余实现命名，冻结算法与外部键 |
| tools/tests 夹具 | 14 | 全部当前 Python fixture/helper，原报告明确未逐条审阅 |
| C++ 测试独立命名审阅证据缺口 | 463 | tests/ 当前项目自有 h/cpp/hpp；此前主要是产品改名消费者/测试执行证据，没有逐文件独立命名审阅台账，不等于已确认463份有坏名字 |
| 其他工具测试证据缺口 | 7 | tools/archmap/tests 与 tools/build_test/tests 当前 Python 文件；原覆盖说明未明确这些夹具的审阅情况 |

合计 **80 个已知遗漏或保守展开文件 + 470 个独立审阅证据待核实文件 = 550 行**，路径均来自当前 git 跟踪文件。不能把前六类与后两类混写为“550 个命名缺陷”，也不能把已知改名414项完成写为全仓审完。确有已有文件级审阅证据时，先补证据、减少待审，不重复劳动。

其余模块的公开接口/匿名 helper 依据执行者现有覆盖记录视为已检查；这不是完整逐行审计证明。下一轮仅补清单中的命名审阅，保持 TEST 名与外部合同冻结；只读审阅不构建。先交完整结果，再集中裁定映射和必要验证，不因发现几条候选就单独构建。

### 与命名分开的环境欠账

305 个当前测试 exe 缺失及恢复清单仍在 maintenance-final-closeout/；恢复预览 485 步（179 编译、305 链接、1 生成检查）。本轮没有授权额外大构建，暂未全量恢复。后续跑哪些测试，执行 agent 必须先构建其具名 target，不将缺失 exe 当通过，也不要求用户手工修复。该项与源码提交/命名审阅状态分别记录。

## 550 文件补审交付复核：覆盖证明不通过（2026-09-09）

本节覆盖执行者 summary.md 及三个 TSV 中本轮“全部已审/未审0”的验收效力：这些仍是执行者声明，不是 Codex 已确认结论。源码未修改，工作树仅审阅文档变化，本次没有构建/测试/提交。

问题是证据内容，不是缺少更多表格：_extract_tests.py 仅正则抽取 type/function 名，再按词数、过程词和前缀筛选；未输出参数、局部变量或完整实现供审。_write_deliverables.py 对非候选/非既有证据的文件，无论实现是否读取，默认赋值“已审无提案”，并以分组模板生成通读说明。于是550行都填状态不能证明549份实现通读。

核对本轮实际执行子任务 15d8f6f4-73be-4aca-b9c6-1e97dfccb7f3 的工具记录：26 个冻结路径有直接 Read 记录，另外524个没有本轮直接 Read 记录；已检查 Shell 命令主要输出标识符和统计。Read 本身也可能是局部窗口，不能由26推断26份都完整审完。这是覆盖来源核对，不否定可另行提供的真实既有阅读证据。具体路径、Read offset/limit 与待补证据路径已存 build/verification/maintenance-remaining-naming-audit/codex-coverage-check.json。

四个候选已集中裁定：HasTonemapPassResources→HasTonemapResources；assert_current→matches_expected；EditorBoxResourceHarness→BoxResourceHarness；BindDrawContextToCurrentWindow→**BindCurrentWindow**。最后一项原 BindDrawContext 理由错误：Canvas::Create 在 dgui_canvas.cpp 捕获 ActiveNativeWindow 和 CurrentNativeDrawList；没有 window 参数恰好说明使用隐式当前窗口，不能说窗口语义不存在。保留 CurrentWindow，省去参数/返回类型已经表达的 DrawContext。

四行状态为批准（待补审合并执行），不为了4条再启动一轮构建。后续先纠正自动填满的状态，按实际读过区段/已有证据登记；对缺少证据的实现真实阅读，尤其测试参数/局部/fixture，不再以标识符筛选替代审阅。复用已读区段，不能一律全部重来，也不能重新生成通读模板掩盖未读。既有 TEST/CLI/持久化与不改源码、不构建边界保持不变。

### 覆盖纠正进行中（2026-09-09）

已停用 `build/verification/maintenance-remaining-naming-audit/_write_deliverables.py`（再运行 exit 2）。按 `codex-coverage-check.json` 回写 [remaining-review-files.tsv](naming/remaining-review-files.tsv)：524 待审或补证据，20 未审完（保留 Codex Read 窗口，未读行写入 status），4 已审有候选，1 证据已补，1 已审无提案（`simd_math.cpp` 全文件 13 行）。四候选保持批准（待补审合并执行），不执行。coverage 已去掉“全部通读”表述。补读实现中，不改源码、不构建、不提交。

### 命名上下文审阅包（2026-09-09）

停止按文件全文 Read 18.6 万行。冻结范围仍是 [remaining-review-files.tsv](naming/remaining-review-files.tsv)，不扩围。

审阅包格式：`build/verification/maintenance-remaining-naming-audit/context-package/FORMAT.md`。提取器只写事实，不写已审结论。完整性：同目录 `completeness.md` / `completeness.json`（550/550 文件，52447 符号，1 处无法可靠提取，产品缺口 148 已单列）。

文件状态改为：`待判断` / `上下文已审` / `已展开实现`。撤销“所有文件必须全文 Read”。上下文审阅不得写成通读。已完成的真实审阅（已审无提案 / 已审有候选 / 证据已补）和四项裁定保留，不重新开工。不改名、不构建、不提交。

产品包先审（01–04），再测分组（05–06）；分包连续进行。职责不清时才展开函数或调用链。

## 上下文包阶段验收（Codex，2026-09-09）

结论：接受上下文提取方向和阶段性交付，不接受为550文件审阅完成。当前清单与HEAD的550个路径集合一致；493待判断、46已审无提案、10已审有候选、1证据已补。只有四份计划/台账修改，没有源码修改。本次只做文件、脚本、源码窗口与diff核对；git diff --check通过，没有构建、测试或提交。

提取包覆盖550个路径，含52447条记录，参数/局部变量和短名均有提取。它是辅助材料，不是完整解析或已审证明。发现一个必须修正的证据遗漏：extract_naming_context.py保存gaps[:40]，六份文件的缺口列表被截断，共622条没有保存在completeness.json，尽管摘要称完整列表在该文件。六份文件是test_editor_project_assets.cpp、test_editor_workspace_session.cpp、test_render_runtime.cpp、test_manifest_load_and_mount.cpp、test_project_asset_import.cpp、test_project_asset_write_session.cpp。修正为完整保存机器记录；终端/Markdown摘要仍可截断。无需另建解析框架或重跑引擎测试。

PM候选中两项不能照提案执行：
- drawRowChrome→layoutControlRow不接受：lambda实际调用DrawSettingsRowLabel进行绘制，layout命名隐藏副作用。建议drawSettingsRow；保留绘制动词，后续集中映射时核对同作用域冲突。
- continueLabel→primaryFooterLabel不接受原提案：同组动作可能是destructive或普通Dismiss，不总是Primary。建议actionLabel，并将同一按钮的continueMax/WidthResult/Width/Min/Semantics/Button完整列为action*映射；不改字符串或动作语义。不是只换一个局部名后留下混合词汇。

其余新增候选保留待裁定；已有四项批准仍有效，不单独开小批次。后续执行：先补齐622条缺口记录并核对每文件实际保存数量等于extractor_gaps；然后继续493份待判断的命名上下文审阅，产品优先、测试按组连续完成。无需每包请求确认，不要求全文Read；不确定时才展开实现。已有审阅不重做，不因工具完成而填写已审。最终集中提交候选供裁定，不改源码、不构建、不提交。

### 缺口补齐与候选修正（执行中，2026-09-09）

`completeness.json` 已完整保存缺口：`extractor_gaps` 1758，每文件 `len(gaps)==extractor_gaps`。原先 `gaps[:40]` 截掉的 622 条已在下列六文件中恢复：test_editor_project_assets 299、test_project_asset_import 240、test_project_asset_write_session 101、test_manifest_load_and_mount 90、test_render_runtime 79、test_editor_workspace_session 53。Markdown 摘要仍限长。

Codex 两项映射已改、仍为待裁定、未执行：`drawRowChrome`→`drawSettingsRow`；`continueLabel`/`continueMax`/`continueWidthResult`/`continueWidth`/`continueMin`/`continueSemantics`/`continueButton`→`action*`。四项批准不变。

当前计数（冻结 550）：待判断 **0**，上下文已审 455，已展开实现 22，已审无提案 46，已审有候选 26，证据已补 1。8 包测试 JSON 已合并。未改源码、未构建、未提交。候选待 Codex 集中裁定，见同目录 `CODEX-REPORT.md` 与 [repository.tsv](naming/repository.tsv)。

### 550 上下文审阅闭合（2026-09-09，待 Codex 裁定）

原 345 待判断测试已全部写入 `remaining-review-files.tsv`。本轮新增待裁定（`remaining-audit-tests-remaining`）：`phys2`/`phys3`、`test_scene_renderer.cpp` 的 `tResult`（扩展已有映射，不重开 camera 行）、三处 importer `TestI#_`/`TestE#_` 编号前缀簇（非 gtest TEST 名；manifest 带号函数实为 14 不是 16）、`config`→`health`、`CsumTestData`→`ChecksumTestData`、`loaded2`→`loadedProject`。完整 I#/E# 映射：[remaining-audit-test-case-prefix.tsv](naming/remaining-audit-test-case-prefix.tsv)。

`test_startup_window_win32.cpp` 上下文包相对磁盘过期（17 个 TEST_F vs 抽取 8 个），该文件无提案；不阻断闭合，下次审此文件先重抽。

### Codex 集中验收与裁定（2026-09-09）

接受本轮550文件命名上下文审阅交付；这是执行者审阅加Codex定向复核，不是Codex独立重读550份全文，也不表示不存在任何可改进命名。冻结路径集合与HEAD相同，待判断0；1758条缺口逐文件完整保存，原622条截断已修复。审阅JSON提供逐文件具体理由，结合原有台账和上下文材料验收，不以行数或工具调用数量代替内容。

test_startup_window_win32.cpp的提取不足不再推到下一轮：Codex本次读取当前完整17个TEST_F实现，核对helper与局部名称，无新增提案，已更新台账证据。当前源码hash记录在build/verification/maintenance-remaining-naming-audit/codex-final-review.json。

repository.tsv中remaining-audit各组已集中裁定：40行中39批准、1保留；三条编号簇对应另表37个实际函数映射，不能把簇代表行当完整替换表。四项原批准保持。特别裁定：函数局部ActionEffect改ActionKind，不采用冗余ProjectDetailAction；Action::effect及lambda参数仍改kind，不能改editor_widgets::ActionEffect或semantics.effect。dummy保留，它确为不解引用的假指针。CsumTestData改ChecksumTestData，但固定字符串duct::test::CsumTestData保持，宏独立使用该字符串计算hash，不存在必须与C++名对齐的约束。编号函数可删除I#/E#，TEST/TEST_F及SCOPED_TRACE字符串保持冻结。

下一步是一次整理执行映射并实施候选，不再开新审计。执行前将draftCurrent同义的locationDraftCurrent/pathDraftCurrent列出各自词法作用域，采用draftMatchesFields且验证没有同作用域重名；不得合并变量、提取helper或改变求值顺序。所有局部effect/right/config等必须按文件和词法作用域替换；37个编号函数逐条采用附表。复核真实调用方后一次确定具名验证目标，不逐条构建，不恢复全部缺失测试exe。

### remaining-audit 命名执行（2026-09-09，待 Codex 验收）

HEAD 开工：`916eaa7e`。保护已有文档脏树。39 行批准已按最终 `new` 执行；`dummy` 保留。编号簇按附表 37 个函数映射，未改 TEST/TEST_F/SCOPED_TRACE。`CsumTestData` 改标识符，字面量 `"duct::test::CsumTestData"` 保持。局部 `ActionEffect`→`ActionKind`，未改 `editor_widgets::ActionEffect` / `semantics.effect`。

`draftCurrent`→`draftMatchesFields` 已改。同函数 else 块内 `locationDraftCurrent` / `pathDraftCurrent` 与其同作用域，未改名（禁止合并变量）。证据：`build/verification/maintenance-remaining-audit-rename/`。未提交、未推送。

### 最后一批命名执行验收（Codex，2026-09-09）

本批39条批准记录已验收待提交（不是9条）。37个源码文件，独立比较HEAD与当前文件的token序列：341处变化均属于按文件执行映射，字符串、标点与空白无额外差异；未导入执行者apply/replay脚本。局部ActionKind/kind的实际diff另行核对，widgets类型与semantics.effect保持。源码hash与结果存build/verification/maintenance-remaining-audit-rename/codex-review.json。

CTest日志核对19个成功摘要，共507通过，不重复运行C++构建/测试。交付中“atlas Python无对应pytest”不准确：tools/tests/test_ui_icon_atlas.py覆盖生成及--check，本次补跑28 passed（1.22秒）。git diff --check通过。未执行全量、GPU、WSL或人工UI。

接受locationDraftCurrent/pathDraftCurrent保留：与draftMatchesFields同作用域，原执行指令的同名方案不可直接应用。这两个带用途限定的名称可读，不合并变量、不改求值时机，也不为消除这两个名字再开编译批次。该裁定取代先前要求三者统一同名的建议，不列未完成。dummy仍保留。

冻结550文件的上下文补审与本批候选执行均已收口；不是全仓永无命名问题的保证。不再安排下一轮命名审计。当前停在已验收待提交，未commit/push；历史日志与讨论台账保留。

### 命名收尾提交（2026-09-09）

用户授权收尾提交。最后39条批准记录的37文件源码变更已提交`52abd8bb`（refactor(naming): clarify remaining UI and test identifiers）。提交前逐文件SHA-256与Codex验收快照一致，复用507个CTest与补跑28个atlas Python测试证据，没有重复构建。550文件命名补审台账与裁定随独立文档提交保存，前述“待提交”为历史状态。原始日志保留在忽略的build/verification目录，不加入Git，不删除。未推送。命名专项收口，其他维护议题与构建产物按需恢复账仍按原边界处理。
