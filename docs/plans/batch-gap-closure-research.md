# 缺口收口：R3b 之前的调研与待裁定事项

状态：调研已裁定，裁定原文见文末；片 1–4 已实施，片 5/6 仍须分别确认。
调研源码基点：`35ffb771`，核查日期：2026-10-21。
调研时仅新增本文；测量程序、输入清单和日志留在 `build/verification/gap-closure/`，不提交。
实施与逐片证据见该目录的 `verification.md`，自动烘焙仍全量重烘。
“探针保持 RGBA16F、取消片 4”的收尾方案已被维护者撤回，本文不将它作为决定。

**结论：影响盒不能当作捕获依赖范围；GPU 编码首先缺的是可执行的 compute/storage 接线；
纹理重复编码可以与 AssetId 合并分开解决。E、F 只记录事实与待裁定边界，不提出界面方案。**

## A. 自动烘焙只重烘受影响的探针

### A1. 现在如何触发、等待和取消

| 已核实事实 | 源码位置 |
|---|---|
| `DomainSession::AdvanceLighting` 把活动作者 Scene、文档代际、环境 fallback 和“交互/合并手势是否活动”交给 `LightingBake::Observe` | `editor-app/app/product/editor_domain_session.cpp:978–996` |
| 触发信号是整份文档的 `SourceEditSequence` 变化，或已知资产依赖被采用/重绑定。不是带实体和组件信息的变更事件 | `editor-app/app/product/editor_lighting_bake.cpp:623–653,803–838` |
| `ICommand::ChangesSourceInputs()` 默认 true；进入 Apply/Revert 的 Execute、Undo、Redo、合并取消边界增加序号，失败也可能留下变更，因此序号不回滚 | `engine/ui/editor_framework/editor_command.h:20–28`；`engine/ui/editor_framework/editor_command_stack.cpp:65–74,110–118,154–161,175–182` |
| 数值/变换预览通过 `Transaction::Preview` 在回滚旧预览和应用新预览前记录写入边界；不必等鼠标松开才使已有结果过期 | `engine/ui/editor_framework/editor_transaction.cpp:35–61`；`engine/ui/editor_framework/editor_command_stack.h:90–95` |
| 因而创建、删除、重命名、重挂父级、Transform、组件属性等作者命令都会触发，包括不改变捕获内容的重命名。Bake 关联/Clear 使用的引用命令明确返回 false | `engine/ui/editor_framework/editor_command.h:26–28`；`editor-app/app/product/interaction/editor_scene_edit_coordinator.cpp:611–621,724–742,950–961`；`editor-app/app/product/editor_lighting_bake.cpp:362–380,777–800` |
| 选择与视口导航不进入上述命令写入边界；Hierarchy 的隐藏状态改 `hidden_`，不改作者文档。作者 Camera 组件属性编辑与移动编辑器视角不是同一件事 | `engine/ui/editor_framework/editor_command_stack.h:56–63`；`editor-app/app/product/interaction/editor_scene_edit_coordinator.cpp:344–370`；`editor-app/app/workbench/viewport/editor_viewport_state.h:22–39` |
| 当前没有毫秒计时器式去抖：发生变更立即 Invalidate；`gestureActive` 为 false 后才 Request。一个活动任务、一个被最新请求替换的 pending，先取消并退休旧任务 | `editor-app/app/product/editor_lighting_bake.cpp:434–458,648–678` |
| Stop 取消捕获、设置 filter 的 atomic cancel、取消资产 operation，并保留 GPU 在飞快照的退休责任。显式 Cancel 另外清 save intent、needsRequest 和 pending；下一次源编辑仍可重新触发 Auto Bake | `editor-app/app/product/editor_lighting_bake.cpp:141–156,448–460,840–843` |
| “全部重烘”发生在 Freeze：枚举全部有效 ReflectionProbe；Start 把所有捕获位置传给 HdrCubeCapture；每一阶段按探针数×6 分派 CPU face jobs。Request 没有受影响 ID 子集 | `editor-app/app/product/editor_lighting_bake_inputs.cpp:81–112`；`editor-app/app/product/editor_lighting_bake.cpp:197–222,238–270`；`editor-app/app/product/editor_lighting_bake.h:34–42` |

### A2. 捕获依赖的是视线和着色，不是影响盒

| 输入 | 当前实际参与方式 | 依据 |
|---|---|---|
| 捕获位置、裁剪 | 六个 90°、aspect=1 的透视视图；默认 near **0.05 m**、far **1000 m**。没有用影响盒裁掉场景的逻辑 | `engine/rendering/render_runtime/hdr_cube_capture.h:28–33`；`engine/rendering/render_runtime/hdr_cube_capture.cpp:38–84` |
| 几何 | 冻结作者 World；mesh 的世界 AABB 来自 LocalToWorld×mesh local bounds，逐捕获面做视锥剔除。没有另一项按“距影响盒多远”剔除的策略 | `editor-app/app/product/editor_lighting_bake_inputs.cpp:77–79,120–130`；`engine/rendering/scene_renderer/render_scene_source.cpp:174–207,443–454`；`engine/rendering/scene_renderer/culling_system.cpp:15–29,37–79` |
| 材质、纹理 | 冻结并持有 mesh/material/texture 的资源版本；颜色、法线、粗糙度、金属度、发光、alpha 等经真实 Forward 着色进入捕获 | `editor-app/app/product/editor_lighting_bake_inputs.cpp:24–69,116–130`；`engine/resource/resource_types/material_resource.cpp:53–66,130–137` |
| 灯光和阴影 | 克隆保留作者灯光与变换。Forward 根据方向光、castsShadow、材质着色模式建立 shadow 路径；阴影还依赖 caster bounds，不仅是捕获面上直接看得见的物体 | `editor-app/app/product/editor_lighting_bake_inputs.cpp:77–79`；`engine/rendering/pipelines/forward/forward_render_pipeline.cpp:561–570,606–609,764–811` |
| 天空/环境 | 活跃 EnvironmentResource 或冻结的 fallback 提供天空、diffuse irradiance、global specular；不是仅依赖附近几何 | `editor-app/app/product/editor_lighting_bake_inputs.cpp:132–147`；`engine/rendering/scene_renderer/render_scene_source.cpp:214–280,475–476` |
| 曝光 | 捕获读的是 tonemap 之前的 scene-linear RGBA16F。曝光在后续 tonemap shader 乘入；只改显示曝光不需要重拍这份线性 radiance | `engine/rendering/render_runtime/hdr_cube_capture.cpp:109–116`；`engine/rendering/pipelines/forward/forward_render_pipeline.cpp:1183–1185`；`shaders/postprocess/tonemap.frag.glsl:6,24–26`；`shaders/postprocess/tonemap.frag.hlsl:5,25–27` |
| 其他局部探针 | Freeze 删除克隆 World 中全部 ReflectionProbe，作者引用不受影响；capture 标志也排除预览/编辑辅助。不会把别的局部结果再拍进来 | `editor-app/app/product/editor_lighting_bake_inputs.cpp:109–112`；`engine/rendering/render_runtime/hdr_cube_capture.cpp:78–84`；`engine/rendering/pipelines/forward/forward_render_pipeline.cpp:529–532,759–760` |
| 反弹次数 | 新的局部捕获是一层环境记录，不是多轮局部探针迭代；捕获中的表面仍可含已发布的全局 IBL。不能把它说成完整的多反弹 GI 求解器 | 上一行及环境输入行；`editor-app/app/product/editor_lighting_bake.cpp:216–222,238–267` |
| 探针盒、priority、blend | 它们进入结果元数据与运行时选择/视差校正；捕获相机只接收 capture positions 和 cube size，不接影响盒 | `editor-app/app/product/editor_lighting_bake_inputs.cpp:101–106`；`engine/rendering/render_runtime/hdr_cube_capture.h:28–33` |

**推论：仅用“修改物体的 AABB 与探针影响盒相交”不正确。** 上表的 1000 m 捕获裁剪与影响盒是不同范围。
它至少漏掉：盒外可见的墙/发光物；移出盒子的旧物体位置；盒外投影到可见表面的阴影遮挡物；
全局灯光/环境变化；共享材质或纹理变化；父节点变换引起的后代移动。
甚至“只与六面捕获视锥相交”也不能单独排除阴影依赖。
依据：上述几何、阴影、环境路径，以及父变换的世界矩阵参与 AABB 计算。

**建议：** 几何与材质先用捕获范围和修改前/后 bounds 做保守失效；方向光、环境、无法分类的源变更按全部失效。
不要先用小影响盒换取看似漂亮但漏更新的数字。Sponza 的探针彼此相近、far=1000 m，
保守范围很可能仍覆盖全部探针；实际可减少多少要由依赖分布决定，不由 probe 盒的尺寸决定。

### A3. 变更信息现在在哪里

| 能取得什么 | 已有边界与缺失 | 依据 |
|---|---|---|
| 实体 ID、组件类型、属性名 | Inspector 地址携带 SceneEntityId、componentTypeHash、propertyName；命令执行点知道修改对象。Bake 目前只读序号，没有订阅这些细节 | `editor-app/app/product/projection/editor_inspector_projector.cpp:257–266`；`editor-app/app/product/interaction/editor_scene_edit_coordinator.cpp:950–961`；`editor-app/app/product/editor_lighting_bake.cpp:625–643` |
| 当前世界 bounds | 可由 mesh 本地 bounds 与更新后的 LocalToWorld 计算；已有 renderer/picker 消费这个计算 | `engine/rendering/scene_renderer/render_scene_source.cpp:193–207`；`editor-app/app/workbench/viewport/editor_viewport_picker.cpp:155–169,475–479` |
| 修改前/后世界 bounds | 目前没有 CommandStack 统一输出这种事件；其公共合同只给序号和 Apply/Revert。Transform/属性事务持有的前值、删除前仍存在的实体可用于生成，但必须在真实写入边界记录；改完或删完再扫描无法恢复旧 bounds | `engine/ui/editor_framework/editor_command_stack.h:40–63`；`engine/ui/editor_framework/editor_transaction.cpp:35–61,79–88`；`editor-app/app/product/interaction/editor_scene_edit_coordinator.cpp:950–961` |
| 共享资源变化 | 已有 rebound AssetId 通知与整份冻结依赖表；目前折叠成一个 assetInputsChanged bool，没有按 probe 分组 | `editor-app/app/product/editor_domain_session.cpp:485–495`；`editor-app/app/product/editor_lighting_bake.cpp:803–838` |
| 新鲜度/发布 | SourceRevision 是序列化整份 Scene 的摘要；Current 同时检查文档代际、SourceEditSequence、源 Scene 身份和依赖 locator。局部重烘不能只改 Request 的循环，还须定义“旧但不受影响”的结果如何保持有效、怎样整帧合并和发布 | `editor-app/app/workbench/document/editor_scene_document.cpp:142–150,164–165`；`editor-app/app/product/editor_lighting_bake.cpp:82–102,593–619,681–753` |

**建议：** 在既有事务/命令边界形成带身份的变更事实，并区分“任务代际”和“每探针输入有效性”。
删除、Undo/Redo、失败残留变更、父级后代、资源重绑定都须进入同一规则；不让 Bake 自己猜 UI 最近编辑了什么。
局部有效性与发布 provenance 的合同由维护者裁定后，再确定数据结构。

### A4. Release Sponza 测量

本地程序复用当前 `RealModelComparison → LightingBake → HdrCubeCapture → Forward → CPU GGX → 完整预览上传`
路径，只在验证目录复制场景驱动，改变探针数量与 shared jobs worker 数；没有修改仓内测试。
原驱动位置：`tests/integration/rendering/test_gpu_real_model_e2e.cpp:2266–2283,2434–2454,3021–3037,3468–3487`。
局部驱动：`build/verification/gap-closure/measure_sponza_bake.cpp:2282–2283,3470–3487`。

工况：MSVC `/O2 /DNDEBUG`，Ryzen 7 7700，Vulkan，16 个 dedicated workers（含 owner 共 17 contexts），
512² 编辑视图、30 帧预热、sample stages=16/64/256，Sponza 经当前 QUICK 源导入路径；导入时间不在下表内。
“全部”定义为本地测量场景的 8 个探针；位置见局部驱动 centers/captures 数组。
单探针取柱廊原捕获点 `(0,-4.2,3.7)`。机器/参数记录：`build/verification/gap-closure/environment.json:2–18`；编译参数：同目录 `compile_sponza.rsp:1`。

| cube 尺寸 | 1 个探针：首个完整 / 最终完整 | 全部 8 个：首个完整 / 最终完整 |
|---|---:|---:|
| 128² | 0.100 / 0.228 s | **0.130 / 0.640 s** |
| 256² | 0.068 / 0.571 s | **0.246 / 2.149 s** |

计时起点在 Request 前，终点为协调者报告最终完整阶段（含上传帧提交确认及完整快照切换，不等 GPU token 退休）；**不含 WriteSession 落盘和 ProjectAssets catalog 采用**。
这不是 T-D02 的完整“写入并采用”验收。每档一次运行，不据此拟合 1→8 的线性提速模型。
出处：`build/verification/gap-closure/sponza-1.log:68–78`、`sponza-256-1.log:68–78`、
`sponza-eight-128.log:68–78`、`sponza-eight-256.log:68–78`（后面三者同目录）。8 个探针均记录 **48 个捕获面**、最终 256 samples；FP16 输出在各自 `baked/`。
此驱动把 Sponza 放在一个 MeshRenderer 实体中，不能拿它代表细分实体的失效分布：
`tests/integration/rendering/test_gpu_real_model_e2e.cpp:3366–3383`；下文 B 单独测编码。

### A5. 其他引擎的重捕获时机（事实）

| 引擎/模式 | 一手资料确认的行为 | 未确认的部分 |
|---|---|---|
| Unity Baked / Custom / Realtime | Baked 可由 probe Inspector 的 Bake 或 Lighting 的 Generate Lighting 生成；Realtime 的 On Awake / Every Frame / Via Scripting 是另一组运行时刷新策略。HDRP 另有 On Enable / On Demand 等管线特定规则 | 没有据这些 API 推导出“编辑任意物体会按影响盒自动重烘”；具体版本/管线的编辑依赖失效算法未核实。来源：[Unity Manual，一手](https://docs.unity3d.com/6000.0/Documentation/Manual/RefProbeTypes.html)、[RefreshMode，一手](https://docs.unity.com/en-us/engine/6000.5/script-reference/unityengine/rendering/reflectionproberefreshmode)、[HDRP 文档，一手](https://github.com/Unity-Technologies/Graphics/blob/master/Packages/com.unity.render-pipelines.high-definition/Documentation~/Reflection-Probe.md) |
| Unreal Reflection Capture | 官方描述捕获静态场景，编辑时更新以辅助摆放，运行时静态；指定 cubemap 后可用 Build Reflection Capture 重建 | 哪一种几何编辑触发哪些 capture 的精确失效算法未核实，不能拿“编辑时更新”当影响盒相交算法的证据。来源：[Epic 官方文档，一手](https://dev.epicgames.com/documentation/unreal-engine/reflections-captures-in-unreal-engine?lang=en-US) |
| Godot ReflectionProbe | UPDATE_ONCE 在下一帧启动、分后续六帧生成；transform 变化会更新，附近几何变化不会。UPDATE_ALWAYS 每帧更新 | 不把 Once 解释成 Duct 式自动作者烘焙。来源：[Godot 4.6 类参考，一手](https://docs.godotengine.org/en/4.6/classes/class_reflectionprobe.html) |

## B. 探针 BC6H 的 GPU 编码

### B1. 先测当前 CPU codec

Release 本地程序通过唯一 `texture_codec::EncodeImage(ImageView, BC6H_UFloat)` 编码，
按 face/mip 分派 shared jobs，16 dedicated workers，`grainSize=1`；SDK 不开启内部并行。
BC6H 使用 DEFAULT，而 BC7 才用 QUICK：`tools/texture_codec/texture_codec.cpp:73–101`；
接口：`tools/texture_codec/texture_codec.h:19–33`。
计时覆盖 dispatch、全部 EncodeImage、Wait 完成；不含读文件、jobs 初始化、capture、filter、写盘。

| 工况（完整 mip，含 2×2、1×1） | FP16 像素输入 | BC6H 像素输出 | 编码墙钟 |
|---|---:|---:|---:|
| 8×256²，9 mip / face，432 次调用 | 33,554,304 B | 4,195,584 B | **47.042374 s** |
| 8×128²，8 mip / face，384 次调用 | 8,388,480 B | 1,049,856 B | **11.208415 s** |

主测量使用 A4 本轮产出的 **8 个不同 probe ID、不同位置的 Sponza** 完整 FP16 烘焙包，两个尺寸分别捕获。
原始结果：`build/verification/gap-closure/sponza-bc6h-256.log:1–10`、`sponza-bc6h-128.log:1–10`（同目录）；
程序：`build/verification/gap-closure/measure_probe_bc6h.cpp:25–40`；运行脚本：`build/verification/gap-closure/run_eight.ps1:11–23`。
先导测量 46.250 / 17.630 s 也保留在 measurements.json：256² 用历史两份 Sponza 各重复四次，128² 用房间的四个 probe ID 的八份历史版本；不作为主对照。
不同 radiance 的块搜索成本不同，不把两档或两组之比解释为通用尺寸缩放定律。
**本机主测量两档均超过 10 s；这只是 CPU 编码阶段的事实，不恢复已经撤回的“取消片 4”裁定。**

### B2. 现在的数据究竟在哪里

| 阶段 | 所有权/格式 | 依据 |
|---|---|---|
| 六面捕获 | Forward 的 GPU scene color 是 RGBA16F；HdrCubeCapture 通过 GPU runtime readback ticket 等待退休后读回，把 half 解成 CPU float4 的 CubeRadiance | `engine/rendering/render_runtime/hdr_cube_capture.cpp:109–146,205–244` |
| GGX 完整阶段 | CPU `PrepareReflectionCube` 分配完整链；`PrefilterReflectionFace` 写 RGBA16F bytes；不可变 ReflectionProbeData 保留这些 bytes，GPU residency 再上传用于预览/场景采样 | `engine/rendering/render_assets/environment/cube_prefilter.cpp:81–108,110–168`；`engine/resource/resource_types/reflection_probe_resource.h:23–45`；`editor-app/app/product/editor_lighting_bake.cpp:238–270,502–537` |
| 发布 | CompleteResources → ProjectAssets::PublishReflectionBake → SubmitWrite，共享 jobs 中执行工具 publisher；owner 线程确认本次 receipt 和 catalog adoption 后关联 Scene 引用 | `editor-app/app/product/editor_lighting_bake.cpp:593–619,681–719`；`editor-app/app/product/editor_reflection_bake_assets.cpp:69–94` |
| DRFL 写盘 | 当前 DRFL **1**、固定头 104 B、像素 RGBA16F；publisher 通过 resource writer 把 recipe、sidecar、cube、index 放进一次 WriteSession Commit | `engine/resource/resource_types/reflection_probe_resource.cpp:23–25,89–106`；`tools/asset_database/reflection_bake_package.cpp:243–289` |

**推论：** 只把最后一次 CPU 编码换 GPU，并不能省去当前 capture 的 readback；最终 filter 输出已经在 CPU。
最小 GPU 编码方案仍需 FP16 CPU→GPU 输入与 BC blocks GPU→CPU 读回，以便写 DRFL；
把 filter 一并搬 GPU 是另一个范围，不能假装已具备。

### B3. 双后端 RHI：已具备与缺失

| 能力 | 当前事实 | 源码 |
|---|---|---|
| compute | 有 Compute stage 枚举；**没有公共 compute pipeline descriptor/CreateComputePipeline/Dispatch，也没有双后端对应实现**。当前不能通过 Duct RHI 执行候选 compute shader | `engine/rendering/rhi/rhi_bind_group.h:19–24`；`engine/rendering/rhi/rhi_pipeline.h:103–124`；`engine/rendering/rhi/rhi_device.h:336–367`；`engine/rendering/rhi/rhi_command_list.h:500–554`（完整命令接口）；全 `engine/rendering/` 符号检索无 ComputePipeline/Dispatch 实现 |
| storage image | RHI 有 TextureUsage::Storage 标志，但 Vulkan 支持 usage 白名单不含它，D3D12 显式拒绝。**当前没有能经公共路径写入的 storage texture 格式**，更不能写 BC6H UAV | `engine/rendering/rhi/rhi_resource_desc.h:378–389,847–855`；`engine/rendering/vulkan/vk_texture.cpp:51–70`；`engine/rendering/d3d12/d3d12_gpu_allocator.cpp:193–199` |
| storage buffer | 资源创建标志已分别映射到 Vulkan STORAGE_BUFFER、D3D12 ALLOW_UNORDERED_ACCESS；但 BindingType 只有 UniformBuffer / CombinedImageSampler，没有 storage buffer/image binding | `engine/rendering/vulkan/vk_buffer.cpp:16–33`；`engine/rendering/d3d12/d3d12_gpu_allocator.cpp:128–133`；`engine/rendering/rhi/rhi_bind_group.h:14–17,64–78` |
| 整数输出格式 | 当前 Format 枚举没有 R32G32B32A32_UInt；不能直接照搬候选的 RWTexture2D<uint4> 输出 | `engine/rendering/rhi/rhi_types.h:18–36`；外部 shader 见 B4 |
| BC buffer→texture | 已有 CopyBufferToTexture；两后端按 BC block row/pitch 上传，块内容可从 buffer 直接拷进 BC6H sampled texture，**不需要把 BC6H 开成 render target/storage image**。这不等于已有 shader 写 buffer 的能力 | `engine/rendering/rhi/rhi_command_list.h:499–505`；`engine/rendering/vulkan/vk_command_list.cpp:656–715`；`engine/rendering/d3d12/d3d12_command_list.cpp:908–949` |
| format capability | 当前查询 sampled / linear filter / cube；没有 storage-format 查询合同 | `engine/rendering/rhi/rhi_device.h:92–96,150–151` |
| 读回 | 已有 ReadbackTicket/lease/退休、纹理→buffer 与退休后 ReadBuffer/ReadReadback；公共 CommandList 还没有通用 buffer→buffer copy。GPU storage buffer 输出要读回，仍需补齐该记录路径或另定可支持的输出形态 | `engine/rendering/gpu_runtime/gpu_runtime.h:568–584`；`engine/rendering/rhi/rhi_device.h:305–323`；`engine/rendering/rhi/rhi_command_list.h:493–513`；`engine/rendering/render_runtime/hdr_cube_capture.cpp:205–244` |

### B4. 候选：算法、SDK 后端与 shader 编译要分开看

以下均为上游一手资料；速度/质量是**上游报告，不是本机实测**。本轮未安装、运行或移植任何 GPU encoder。

| 候选 | 许可证、档位与上游质量/速度 | 双后端接入事实/限制 |
|---|---|---|
| DirectXTex compute BC6H / BC7 | MIT，复制/分发须保留许可和版权。BC6H shader 有 14 个候选 mode 与多阶段搜索；官方称 DirectCompute 比 CPU 快，但所查资料未提供可复用的确定 ms/PSNR 数字，标为**未核实**；BC7 QUICK 不能直接当作 BC6H 的档位 | GPU `Compress(ID3D11Device*)` 使用 D3D11 immediate context；官方明确 GPU API 不支持 DX12/Linux/WSL。本仓 default-features=false 未启用 dx11。因此不能直接调用它实现 Duct Vulkan/D3D12。可研究移植 HLSL 算法，经自己的 RHI 调度；不是让 engine 依赖 DirectXTex。来源：[API，一手](https://github.com/microsoft/DirectXTex/wiki/Compress)、[BC6H shader，一手](https://raw.githubusercontent.com/microsoft/DirectXTex/main/DirectXTex/Shaders/BC6HEncode.hlsl)、[MIT，一手](https://raw.githubusercontent.com/microsoft/DirectXTex/main/LICENSE)；本仓 `vcpkg.json:18–21`、`extern/vcpkg/ports/directxtex/vcpkg.json:28–38` |
| knarkowicz GPURealTimeBC6H | README 提供 public domain / MIT 双选，独立 LICENSE 为 MIT。Fast：256²×6 **0.02 ms**，Quality：**0.528 ms**，NV P4000；没有注明全 mip、上传/读回/提交成本。Fast 用 mode 11，Quality 加 mode 2/6 搜索。上游 RMSLE 示例 Atrium 为 Fast .0074 / Quality .0066 / DirectXTex .0079，不是 PSNR | HLSL 为输入 Texture2D、输出 RWTexture2D<uint4>；shader 本体没有 D3D11 host API 依赖，但当前 RHI 缺 compute/storage/UInt4 纹理，原样不能运行。需适配资源绑定、尾 mip 及输出布局。来源：[README，一手](https://raw.githubusercontent.com/knarkowicz/GPURealTimeBC6H/master/README.md)、[shader，一手](https://raw.githubusercontent.com/knarkowicz/GPURealTimeBC6H/master/bin/compress.hlsl)、[LICENSE，一手](https://raw.githubusercontent.com/knarkowicz/GPURealTimeBC6H/master/LICENSE) |
| Compressonator GPU | AMD MIT，保留许可。框架列 CPU/HPC/OCL/DirectX Compute/Vulkan 类型，通用质量字段 .05…1；这不是每个后端/codec 都实现的保证。官方 release notes 区分 GPU hardware extension 与 compute：前者不支持 BC6H；历史 DX11 的 BC6/7 复用 DirectXTex shaders，OpenCL BC6 未完成。当前可比 BC6H GPU ms/PSNR 和各质量参数的生效范围**未核实** | 不能把“Vulkan viewer/decoder”当作“BC6H Vulkan encoder”。其 host/plugin 框架不是 Duct RHI；所查资料未证明有现成、可双后端直接接入的 BC6H kernel。HLSL 部分原则上可研究 DXC→SPIR-V，OpenCL 源不能按现有 GLSL/HLSL 流水直接编；候选具体原文编译未核实。BC6 kernel 头另有 quality/performance/mode mask，默认 quality=1；原 GPU 后端对这些字段的生效映射仍未核实。[kernel 头，一手](https://raw.githubusercontent.com/GPUOpen-Tools/compressonator/master/cmp_core/shaders/bc6_encode_kernel.h)。来源：[框架，一手](https://compressonator.readthedocs.io/en/latest/developer_sdk/cmp_framework/index.html)、[发布记录，一手](https://github.com/GPUOpen-Tools/compressonator/releases)、[AMD GPU 路径说明，一手](https://gpuopen.com/learn/compressonator-4-0-utilize-the-power-of-gpu-based-encoding/)、[许可，一手](https://raw.githubusercontent.com/GPUOpen-Tools/compressonator/master/license/license.txt) |

**工具链事实：** DXC 官方支持 `-spirv`，HLSL compute 可以生成 SPIR-V，不是技术上必须再写一份 GLSL。
但本仓当前 Vulkan 校验入口重新编译 `.comp.glsl`，DXIL 从已记录的 HLSL 产物校验；
没有现成的“HLSL compute → 两后端 package”产品入口。本轮没有编译上述候选，原文能否不修改通过本仓 ABI 仍是**未核实**。
依据：[DXC 官方 SPIR-V 映射，一手](https://github.com/microsoft/DirectXShaderCompiler/blob/main/docs/SPIR-V.rst#vulkan-specific-options)；
`tools/validate_shaders.py:24–31,256–264,496–525`；`tools/compile_dxil_fixture.ps1:23–35`。

**建议：** 第一候选为 GPURealTimeBC6H 的 Quality，先用真实数据验证，不承诺上游速度能直接兑现。
它的算法和两档边界清楚；DirectXTex CPU 保留为质量参照。先裁定最小 compute/storage-buffer/读回能力，
再裁定这个新增 compute shader 是否用单份 HLSL 经 DXC 生成两种产物，避免双份位打包算法漂移。
这会改变着色器构建路径，不能作为普通局部实现细节偷偷加入。

### B5. 质量比较方案（只写方案）

**建议的后续实验：** 固定本轮真实 8 探针 FP16 全 mip；CPU DEFAULT 与每个 GPU 档位分别编码，
所有 BC6H 统一经现有 codec CPU 解码。必须同时计算：

1. 各自解码结果对原 FP16 的 RGB MSE/PSNR；HDR peak 固定取整个测试集原 FP16 的最大有限 RGB（所有 encoder/mip 共用），
   `PSNR=10 log10(peak²/MSE)`，同时保留 peak，不能默认 HDR peak=1。
2. GPU 解码对 CPU 解码的 PSNR，只表示两个 encoder 的差异，不能代替第 1 项的准确度。
3. 分 probe/face/mip 报告，给 texel 加权总值、最差值与暗部 `log2(1+RGB)` RMSE；alpha 不计入 BC6H。
4. Vulkan/D3D12 分别测 kernel、输入上传、块读回、发布采用，复查尾 mip、边界块与高亮/金属反射图像。

现有 codec 解码入口可用：`tools/texture_codec/texture_codec.cpp:115–135`；
环境质量计算先例：`build/verification/t1-texture-compression/slice3/quality.cpp:18–28`。
质量阈值和最终档位待裁定；本轮没有 GPU 编码结果或 GPU PSNR。

## C. 同一张源图只编码一次

### C1. 现有身份与引用

| 事实 | 位置 |
|---|---|
| glTF image 共享信息没有从源文件消失：ImageUri 从 texture.image 取外部 URI；内嵌/data URI 以 `*imageIndex` 表达。MaterialSlotInfo 仅保留各角色 URI，不给图像建立独立的持久资产身份 | `tools/asset_importer/gltf_mesh_import.cpp:38–44,105–120`；`tools/asset_importer/mesh_import.h:27–45` |
| 真正失去共享机会的是材质×角色输出循环：每个 slot 解码、生成 mip、PrepareAsset，再排编码任务；唯一现成共享是同一材质内 Occlusion 与 MR 的 URI 相同 | `tools/asset_importer/material_asset_output.cpp:379–418,453–508,573–612` |
| texture AssetId 是源 glTF 的 `.ductmeta` 中 `角色前缀:materialSlot` 对应的随机 UUID；不是源图 hash，也不是 ArtifactId。已有 key 会复用 UUID | `tools/asset_database/asset_database.cpp:670–707,779–791`；`engine/resource/asset_kind_registry.cpp:79–88` |
| 当前重导入还记录 material slot/name/alpha 的匹配合同，不是 image 身份表；无法匹配会 NeedsRemap | `tools/asset_importer/project_asset_import.cpp:97–140` |
| 材质 Ref<TextureResource> 存 AssetId；普通 MeshRenderer 场景引用 mesh/material ID，纹理多经 material 间接到达。反射资产扫描也检查材质中的 TextureRefs | `engine/resource/resource_types/material_resource.cpp:106–137`；`engine/scene/components/mesh_renderer.h:12–22`；`editor-app/app/product/editor_asset_references.cpp:287–303` |
| 缩略图 cache key 包含 AssetId、源内容与 ArtifactId；BC 资源加载后先解码 | `editor-app/app/product/editor_texture_thumbnail.cpp:111–150` |
| manifest 依赖边是 material AssetId → texture AssetId，usage 保留 BaseColor/Normal/MR 等角色 | `tools/asset_importer/material_asset_output.cpp:558–569` |
| assets.json / source meta / catalog 同时持有身份、kind、slot、subassetKey、latest artifact locator；不能只改材质引用后留下旧的身份表。已有 AssetId 对不同 kind/slot/key 会拒绝 | `tools/asset_database/asset_database.cpp:335–341,820–842,1088–1110` |

**推论：** 直接把 key 改成“源图+角色编码”再重导入，旧 `.ductmeta` 里没有新 key，会生成新 GUID。
生成器能让本次输出的材质指向新 ID，但已有持久引用、缩略图键和目录依赖不会自动成为正确迁移。
多个旧 ID 合成一个 ID，不可能同时保留全部旧 GUID 的唯一资产身份。
此外，同为 BC7 sRGB 的 BaseColor/Emissive 在当前注册表中是不同 kind；“同格式”不等于当前身份合同允许互换。
依据：上表 key 分配、kind/slot 校验、材质/目录引用路径。

### C2. Sponza 的实际重复量

离线枚举当前源 glTF 的 image URI+实际目标格式；逐输出核对 DTEX v3 尺寸、mip 数和文件长度；
按导入循环顺序把此前 QUICK/16-worker 的逐 mip 时长归回纹理。
算法依据：`tools/asset_importer/material_asset_output.cpp:398–418,466–469,580–591`；
DTEX 头：`engine/resource/resource_types/texture_resource.cpp:253–263`。
程序：`build/verification/gap-closure/analyze_texture_sharing.py:7–30`；计数：`build/verification/gap-closure/sponza-texture-sharing.json:3–14`；逐纹理明细在同目录 `.csv`。

| 格式 | 当前输出数 | URI+格式唯一组合 |
|---|---:|---:|
| BC7 sRGB | 25 | 25 |
| BC7 UNorm | 24 | 20 |
| BC5 UNorm | 24 | 24 |
| 合计 | **73**（49 BC7 + 24 BC5） | **69**（45 BC7 + 24 BC5） |

重复的是 MR：`7815564343179553343.jpg` 被 slots **14/15/16** 共用，
`466164707995436622.jpg` 被 **17/18/19** 共用；一共可省 4 次完整纹理编码。
当前不是只重复 15/16：14 也在同一组。出处：`build/verification/gap-closure/sponza-texture-sharing.json:27–56`，其源路径在同文件第 2 行。

若真正合并输出资产，全 mip DTEX 文件总量 **100,667,308 → 95,074,684 B**，减少 **5,592,624 B（5.33 MiB，5.56%）**；
像素 payload 减少 5,592,512 B，余下差额是 4×28 B 文件头。
这不含模型/材质/manifest，也没有把重导入遗留的旧 cache 文件算成已回收。
依据：`build/verification/gap-closure/sponza-texture-sharing.json:15–22` 与 `engine/resource/resource_types/texture_resource.cpp:253–263`。

**估算，不是新的 cook 实测：** QUICK 逐调用累计编码工作 **667.837 → 630.475 worker-seconds**，减少 **37.362 worker-seconds，5.59%**。
按此前 47.359 s 编码墙钟等比例估算约省 **2.65 s**，完整 cook 的 55.997 s 约为 **53.35 s**；
调度尾部和解码/mip/写盘会影响实际值，不能把 37.362 worker-seconds 当作墙钟节省。
依据：`build/verification/gap-closure/sponza-texture-sharing.json:23–26`；原始 `build/verification/t1-texture-compression/slice2/bc7-measurement/quick-16-workers/encoding.csv`、`timing-summary.json:24–43`。

**建议：** 优先在一次导入内复用“源图+实际编码语义/profile”的解码、mip 和编码工作，先保留现有 AssetId 与引用合同。
若还要把磁盘/驻留也合并成 69 个资产，则作为明确的资产身份变更裁定，处理旧 ID→新 ID 的引用迁移；
不要把“只编码一次”偷偷升级成“旧 GUID 全部换掉”。Sampler/UV 继续属于各材质绑定，不能一起合并丢失。
依据：`gltf_mesh_import.cpp:47–102`、`material_asset_output.cpp:403–410`。

## D. HDR 卷积移到 C++

### D1. Python 当前算法与耗时

| 阶段 | 已核实算法/参数 | 位置 |
|---|---|---|
| HDR 读取 | 自写 Radiance RGBE/RLE reader，解成 RGB float array | `tools/generate_ductenv_from_hdr.py:27–121` |
| 等距柱状图 → cube | 六面按像素中心构方向、归一化、球面坐标映射；latlong 双线性采样，水平环绕、竖直钳制 | 同文件 `:128–194,259–275` |
| irradiance | **不是 SH**；cosine-weighted hemisphere + Hammersley，输出 π×radiance 平均，单 mip；kiara 为 32²、128 samples | 同文件 `:231–239,279–310,611–617`；`resources/engine/kiara_1_dawn.ductenv.meta.json:18–28` |
| GGX prefilter | Hammersley importance-sampled GGX，N=V，按 N·L 加权归一化；roughness=mip/(mips−1)。mip0 从基础 cube 降采样，其余 mip 直接采源 HDR；kiara 256²、9 mip、64 samples | 同文件 `:242–255,315–393,618–627` |
| env 普通 mip | 各 face 2×2 box downsample；kiara env=1024²、11 mip。不是拿普通 mip 冒充 GGX 链 | 同文件 `:396–446,606–610`；上述 meta:18–28 |
| 依赖与执行 | Python 标准库，没有 NumPy/图像扩展依赖；卷积循环在 Python 单进程执行。随后写全 FP16 DENV v2 中间产物，调用已有 Release importer/codec 压缩 env 与 prefilter，irradiance 保持 FP16 | 同文件 `:6–14,603–657`；`tools/asset_importer/environment_compression.cpp:15–87` |

本轮以 Python 3.13.1 直接调用这些函数、同份本地 kiara 4096×2048 HDR、相同参数；没有重写资源。
实测：read **3.875 s**；1024 cube **15.148 s**；env mip+FP16 pack **5.969 s**；
irradiance+pack **2.901 s**；GGX+pack **42.863 s**；合计 **70.757 s**。
这些包含各阶段 pack，不包含 DENV 写盘和 BC6H 编码。
出处：`build/verification/gap-closure/measure_convolution.py`、`python-convolution-timing.json:2–8`。
片 3 的独立 Release BC6H 编码参考为 **208.940 s**，不能把它算作 Python 卷积：
`build/verification/t1-texture-compression/slice3/regenerate/` 的 importer `encode_seconds` 日志。

### D2. 环境数据可引用，不等于编辑器已有选择/导入工作流

| 事实 | 位置 |
|---|---|
| Scene 的 EnvironmentComponent 有 EnvironmentResource Ref 和 isActive；environment 是普通反射属性，能进入 Scene 的资产引用/序列化路径 | `engine/scene/components/environment.h:12–17`；`engine/scene/components/environment.cpp:6–11`；`engine/scene/serialization/asset_reflection_bridge.h:9–36` |
| renderer 解析活跃 Scene 环境，否则消费 ViewRequest 的 environment fallback；编辑器向请求提供 previewEnvironment | `engine/rendering/scene_renderer/render_scene_source.cpp:214–280`；`editor-app/app/render/editor_render_path.cpp:1243` |
| 当前 Inspector projector 仅处理 bool/int/float/float3/quat/enum/string，AssetId 类型进入 UnsupportedRow；**没有可用的 Environment 资产选择行**。不能把“Ref 可序列化”写成“用户已能在此选择” | `editor-app/app/product/projection/editor_inspector_projector.cpp:307–382,525–530` |
| registry 注册 environment_map→EnvironmentResource→`.ductenv`，无 imported-slot prefix；没有 `.hdr` 或 `.exr` 的源资产 kind | `engine/resource/asset_kind_registry.cpp:67–105` |
| 编辑器 Reimport 只接受 .gltf/.glb；现有 `--compress-environment` 入口只读已经卷积好的 DENV，不读 HDR。普通 importer 要求输出 .ductmesh | `editor-app/app/product/editor_project_assets.cpp:558–568`；`tools/asset_importer/main.cpp:171–219,300–309` |

因此，若下一批目标是“编辑器直接导入并选用 HDR”，还缺源资产导入/身份/profile 和实际作者选择通路，
不只是把 Python 函数翻译成 C++。本文只报告这项产品边界，不设计新 UI。

### D3. 能复用的预过滤路径是什么

**事实：现有探针预过滤是 CPU shared jobs，不是 GPU；局部探针也不生成 diffuse irradiance。**
产品直接调 PrepareReflectionCube / PrefilterReflectionFace，工作体在 CPU 循环里；反射描述只存一个 specular cube。
依据：`editor-app/app/product/editor_lighting_bake.cpp:238–270`；
`engine/rendering/render_assets/environment/cube_prefilter.cpp:81–168`；
`engine/resource/resource_types/reflection_probe_resource.h:23–37`。B3 的 compute 缺口同样适用。

**建议：** latlong→CubeRadiance 后复用这份 GGX 算法与 face jobs 调度，但先拆掉算法对 ReflectionProbeResourceDesc/probe identity 的输出耦合；
不能为环境伪造 probeId。irradiance 保留当前 cosine-convolution 与 π 约定，另补 C++ 实现；不顺手换 SH。
保留既有 DENV v2 writer 和统一 codec，engine/render_assets 不依赖 tools/texture_codec。
这条 CPU 路径不以 B 的 GPU compute 成功为前置条件。

### D4. 固定 vcpkg 中的 HDR/EXR 库

本仓 baseline/extern checkout 为 `8cc2c328d01d27914329cfc097abace97310bf39`；
manifest 已依赖 stb 与 CPU DirectXTex，没有 OpenEXR/TinyEXR/OpenImageIO/FreeImage 直接依赖：`vcpkg.json:4,18–21,49`。
以下“port 存在”与“本仓已经启用”分开。

| 库 | baseline 中版本/许可、能力事实 | 本仓状态/依据 |
|---|---|---|
| stb_image | 2024-07-29#1，MIT 或 public-domain；`stbi_loadf` 支持 Radiance HDR，不提供 OpenEXR reader | 已有依赖；`extern/vcpkg/ports/stb/vcpkg.json:2–8`；本地已安装头 `build/debug/vcpkg_installed/x64-windows/include/stb_image.h:279–307` |
| DirectXTex | 2026-05-07，MIT；CPU 有 LoadFromHDRMemory/File；OpenEXR 为可选 feature | 本仓 default-features=false，未开 openexr；`extern/vcpkg/ports/directxtex/vcpkg.json:2–7,60–65`；已安装头 `build/debug/vcpkg_installed/x64-windows/include/DirectXTex.h:621–626` |
| OpenEXR | 3.4.12，BSD-3-Clause，EXR 专用库 | port 有，本仓未声明启用；`extern/vcpkg/ports/openexr/vcpkg.json:2–15` |
| TinyEXR | 1.0.13，BSD-3-Clause，EXR load/save，依赖 miniz | port 有，本仓未声明启用；`extern/vcpkg/ports/tinyexr/vcpkg.json:2–10` |
| OpenImageIO | 3.1.12.0，BSD-3-Clause，多格式框架；port 依赖 OpenEXR 等 | port 有，本仓未声明启用；`extern/vcpkg/ports/openimageio/vcpkg.json:2–16` |
| FreeImage | 3.18.0#27，GPL-2.0/GPL-3.0/FreeImage 多许可；port 包括 OpenEXR 等解码依赖 | port 有，本仓未声明启用；`extern/vcpkg/ports/freeimage/vcpkg.json:2–22`；其具体 HDR 变体覆盖本轮未核实，不作为首选依据 |

**建议：** 如果目标只覆盖现有 `.hdr`，先用已经依赖的 stb HDR 浮点读取，不增加库；EXR 支持单独裁定。
选择 DirectXTex HDR reader 也必须留在 codec 实现侧，不能把 SDK 类型泄漏进 engine 公共头。

## E. Show 菜单的 Grid / Gizmos / Bounds（只报告事实）

### E1. 已有绘制和现有菜单不是同一完成度

| 对象 | 当前事实 | 出处 |
|---|---|---|
| Grid | 有正式 AnalyticGridPass，默认 visible=true；按视口投影选 XZ/XY/ZY 平面。Workbench 为各可见 slot 提交 config，Play 输出隐藏 grid | `engine/rendering/overlays/analytic_grid_overlay.h:42–57`；`editor-app/app/workbench/viewport/editor_viewport_controller.cpp:430–473`；`editor-app/app/workbench/editor_workbench.cpp:1500–1523` |
| 变换 Gizmo | 活动 slot 经 DomainSession→ToolManager→GizmoToolBase→editor_widgets Gizmo 绘制；取当前工具、选中对象和真实 view/proj；不是一个与图标相同的通路 | `editor-app/app/product/editor_domain_session.cpp:714–753`；`engine/ui/editor_tools/gizmo_tool_base.cpp:35–121` |
| 普通实体的选择提示 | 已有 object-mask selection outline；已定位的 box 线绘制专门遍历 ReflectionProbe。没有找到普通选中 mesh 的通用 AABB 线框绘制入口，不能把轮廓描边称为 Bounds 已完成 | `editor-app/app/workbench/editor_workbench.cpp:1526–1534`；`editor-app/app/product/composition/editor_scene_product_units.cpp:277–314` |
| 探针外/内框 | 当前选中且有效的 probe 绘外框，blendDistance 内缩得到内框；它是影响/过渡范围，不是 mesh 的通用 bounds | `editor-app/app/product/composition/editor_scene_product_units.cpp:295–314` |
| Show 三项 | Grid/Gizmos/Bounds 在菜单描述中仍是 reserved，占位禁用，原因 `Not available yet`；没有对应可执行 handler。Icons、Reflection Probes 才是已接线命令 | `editor-app/app/product/composition/editor_command_menus.cpp:205–211,380–389`；`editor-app/app/workbench/command/editor_command_router.cpp:491–527` |

### E2. 状态和 Profiler

| 事实 | 出处 |
|---|---|
| Icons、Reflection Probes 是 `ViewportController::views_[slot]` 的内存 bool，默认 true；gridConfig 也在每个 slot 的运行状态中。没有对应通用 gizmosVisible/boundsVisible 状态 | `editor-app/app/workbench/viewport/editor_viewport_controller.h:135–153`；`.cpp:30–48` |
| 持久化的 ViewportWorkspaceState 包含布局、renderModes、camera 等，不包含这三个 Show 状态或 Icons/Reflection Probes；因此不能说它们目前按项目持久化 | `editor-app/app/workbench/viewport/editor_viewport_state.h:22–39` |
| Profiler 使用 PrimaryOnly，即显示 slot 0；grid 的配置提交不因 PrimaryOnly 排除，所以仍可绘制 | `editor-app/app/workbench/editor_workbench.cpp:745–750,1514–1521`；`editor-app/app/workbench/viewport/editor_viewport_controller.cpp:75–85` |
| Profiler 不提交图标/标记拾取，但活动 slot 的 Gizmo 调用仍在 PrimaryOnly 判断之外；Reflection Probes 仍按 slot 0 开关及 Play/Wireframe/AO Only 条件显示 | `editor-app/app/product/composition/editor_scene_product_units.cpp:219–230`；`editor-app/app/product/editor_domain_session.cpp:1039–1057` |
| Profiler 的 Icons 命令禁用，原因为 `Not available in Profiler`；Reflection Probes 命令可执行并切 slot 0。Grid/Gizmos/Bounds 仍沿用 reserved 禁用，不存在 Profiler 特有开关合同 | `editor-app/app/workbench/command/editor_command_router.cpp:491–527`；`editor-app/app/product/composition/editor_command_menus.cpp:380–382` |

### E3. 业界先例，不转译成 Duct 设计

| 一手来源 | 已确认行为 |
|---|---|
| [Unity Grid Snapping 手册](https://docs.unity3d.com/cn/2022.3/Manual/GridSnapping.html)、[Gizmos 菜单参考](https://docs.unity.com/en-us/engine/6000.0/manual/unity-editor/editor-windows-views-reference/gizmos-and-handles/gizmos-menu) | Grid visibility 与 grid snapping 不是同一个开关；Gizmos 菜单可分别控制组件图标/辅助图形，以及 Selection Outline/Selection Wire。后者是选中网格线框，不是通用 AABB。资料没有据此定义一个与 Duct Bounds 完全等价的开关 |
| [Unreal Viewport Show Flags](https://dev.epicgames.com/documentation/en-us/unreal-engine/viewport-show-flags-in-unreal-engine) | Grid 显示网格；Mode Widgets 控制变换操纵器；Bounds 显示选中对象 bounds；Billboard Sprites、Selection、Light Radius 等另有条目。这里的 Gizmo/辅助绘制不全被一个标志统一包含 |
| [Godot 4.4-stable 编辑器源码](https://github.com/godotengine/godot/blob/4.4-stable/editor/plugins/node_3d_editor_plugin.cpp#L3433-L3479) | 每个 Node3DEditorViewport 分开处理 View Gizmos、View Transform Gizmo、View Grid，前两类的分离是显式的；gizmos/grid 通过相机辅助层切换。get_state/set_state 保存这些 viewport 标志（同文件 3890–3907、3982–3984）。本轮未找到等价的独立“选中 AABB 显示开关”，标为未核实 |

E 的命名、默认值、布局、开关覆盖哪些辅助图形由维护者裁定，本文不给推荐。

## F. 通用数值行显示 NaN/Inf（只报告事实）

### F1. 当前不是显示成 `nan`，而是在格式化之前拒绝

| 路径 | 显示 / 拖动 / 输入事实 | 依据 |
|---|---|---|
| Inspector 投影 | float/float3 反射值原样存入 row，没有在 projector 将非有限值替换成显示字符串 | `editor-app/app/product/projection/editor_inspector_projector.cpp:327–350,467–506` |
| Inspector surface | ValidateModel 遍历全部 row；float、float3、color、rotation 的有限性检查失败返回 InvalidData。Draw 在绘制前 `DUCT_TRY(ValidateModel)`，因此是**整个 Inspector Draw 返回错误**，不是只少画一格；折叠组也没有豁免该校验 | `engine/ui/editor_surfaces/editor_inspector_surface.cpp:1043–1083,1127–1178` |
| NumberField | 在 DrawInsetSurface、NumberEdit 和 to_chars 前先要求 finite value；NaN/Inf 不会走正常展示或拖动路径。禁用字段也没有忽略 finite 检查 | `engine/ui/editor_widgets/duct_number_field.cpp:17–24,64–101,103–112` |
| 正常格式化 | NumberField 用 to_chars fixed+precision；文字编辑由 NumberEdit 的原生输入处理。格式化本身不是当前非有限值失败的第一处 | `engine/ui/editor_widgets/duct_number_field.cpp:103–112`；`engine/ui/dgui/dgui_controls.cpp:1780–1839` |
| 底层拖动 | NumberEdit 同样先拒绝非有限 current/min/max/step；没有“从 NaN 拖回正常值”的既有路径 | `engine/ui/dgui/dgui_controls.cpp:1668–1679,1737–1768` |
| 文字输入 | 十进制语法不接受 `NaN`/`Inf`；from_chars 的失败、非有限或溢出解析均拒绝。无效文字结束时恢复手势初值并 cancel，不提交弹窗 | `engine/ui/dgui/dgui_controls.cpp:1616–1653,1796–1839` |

以上为源码返回链；真实损坏值的 editor 恢复画面未实测。
此前“Reflection 状态行可显示 Invalid value”与“整个 Inspector 能继续画完”必须分开：
状态行能被 projector 构造，但旁边数值行拒绝后，整个 surface Draw 仍会失败。

### F2. 哪些已有字段涉及这个数据域

| 字段/状态 | 当前事实 | 依据 |
|---|---|---|
| ReflectionProbe | captureOffset、blendDistance 为浮点；世界盒还依赖 Transform。ComputeReflectionProbeVolume 明确检测非有限 center/edges/capture/bounds/blend，给 InvalidValue；Freeze 跳过这些 probe | `engine/scene/components/reflection_probe.h:14–19`；`.cpp:19–32`；`editor-app/app/product/editor_lighting_bake_inputs.cpp:94–100` |
| Reflection 状态 | InvalidValue 格式化为 `Invalid value`，带 warning 的只读文本行；聚合状态跳过 invalid，全部 invalid 返回空 Lighting 段 | `editor-app/app/product/editor_lighting_bake.cpp:873–885,936–955`；`editor-app/app/product/projection/editor_inspector_projector.cpp:222–238` |
| Transform | position/scale 为 float3，rotation 为 quaternion；都进入 Inspector 数值/旋转行及其有限性校验 | `engine/scene/components/transform.cpp:3–6`；`editor-app/app/product/projection/editor_inspector_projector.cpp:336–350`；`engine/ui/editor_surfaces/editor_inspector_surface.cpp:1057–1083` |
| DirectionalLight | color、intensity、ambientStrength、shadowDepthBias、shadowNormalOffset、shadowDistance 都是浮点字段；整数字段（如 probe priority）与 checkbox 不具有 NaN 域 | `engine/scene/components/light.h:8–15`；`engine/scene/components/light.cpp:3–11` |
| Camera | fovY、nearPlane、farPlane、orthoSize 是浮点，走相同通用数值路径 | `engine/camera/camera_component.h:34–42`；`editor-app/app/product/projection/editor_inspector_projector.cpp:297–304` |

这些字段的 C++ 类型可由程序写入 IEEE 特殊值；正常 NumberField 编辑不能输入它们。
具体损坏磁盘文件能否绕过各 loader/serializer 进入 World：**未核实**。
E、F 均不在本轮修改 UI、交互或有限值合同。

## 待裁定问题（A–F）

下表是范围/领域合同选项，不是实施授权。**“建议”仅适用于 A–D；E、F 不给推荐或界面方案。**

| 编号 | 要裁定什么 | 候选选项与代价 |
|---|---|---|
| A-D01 | “受影响”的正确性界限 | ①捕获/阴影依赖的保守集合，全局输入全失效：可靠但紧凑场景可能仍全烘；②精确可见性/遮挡依赖追踪：减少冗余，但要覆盖移动前后、阴影和共享资源；③人为限制捕获距离/层：可缩小集合，但会改变画面合同。**建议①先建立正确变更链，不用影响盒近似冒充依赖** |
| A-D02 | 局部结果的新鲜度与发布 | ①任务代际+每探针输入有效性，合并完整快照：需定义保留成员的 provenance；②继续场景级序号全失效：实现不变但达不到局部重烘目标。**建议①**；不能把旧像素简单改写成新版本而不验证依赖 |
| B-D01 | GPU encoder 候选与质量档 | ①GPURealTimeBC6H Fast；②其 Quality；③移植 DirectXTex compute；④先核实 Compressonator 具体 kernel。各自代价见 B4。**建议先验证②对真实 FP16 的质量与总延迟，最终档位仍由维护者决定** |
| B-D02 | 先补多少 RHI 能力 | ①最小 compute+storage buffer+buffer copy/readback：覆盖块编码但需要适配 uint4 texture 输出；②同时扩 storage image/UInt4 格式与查询：范围更大，可接近原 shader。**建议①按实际消费者补齐**，不因有 Storage 枚举就绕过资源管理者 |
| B-D03 | 新 compute 的源语言/构建合同 | ①GLSL+HLSL：沿用现行两套源，位打包重复；②单 HLSL 经 DXC→DXIL/SPIR-V：少一份算法，但需补构建/反射/校验及 Linux 编译器合同。**建议②限定新增 compute，需明确批准** |
| B-D04 | GPU 质量及完成时限 | ①先按 B5 测到数值后定最低质量；②先给 PSNR/暗部/最差 mip 阈值。没有数据时不能保证 ≤10 s。**建议①**，计时仍以请求接受→写盘并采用为最终口径，四段分列，不降低质量凑时间 |
| C-D01 | 复用编码还是合并身份 | ①保留 73 个 UUID，只复用 69 份编码工作：无引用迁移，磁盘/驻留可能仍重复；②真正 69 个资产：需旧 ID 映射、材质/场景/依赖/catalog 迁移；③只让新项目采用：两种身份合同长期并存。**建议先①；如要求磁盘共享则明确批准②的身份迁移** |
| C-D02 | 共享 key 的稳定范围 | ①源 glTF 身份+image 身份+角色处理/profile：跨材质可共享，仍需定义重排/重命名；②跨源内容共享：还需独立持久身份与资源归属，不能拿内容 hash 代替 UUID。**建议①，不扩大到跨项目内容寻址** |
| D-D01 | HDR C++ 化的交付范围 | ①现有离线 CLI，stb HDR→CPU cube/irradiance/GGX→codec→DENV2：不新增库，仍无编辑器导入选择；②连同编辑器资产身份/导入/选择闭环：需另定产品接线。**建议先①，②另列验收边界** |
| D-D02 | 是否首批支持 EXR / 是否同时 GPU 卷积 | ①只做当前 Radiance HDR+CPU shared jobs：可复用现有依赖；②加 TinyEXR/OpenEXR：新增依赖/格式验证；③加 GPU 卷积：依赖 B 的 compute 基础并需新的算法一致性验证。**建议①，不把不存在的 GPU irradiance 当作已完成前置** |
| E-D01 | 三个已占位 Show 项的领域语义和范围由谁定 | ①维护者选定某一引擎的对应语义，再给 Duct 明确合同：需处理各引擎对 Gizmos/Transform Gizmo/Bounds 的区别；②维护者给独立合同：需逐项明确控制对象、视口范围、持久化、Profiler 行为；③继续占位：现有绘制与菜单状态维持分离。本文不选择、不设计布局/名称/默认值 |
| F-D01 | 通用数值的展示数据域是否扩大 | ①保持 finite-only：继续有整份 Inspector 返回错误的限制；②允许非有限值进入展示域，仍禁止提交非有限编辑：须由维护者另定展示和修复交互合同，并协调 projector/surface/NumberField 的检查；③更广泛的数据修复策略：还涉及各资源/Scene loader 的接受边界。本文不选择，不给文字/颜色/控件形态或交互推荐 |

摩擦/缺口：GPU compute/storage 只有部分枚举和分配标志、尚无可执行公共路径；环境资产引用未接成可选 Inspector 行；NaN/Inf 会让整个 Inspector Draw 返回错误。候选 GPU encoder 本机质量/时延和完整落盘采用时限待裁定后的实施验证。

## 裁定

> 以下为维护者 2026-10-22 的裁定原文，覆盖上文待裁定选项；片 1–4 已收下，片 5 已完成实施与验证；片 6 已由维护者授权实施并完成自动验证，当前停下等待本片确认。当前 compute 合同见 `docs/architecture/01-core/03a-rendering-rhi.md`，本调研事实保留调研时点。

【A：不做】
在文档中写明理由：Sponza 全量重烘的实测（8×256² 2.149 s、8×128² 0.640 s）；正确的依赖判定必须保守（far=1000 m、阴影投射者），室内基本会全部失效；收益小于实现代价。
不改任何代码，Auto Bake 继续全量重烘。

【片 1：Inspector 数值行显示非有限值（F-D01 选②）】
合同：非有限值可以进入展示，提交的编辑仍只能是有限值。
1. ValidateModel 和 NumberField 不再因 NaN/±Inf 而失败，整个 Inspector 正常绘制。min/max/step 仍然要求有限值。
2. 显示：字段内显示 NaN、Inf 或 -Inf，不带单位后缀；文字颜色使用与 Reflection 状态行 "Invalid value" 相同的警告色。
3. 交互：
   - 非有限值的字段不能拖动调值，悬停时不显示调值光标，拖动不产生任何编辑；
   - 单击进入文字编辑，初始文字全选，输入后替换；
   - Enter 提交，只接受有限值；无效输入沿用现有规则，恢复原值并取消；Esc 取消；
   - 滚轮仍然不编辑。
4. 向量行逐轴处理，正常的轴照常可拖动、可编辑。
5. 旋转行：只要四元数中有非有限分量，三个欧拉角字段都显示 NaN。在任意一个轴输入有限值并提交时，其余两轴按 0 处理，得到一个合法旋转。
6. 颜色行：只要有非有限分量，色块位置改为显示文字 Invalid（警告色）。单击打开现有取色器，初始颜色为 (0,0,0,1)，提交后得到一个有限颜色。
7. 测试：分别把 Transform.position.y、Transform.rotation、DirectionalLight.color 设为非有限值：
   - Inspector 绘制成功，对应字段显示上述文字；
   - 通过文字输入提交后得到有限值，并且可以撤销。
   现有测试中断言"非有限值会让 Inspector 失败"的用例按新合同修改，交付时逐项说明。

【片 2：Show 菜单（E-D01 由我定）】
1. 删除 Gizmos 菜单项和 duct.command.view.show.gizmos，同时清掉 handler、测试、文档中的残留。
   理由写进文档：变换手柄由当前工具控制，探针框只在选中时出现，没有独立的控制对象。
2. 菜单顺序：Grid、Icons、Reflection Probes、Bounds。
3. Grid：
   - 控制该视口的 AnalyticGridPass，按视口独立设置，默认开启；
   - 在 Profiler 页面可用，作用于 slot 0；
   - Play 输出中仍然不画网格（保持现状）。
4. Bounds：
   - 按视口独立设置，默认关闭；
   - 对选中实体中带 MeshRenderer 的，各画一个世界 AABB 线框。计算方式与 picker/renderer 相同（mesh 本地 bounds × LocalToWorld），不合并子级；
   - 在 Hierarchy 中被隐藏的实体不画；
   - 颜色用 style_.text，线宽与探针框相同，用 Canvas 画在最上层，不做深度遮挡；
   - Play 中不画；
   - 在 Profiler 页面禁用，禁用原因为 "Not available in Profiler"（与 Icons 相同）。
5. 这四个 Show 状态都只存在内存中，不持久化，与现有的 Icons 和 Reflection Probes 一致。
6. 验收脚本：
   - 四视口布局下，分别关闭 slot 1 和 slot 2 的 Grid；
   - 选中 Sponza 的一个 mesh 和一个探针，开启 Bounds：只有 mesh 出现白色框，探针仍然只显示原来的外框和内框；
   - 多选两个 mesh，出现两个框；
   - 进入 Play，框和网格都消失；
   - 进入 Profiler 页面，Bounds 为禁用状态，Grid 可以切换。

【片 3：同源图只编码一次（C-D01 选①，C-D02 选①）】
1. 在一次导入内，以"源 glTF + image 身份（URI 或 *imageIndex）+ 目标格式 + 影响像素的角色处理 + profile"为键，解码、mip 生成和编码只做一次，结果字节分给每一个输出。
2. 73 个 AssetId、各自的 meta key、依赖边、Sampler/UV 绑定一概不变，磁盘仍然是 73 个文件。
3. 如果发现 ArtifactId 或缓存身份会因为字节相同而冲突，停下报告，不要自己改身份合同。
4. 证据：
   - Sponza 重新 cook 的耗时，与 56.0 s 对比；
   - 14/15/16 和 17/18/19 两组输出逐字节相同、AssetId 各不相同；
   - 新增一个两材质共用一张图的导入测试，断言两个资产都存在、payload 相同、AssetId 不同。

【片 4：HDR 卷积改为 C++（D-D01 选①，D-D02 选①）】
1. 算法放在 engine/rendering/render_assets/environment/（与 cube_prefilter 同处），仍走 CPU shared jobs：
   - 等距柱状图转 cube：像素中心采样，双线性，水平环绕、竖直钳制；
   - env 普通 mip：2×2 box 降采样；
   - irradiance：cosine 卷积，Hammersley 采样，π 约定，不改用 SH；
   - GGX 预过滤：复用现有算法，并先把它与 ReflectionProbeResourceDesc 和探针身份解耦，不为环境伪造 probeId。
   参数与 kiara 的 meta 一致：env 1024 / 11 mip，irr 32 / 128 样本，prefilter 256 / 9 mip / 64 样本。
2. HDR 读取：在 tools 中用已有的 stb（stbi_loadf），只支持 .hdr。不新增库，engine 不依赖 stb 的 HDR 读取，也不依赖 texture_codec。
3. duct_asset_importer 新增 --import-environment <in.hdr> --output <out.ductenv>，一步完成：卷积 → BC6H（统一 codec）→ DENV v2 → meta（schema 与现有 meta 相同）。
   删除 --compress-environment、generate_ductenv_from_hdr.py 及其测试和文档残留。
4. 等价性门槛：新的 FP16 结果与现有的未压缩中间产物逐段比较（env、irradiance、prefilter），线性 RGB 的 PSNR 都要 ≥ 45 dB。
   不达标就停下报告各段数值，不要自己调参数凑数。
5. 达标后，用新命令重新生成 kiara 并替换（普通 Git），报告 Git 增长量。
   报告 C++ 卷积耗时（与 Python 的 70.8 s 对比），以及双后端同机位截图，供用户人工验收。

【片 5：RHI 最小 compute（B-D02 选①）——等确认后再开始】
范围：ComputePipelineDesc / CreateComputePipeline、计算阶段的管线与 bind group 绑定、Dispatch、BindingType::StorageBuffer（读写）、CommandList 的缓冲区间拷贝，双后端都要实现。
按现有资源管理和屏障模型接入，不新增 storage image、不新增 UInt4 纹理格式、不新增格式能力查询。
新 compute shader 的源语言合同（B-D03 选②，只适用于 compute）：单份 HLSL，经 DXC 生成 DXIL 和 SPIR-V，接入 shader package 和 validate_shaders。
先报告 Linux 上 DXC 从哪里获取；拿不到就停下。
测试：双后端 GPU 测试，dispatch 写 storage buffer，拷贝后回读并比对。

【片 6：探针 BC6H 改用 GPU 编码（B-D01 选②，B-D04 选①）——片 5 确认后再开始】
1. 移植 GPURealTimeBC6H 的 Quality 档，MIT 许可，按仓库现有第三方许可的惯例保留原文；没有现成惯例就先报告。
   - 输出改为 RWStructuredBuffer<uint4>；
   - 尾 mip（2×2、1×1）各编码一个块，读取时钳制坐标；
   - 输入纹理经 CombinedImageSampler 绑定。
   放在 engine/rendering/render_runtime/，与 HdrCubeCapture 同处，命名遵守 naming-contract。
2. 流程：烘焙的预览阶段仍用 FP16；最终发布时只编码一次（上传 FP16 → GPU 编码 → 回读块数据 → 写 DRFL v2，BC6H）。
   提交前如果取消或过期，就不发布。CPU 的 DirectXTex 仍然只负责离线环境资源。
3. 质量门槛：用 B5 的方法和真实的 8 个探针，HDR-PSNR 的 peak 取整个测试集的最大值，并与 CPU DEFAULT 对比：
   - 汇总值 ≥ CPU − 1.0 dB；
   - 最差的 face-mip ≥ CPU 最差值 − 3.0 dB。
   不达标就停下报告，不换档、不调参。另外报告两个后端的输出是否逐字节一致（只报告，不作为门槛）。
4. 时限：Release、双后端，8×256²，从请求被接受到写盘并完成采用 ≤ 10 s。分四段报告（捕获 / 滤波 / 编码 / 写盘采用）。
   超时就停下报告，不降低质量凑时间。
5. 同步更新 T1 规格：T-D02、T-D04 恢复原定，并注明编码器改为 GPU；R3 规格和 CODEBASE_REALITY 也一并更新。
