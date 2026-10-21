# 反射烘焙与 Inspector 审查修复计划

状态：实现与自动化修复已分批提交；R01/T01 的正式 Editor 读回恢复、上传失败与旧完整预览联测均已通过双后端。日期：2026-10-21。

## 目标与起点

修复维护者提供的《Duct Engine 大更新统一审查报告》中 R01–R14，处理 P01/P02，
并随对应职责收口 M01–M07、测试可信度与公共合同问题。编号沿用报告，避免改名后漏项。

- 报告与当前 HEAD：`36121686c920dad6852b1f85a55c1cfe5ef7e9af`。
- 原审查指定起点：`ecb75a9cf7a6987eb84c365d6763b7c74c4227aa`；较宽 diff 基线为其父提交
  `d1f2c7f55581b07bada26fb6d5ebdafc9e425897`。不把两个统计口径相加。
- 开始准备时工作区无未提交修改。此前 Inspector 标题/凹槽恢复已进入上述 HEAD，不撤回。
- 以下“已核对的真实边界”记录修复前事实；执行进度与本轮证据另列，不覆盖历史问题描述。
- 执行由主 agent 直接负责；不自动委派，不引入依赖，不保存用户场景，不清理用户文件。按用户最新授权，修完、验证后分批提交，不推送。
- OBS 重复 Vulkan layer 警告按用户决定不处理。

保留当前产品合同：占位球与已烘焙球的既定外观、0.25 m 半径、Show 开关、I1 版式、
原生文字输入、正常取消/Undo，以及最后完整预览的 GPU 保活均不重新设计。

## 已核对的真实边界

1. **帧错误**：`EditorRenderPath::BuildFrameGraph` 对 `AppendReadback` 的错误直接上返；
   `RenderFrameTransaction` 在此走 `AbortUnsubmitted`。现有 recoverable 通道只在 Tick 后读取。
   提交回调中的 `LightingBake::FinishFrame` 仍会启动下一档 CPU filter。
2. **数字会话**：`CancelActive → ReleaseInspector` 结束产品事务；`NumberEdit` 自己持有原生输入状态，
   当前 descriptor 没有接收外部取消事实。Rotation 缓存也没有按整项取消恢复。
3. **资源退休**：预览 pass 在分配成功前插入空 binding；`RetireView` 未逐项清除已转交退休的 handle。
4. **资产格式**：`.ductbake` 未进入引用扫描支持格式；recipe 读侧限 1 MiB、写侧无对应预算；
   reflection 产物平铺于 `.duct/artifacts`，purge 只枚举目录。
5. **发布工作流**：`LightingBake` 同步写盘、以 `IsRegistered` 确认采用、提前逐探针提交 target。
   `ProjectAssets` 已有 operation receipt，但 `SubmitWrite` 是私有方法，没有对应的公开 bake 提交/
   按 operation 取消入口；其现有写路径还会设置 `sceneMutationBlocked_`。
6. **文档**：菜单请求 Open 时提前递增代际，实际 `ReplaceDocument` 没有同步代际提交。
   Save As 新 Scene 的 target 复用未同时核对 Scene 与 probe 身份。
7. **拾取**：CPU 将绘制用保守包围范围当作命中圆；当前 helper 没有 near/far 球体拒绝。

以上是对管理链的静态核对。报告的毫秒数、内存峰值、故障注入及完整窗口行为未在本轮重新测量；
每项成立与修复完成，最终仍以相应批次的回归证据区分。

## 执行顺序

### 当前进度

- 已提交：输入取消/旋转与资源退休；recipe 引用、缓存和容量；Scene 身份与后台发布/采用；
  精确拾取、帧内联结与 typed 状态；退役 API；真实 preview 上传的事务失败隔离。
- R02–R14、P01/P02、M01–M07 的实现和对应自动化回归完成；不据此宣称整份报告已经验收。
- T02 已用已知 emissive room + 白金属接收面验证低采样/最终/发布关联/Clear/Undo。
  预期来自墙的已知辐射与 ACES 区间；有效黑 cube 是阴性对照，不调用生产选择函数生成期望。
- GPU runner 已改成真实房间/资产 fixture 与具名测试直写事件/断言，不再使用十四个整数模式。
  原有取消、完整 mip、源更改、文档换代、发布身份、保存/Undo 断言保留。
- R01：正式 Editor 的输入→Auto Bake→真实读回容量失败→未提交帧恢复→后续五帧正常呈现，
  Vulkan/D3D12 均已通过，失败缓冲及测试票据回收。实际故障暴露并修正了创建期回滚凭据丢失，
  以及 D3D12 中止 Active batch 后没有推进 slot 的问题，不再归因为焦点。
- T01：正式 Editor 经真实作者命令完成第一档捕获/预滤波/上传，再在下一档 staging 分配
  入口失败；Vulkan/D3D12 均恢复并继续呈现五帧，实际视口与上一完整预览零像素差异。
  NotBaked 对照确有可见差异，且没有已发布引用可以掩盖内存预览丢失；没有自动重试或票据残留。
  测试注入回调经用户明确批准，只在 GPU Runtime 分配边界可选启用，产品默认留空。
- Vulkan 使用仅测试进程的空 implicit-layer 搜索路径，显式 validation 与零警告门禁不变；OBS 未改。
- 完整记录、精确命令、测试修改理由和规模数据：
  `build/verification/reflection-lighting-review/verification.md`。

| 批次 | 负责的问题 | 完成条件 |
|---|---|---|
| 1 编辑器存活、输入与资源收尾 | R01、R09、R11、R14；M05、M07；T01 | 捕获局部失败不退出；取消无旧输入；资源只退休一次 |
| 2 资产格式与基本整理操作 | R02、R07、R08；recipe 摘要耦合 | Bake 后无关资产仍可整理；旧缓存可回收；成功写出的 recipe 可自读 |
| 3 文档身份与发布闭环 | R03、R04、R05、R06、R12、R13、P02、M02；公共合同 | 新旧 Scene 不串写；发布有准确采用结果；取消不留新占位资产 |
| 4 可见拾取与每帧数据 | R10、P01、M01 | 不可见球不抢点击；帧内身份联结不再平方扫描；状态不反解析文案 |
| 5 退役接口、组合验证与文档收口 | M03、M04、M06；T02、GPU runner、空断言 | 删除退役入口；真实组合像素与所有保留行为有证据 |

顺序的两点调整：缓存布局/recipe codec 先于重做发布；P02 的后台提交与 R04/R12 同批，
不等到最后再替换一次发布状态机。每批可分成连贯小步验证，不按文件拆任务或要求一项一个提交。

## 批次 1：让失败和取消在正确边界结束

### 帧错误与 GPU 所有权（R01、R14、M07）

- 修改真实入口：`editor-app/app/render/editor_render_path.cpp`、
  `engine/application/render_frame_transaction.cpp`、
  `engine/rendering/render_runtime/hdr_cube_capture.cpp`、
  `editor-app/app/product/editor_lighting_bake.cpp`。
- 在既有 recoverable 帧协议中补齐 graph-build 阶段：捕获局部失败由 Bake 记录 Failed，
  本帧停止提交，所有独立清理均被尝试；清理成功才允许下一帧继续。
  不用笼统错误码把任意 graph 错误变为可恢复；设备丢失、提交跟踪失效及清理失败保留终止策略。
- `FinishFrame` 只记 GPU 提交/保活/整快照换代；下一档 `StartFilter` 移到普通 owner 推进阶段。
  CPU 准备或 jobs 提交失败不得进入 `FailSubmittedTracking`。
- 两个 Abort 入口将 bake 清理纳入现有错误聚合，不让其早退跳过 UI、scene、lifecycle 清理。
- 修复 readback 双失败分支对 consumed Result 的再次查询；原错误与清理错误都保留。
- `reflection_probe_preview_pass.cpp` 在取得资源后才纳入持有集合；成功转交退休立即清空 handle，
  未获得的资源不退休。部分清理失败保留剩余所有权，后续清理不重复退休。
- 同处删除 Forward 的恒真内层分支，不改变零候选视图的诊断合同。

**验收**：正式产品帧调用链注入一次健康设备 readback 创建/入队失败，验证未提交、Failed、
旧完整预览可用、下一帧继续、无自动重试；分别验证 DeviceLost 和清理失败仍终止。
第 2 次预览 binding 分配失败后，成功项只退休一次，重试与析构不再重复退休。
现有 `MockDevice::SetFailNextCreateBuffer` 和 application recoverable 帧测试可复用；
按次 bind-group 失败及正式 Editor 注入接线须在本批先确认，必要扩展既有测试 mock，
不加产品公开故障开关，不 mock 被测 Bake/RenderPath。

### 数字编辑协议（R09、R11、M05）

- 修改 `SceneInteractionSession` / `SceneEditCoordinator`、Inspector 投影与 surface、
  `NumberField` / `NumberEdit` 的现有链路。
- 明确产品接受/取消的会话身份，并传到当前字段的原生输入状态。
  外部取消时清除对应 native input/raw/buffer；控件首帧 Begin 与旧会话被取消必须可区分。
  不仅凭 `editing=false` 或数值相等猜取消，不每帧 Reset 整个 UI，不吞 Coordinator 错误。
  DGUI 只接收中性输入身份/取消事实，不引用 Scene 或 CommandStack；同时核对颜色弹层消费者，
  不让新增的 Inspector 会话前置条件破坏其他 NumberField 调用者的原合同。
- 同一 property 的 X/Y/Z 需要可区分的字段/会话身份；只保留一处事件归序。
  Surface 提供事实与字段顺序，Coordinator 校验事务/地址；清除另一层的猜测式重排。
- Rotation 保存本次完整 quaternion 的回滚基值；取消恢复整项缓存，再允许同帧另一轴开始。
  连续有效编辑仍保持 Euler 稳定，不让已取消的其他轴回流。
- 顺手删除只转发的整数/浮点行包装，但不删除取消协议仍需要的 editing 信息。
- `CompositeCommand::ChangesSourceInputs` 按子命令 OR 传播，包含空/全派生/混合组合的语义测试。

**验收**：扩展真实 `InspectorInteractionFixture` 的绘制→原生输入→事务回归：
文本预览后 WindowFocusLost，再绘制、恢复焦点，不出现无 Begin 的 Update/Commit；
覆盖拖动取消、同 ID 复用/换实体、正反 Tab、跨属性与同属性换轴。
X 有效输入→非法尾字符→点 Y→编辑 Y，X 回滚、Y 生效、Undo 只撤销新事务。
保留 Shift/Ctrl raw 模型、解析/钳制、一次手势一条撤销等原断言。

T01 的局部 `Fail()` 状态测试只能证明收到通知后的行为。真正上传失败回归必须经资源失败入口，
并继续让上一完整版本进入 Forward；不能再用手工 `Fail()` 证明上传闭环。

## 批次 2：让新增资产服从现有全局规则

- 在 `tools/asset_database` 的现有 reflection bake package 职责内统一 recipe 解析、schema、
  身份与字节预算；引用扫描和 publisher 共用其已验证的数据含义，不分别猜 JSON。
- `editor_asset_references.cpp` 支持 `.ductbake` 的 `sourceScene/sourceAssets` 引用，
  保留未知 Content 格式 fail-closed 与扫描预算。path-only move 不被无关 recipe 阻塞；
  不把实际持有引用的 recipe 加进无引用 leaf 白名单。
- R08 本批沿用现有 1 MiB 读取预算作为读写共同预算，写前拒绝超限，保持 last-good。
  这是把原先“成功写出、下次必拒绝”改为本次明确失败，不声称已经支持大型 recipe。
  若要提高支持容量，须另明确产品预算后同时调整两侧，不能临时只放宽读取。
- 新写产物统一为 `.duct/artifacts/<ArtifactId>/<file>`。
  现存平铺 `.ductreflection` 也必须有清理去向：在既有 purge 中识别其真实 ArtifactId，
  复用 latest、in-use identity/path、journal 的全部保护，再回收未引用项。
  此处理只收口已有缓存，不引入 runtime 路径别名，不移动仍被引用的文件。
- 检查 recipe 的 source digest 能否直接服从现有 package digest。
  摘要若会改变既有 ArtifactId，先明确其持久影响；不在 generic catalog 继续增加 profile 特判，
  也不为一个 profile 新建插件框架。

**验收**：真实 ProjectAssets 的 move/rename/trash、path-only 查询和引用删除政策；
损坏 recipe 有精确错误；recipe 预算上下边界及大合法输入不会产生不可读成功包；
两次发布后 purge 回收旧版本，latest/in-use/journal 引用的旧版本仍在，Content/Trash/transactions 不受影响。
现有磁盘产物的逐字节保护只在明确的“不应变化”断言中使用，不另做无目的 hash 验证。

## 批次 3：文档、写盘、目录采用和引用关联形成一个闭环

### 先修文档寿命与命令职责（R05、R06、R03 前置）

- `SceneDocumentController` 在真正成功替换文档的提交边界更新 generation、解除旧借用；
  Open 对话框只取消必要交互，不冒充文档已替换。取消对话框/加载失败保留旧场景完整预览和保存意图。
- `LightingBake::Observe` 同时核对实际 document identity、源 Scene identity 和 generation，
  opening 不当作作者编辑；关闭/换代后不留旧 request 裸借用。
- 核对 `DomainSession` 的全部 move 消费点；没有真实需要则删除移动合同，
  有真实消费则修正稳定借用归属，不能保留指向已移动 `this` 的路由/回调。
- Cancel/Auto 不走场景编辑通用门禁；Bake 用自身有序可用性规则；Clear 保留 Play 禁止与既定理由。
  通过 CommandRegistry 验证，不直接调用 Bake 方法替代菜单路径。

### 统一 target、提交与采用（R03、R04、R12、R13、P02、M02）

- Save As 的历史已发布结果可继续只读使用；新 Scene 再 Bake 时 target 归属为新 Scene+probe。
  不重写旧 Scene recipe 的身份，不把“同 probeId”当作可写目标充分条件。
- 首次 target 身份与路径在内存准备；recipe、sidecar、cube、database/index 纳入一次最终 WriteSession。
  取消未提交工作不留下编号占位包；不新建孤儿清理 owner。
  已存在的合法提前创建目标按 Scene+probe 归属核对后复用，不靠文件名猜身份。
  原 CreateReflectionBakeTarget 的独立落盘语义须明确退役/替换并完成消费者审计，
  不能保留同名入口却悄悄改成纯准备。对应已有测试说明合同变更理由，保留独立身份与事务失败断言。
- 文件 stem 使用稳定 probe 身份和合法可读标签，复用现有冲突处理；
  `Probe: North`、`Room/Probe`、`CON`、尾随点等实体显示名不被修改。
- 在现有 `ProjectAssets` 公开一个受控的烘焙提交入口，内部复用私有 `SubmitWrite` 和 jobs。
  不将泛型私有 callback 暴露为绕行，不从工作线程读取 mutable world/Registry。
- worker 只持有完整不可变结果、已解析依赖出处和必要的 project/target metadata；
  像素由一个已有快照/资源 owner 持有，发布借用并保活，不再保留两份完整 descriptors。
- 提交请求绑定 operationId、sessionEpoch、本次期望 ArtifactId/采用版本；
  ProjectAssets 按该 operation 返回写盘和采用事实，不能仅看 IsRegistered/IsScanning。
- 现有资产整理写入的阻塞合同不变；烘焙写入不接触作者 world，须明确其准入/取消语义，
  不能因为复用 SubmitWrite 就在整个后台保存期间禁止 Cancel 或冻结全部作者编辑。
- owner 在提交前、采用后、引用关联前核对新鲜度；只有本次产物已采用且仍匹配时执行一次
  `Bake Lighting` 关联命令，正确支持替换 Save As 保留的旧引用。
- 取消提交点前可回滚；最终事务提交后不伪称回滚，文件按既有事务结果保留，
  过期/取消的工作不再关联旧 Scene。目录失败转 Failed，保留完整预览与已提交文件，
  允许显式重新采用/重试；不无限 Saving、不自动重烘焙、不误报 Lighting baked。

**验收**：真实 SaveAs A→B（linked 和 in-flight）、重开 B 后独立发布，A 字节不变；
异步 Open 的 A 非零序号→B 零序号不自动烘焙，取消/加载失败/对话框期间资产采用不丢旧预览；
Play/Simulate 中可取消作者 Bake，Auto/Bake/Clear 各自门禁准确；
首次目标创建至最终发布间取消、重试无编号残留；
Refresh submit/QueryAssets/AdoptCatalog 失败分别测试新目标和 linked 目标，恢复后仅关联一次；
提交前后取消、慢写期间编辑/取消、旧结果不关联当前文档。
按 1/10/100 probes 记录事务数、采用数与 owner-thread 时间，证明不再逐 probe 重扫整个 catalog。

## 批次 4：绘制、拾取和状态共用本帧事实

- R10：保留 `ReflectionProbePreviewBounds` 的保守光栅化用途；拾取先做完整球体裁剪，
  在候选内做与 shader 一致的射线交点/有效深度检查，不拿包围矩形的圆替代真实可见命中。
  保留球重叠时最近 probe、既有图标优先级、Show/Profiler/Play 条件及球内相机规则。
- P01：抽取边界建立本帧身份联结或排序索引，preview/author/marker 合并不再每项线性找全部集合。
  无 preview 时不重复查同一 vector；不增长长期 Registry/Manager，坏显式引用仍诊断。
- M01：使用 typed per-probe validity/invalid reason/severity 聚合最差状态，仅在展示边界格式化一次。
  Inspector 不再对英文 starts_with 判断 Warning，状态栏不再反解析可见文案。

**验收**：相机侧面/跨 eye plane、near 前/far 后、部分跨 near/far、正交、off-axis、yaw/pitch 的
实际拾取回归；逻辑 NDC `[0,1]`/Y-down 不增加后端补偿。保留现有球颜色、遮挡和开关行为。
N=10/100/1000，无/完整 preview，单/多视图比较抽取、准备和拾取成本；报告真实数据，
不将复杂度变化直接换算成“已经消除多少 ms”。typed 状态覆盖最坏值、invalid 排除与活动后缀。

## 批次 5：清理失效接口，补上组合证据

- M03：保留真实 Prepare/Face 并行边界，删除无生产消费者的 `PrefilterReflectionCube` 顺序 facade。
  测试侧组织已有两阶段调用，保留能量、粗糙度积分、取消、完整 mip、项目发布断言。
- M06：全仓复核 FloatEdit 消费者/兼容承诺后删除退役入口、descriptor、专用测试；
  仍有价值的行为断言进入已有 NumberEdit 测试，不扩成 Int32Edit/Float3Edit 历史清理。
- M04：Forward、render-assets、DGUI/widgets 与 editor-app 文档随其实现更新为真实入口；
  组件四字段、默认 1 m 盒、LocalToWorld 列长、offset 世界语义不得再使用旧字段和旧尺度。
- GPU runner 只共享真实共同的房间/资产/出帧准备；具名测试直写其事件和断言，
  不把整数换成 enum 就称完成，也不新建十四个 target。
- T02：在已知 emissive room 中加入确受影响的 receiver，低样本/最终/发布关联三个阶段
  断言独立可确定的局部 specular 贡献，并与无 probe/黑 cube 对照；只 RenderAndRead 成功不算。
- `ReflectionStatusReplacesOnlyTheBakeOwnedAssetRow` 先断言 section 存在，消除空循环假绿。

**性能候选单独裁决**：eager preview PSO、全量 top-K 排序、每档重扫不可变 HDR 输入、
保留 shader library 不计作本批已经证实的性能故障。先保留正确生命周期；
实际基线证明有必要才优化，不将本轮扩成新 renderer/调度框架。未处理项记录结论和依据，不静默遗漏。

## 验证入口与证据规则

已核对的现有目标（按批次与实际改动选取，不全部无差别重跑）：

- 帧/资源：`duct_test_application_render_path`、`duct_test_gpu_runtime`、`duct_test_forward_pipeline`。
- UI/交互：`duct_test_editor_inspector_interaction`、`duct_test_editor_widgets`、
  `duct_test_editor_surfaces`、`duct_test_editor_scene_edit_ownership`。
- 文档/资产：`duct_test_editor_scene_document_controller`、`duct_test_editor_scene_document`、
  `duct_test_editor_utility_pane_integration`（包含 test_editor_project_assets.cpp）、
  `duct_test_asset_database`、`duct_test_import_manifest_build`。
- 拾取/抽取：`duct_test_editor_viewport_picker`、`duct_test_render_environment_system`。
- GPU：`duct_test_forward_transparency`（Vulkan）、`duct_test_d3d12_forward_pipeline`；
  正式 Editor 生命周期入口在 `duct_test_editor_render_path_startup_failure_gpu`。
- 预滤波既有测试在 `duct_test_material`，不是独立 cube-prefilter target。

```powershell
# 按当前批次选择已确认的目标；不要把下面示例当全量门禁。
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target duct_editor duct_test_application_render_path duct_test_gpu_runtime
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-msvc-ninja-no-benchmark --output-on-failure --no-tests=error -R "实际测试名正则"
```

- 每批：对应构建/回归、钉住版本的 clang-format、error policy、include boundaries、
  check_test_edits 逐项修改理由、git diff --check。已有断言不放宽。
- 架构 front-matter/依赖/状态或可见 target 改动才触发规定的完整 archmap 流程。
- 涉及捕获/预览 shader 或 GPU 生命周期，跑对应双后端真实 GPU 用例；改 shader 时补生成/校验。
- 本批未改 shader，已用双后端同 EXE 的无探针/NotBaked 对照验证相关行为，不重新执行 R3 的
  跨版本 shader 验收。原有 global-only strict 对照仍要求可信旧包与
  `DUCT_INDIRECT_BASELINE_SHADER_ROOT`，不能 skip 或拿当前包自比。
- CPU/内存证据按 P01/P02 的既定规模与 owner 工作时间、M02 的唯一像素存储和最后 owner
  释放验证；资源生命周期按维护规则 §4 检查保活、回收和连续操作有界，不额外要求整进程峰值。
- Linux/WSL 是 local-windows-setup.md 中的可选移植验证，本轮未启动该门禁；不将未选择的
  平台检查列成本批未完成项，也不据 Windows 结果宣称已验证 Linux。
- 窗口验证按用户既定安排协调，不自动做长时间 computer-use，不关闭用户进程。
  最终人工检查覆盖 Bake 失败后可继续、失焦取消/换轴、Open/SaveAs、Play取消、资产整理与不可见球拾取。
- 单次日志、截图、数据统一放 `build/verification/reflection-lighting-review/`；
  本计划只记进度/证据入口，不往 reference 塞运行日志。

## 交付与停下条件

每批交付列出已修编号、真实验证结果和未决问题。只有跨层回归证明了实际入口，才标修复完成；
不因 helper 单测绿灯、直接调用 Fail、构建成功或旧验证记录而关闭问题。

以下情况仅暂停受影响部分并报告：需要新 UI/文案方案、修改已批准持久身份/格式、
扩大 recipe 支持预算、绕过 residency/事务 owner、或必须新增生产公开故障注入接口。
不以这些局部问题阻塞可独立推进的修复。无新依赖、无无关清理；按用户最新授权，完成并验证的责任批次提交，不推送。

摩擦/缺口：无本批未完成的修复或验收项。


## 保留项与完成边界

- recipe profile 的源摘要特判暂留：改成 package digest 会改变既有 ArtifactId 的派生输入，属于
  尚未批准的持久身份变更；本批不新增更多 profile 分支或泛用框架。现有读写规则一致，未发现摘要算错。
- preview PSO eager 创建与整库 shader 快照不在本批改成新的懒加载协议。没有其启动/内存退化实测，
  shader 快照仍承担已批准的创建期 Library 销毁后保活合同；不能恢复 borrowed Library。
- 每档 Prepare 对不可变 HDR 的有限性复查暂留；没有 owner P99 数据证明它是当前瓶颈，不通过删除
  当前输入保证来换取速度。P01 已另完成抽取/准备/拾取的 N=10/100/1000 规模测量。
- M02 已核对两个完整快照与 Resource/publication 共用像素存储及最后 owner 释放，结论限于
  消除这份重复持有，不推导整进程峰值降幅。
- 本批未改 shader；D3D12 的 Active batch 中止后 slot 推进已修正并通过实际故障恢复验证。
  不将本轮结果充当 R3 的跨版本 shader 验收或 Linux 验证。
