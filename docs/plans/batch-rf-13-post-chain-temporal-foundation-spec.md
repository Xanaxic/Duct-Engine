# RF-13 PostChain、语义资源与 Temporal 执行合同

> Status: future capability specification；Bloom/temporal/新增输出能力需用户另行启动。
> Authority: [ADR-0004](../adr/0004-asset-publication-and-render-resolution-boundaries.md)。
> Scope boundary: [Rendering 验证合同](../reference/rendering/rendering-verification-contract.md)。
> Shipping 验收另需 RF-12；基础 PostChain 不等待完整 pack 或全局 RenderStackResolver。

> 当前 RA-4 只迁移已有 Tonemap/PostChain 与输出职责，不实现 Bloom。下文是未来功能分解，
> 不再是本轮首批任务。另行开工时复用已迁移的设施，重基接口和依赖，不要求重复架构迁移。

## 1. 职责与不变量

selected Pipeline 拥有 PostChain composition。Pass 接收明确语义的图内输入/输出，不能偷读
Forward/private target。FrameGraph 跟踪资源访问；persistent history 与 descriptor/PSO 的生存期
仍由 pipeline/service/GpuRuntime 按现有 GPU retirement 合同管理。

先保持当前默认输出，再加入真实 Bloom。无需现在实现全域 semantic registry、通用插件系统、
RenderScene 重写或所有后处理。Tonemap+Bloom 是同领域真实消费者，足以验证窄 PostChain API。

修改面：`postprocess/**`、`pipelines/forward/**`、必要的 `render_core` 语义和 neutral diagnostics、
Shader packages/post shaders、现有 rendering tests。RHI 只有真实 capability 缺口才单列修改。

## 2. RF-13A：未来 Bloom 功能 slice

前置：当前 SceneColor、ViewportColor/swapchain、ShaderLibrary、FrameGraph 产品路径。
不读取不存在的 ResolvedRenderStack；先由现有 Pipeline 显式配置完成窄验证。

1. 定义本 slice 实际使用的 SceneColor/DisplayColor 合同及 frame-local bindings。
2. 明确 color space、pre-exposure、alpha、render/output extent、sample count。
3. 将现有 Tonemap 接入 pipeline-owned PostChain，保持默认输出与错误行为。
4. 增加可开关的 Bloom（prefilter/downsample/upsample/composite），在 HDR/tonemap 关系下验证。
5. 为两个真实 pass 建最小 descriptor/ordering 合同；不将所有内部阶段公开成 hook。
6. 把读写和中间纹理声明进 FrameGraph；禁止未声明 in-place sampling/write。
7. 维持 Editor grid/selection 的明确合成时序及 UI 色彩语义；不把 overlay 改名成通用 Post API。
8. 加 diagnostics、开关/resize/错误输入 tests、Vulkan/D3D12 适用路径与图像回归。

验收：关闭 Bloom 与旧输出在记录的容差内一致；开启有可量化变化；无 private target 依赖；
输出/resize/abort 无资源泄漏；未选择 Bloom 时无其 GPU 工作；非选中对象与 Editor 轮廓不受意外
曝光改变。此 slice 完成后可合入，不声称整个 RF-13 的 TAA/HDR 已完成。

## 3. RF-13B：history、曝光与 rigid motion

前置：RF-13A；history 至少有一个真实消费者，避免仅建空服务。可将 TAA 的 history 需求作为本
slice 驱动，但接线完成前不公开可选 TAA。

History key 包含 pipeline generation、View identity、pass/semantic version、尺寸/格式/sample、
projection/depth convention 与相关设置。共享仅限 key 兼容；两个相机或预览不能共用历史。

HistoryValid 与当前 frame-slot 不等价。只有成功提交的结果才能成为后续有效 history；初帧、
resize、camera cut、曝光不兼容、shader 结构变化、资产刷新可触发初始化/失效，不是全部 hard error。
失败或 device-lost 后不晋升候选 history；资源退休必须等待真实 GPU token。

Rigid motion 必须有真实 current/previous transform 与 camera；规定方向、pixel/UV、jitter、
无效区域。skinned/morph 缺 previous pose/deformation 时明确不支持，不能用 rigid transform 冒充。
曝光默认、自动曝光和手工值的职责明确；Look 参数只在声明的影响范围重置 history。

## 4. RF-13C：Temporal、色彩与输出

前置：RF-13B 所需 motion/depth/history 已闭合。

- TAA/reconstruction：一个经验证的组合链；reject 缺必需 motion/depth，不拒绝合法初次 history。
  锁定 jitter、disocclusion/reactivity 等所选算法真正要求的输入与测试；不称一切 temporal 算法通用。
- Color grading / Look：区分 creative transform、tonemap/operator 与 display transfer。
  创意变换可以明确位于 scene-referred 或 display-referred 阶段，不强制全球唯一美术顺序。
- MSAA：只有实际 color/depth resolve、sample-aware pass 与 backend transitions 完成才接受 >1。
  无真实实现返回 Unsupported，不能只加 quality checkbox。
- HDR display：scene-linear HDR 不等于 HDR10/scRGB 输出；swapchain/encoding/display capability
  与 UI composite 必须独立验证。没有支持时仅声明 offscreen HDR。
- Upscaling：不得与另一 temporal owner 无规则叠加；input/output 分辨率与 history 有明确合同。

每项可分批；未实现项保持精确 unavailable，不建 mock 图像证明功能存在。

## 5. Semantic 与顺序合同

只新增真实 producer+consumer 需要的 semantic。SceneDepthDevice 明确 compare/clip/reverse-Z；
MotionVectors 明确方向/单位；Color 明确 working space/pre-exposure；Exposure 明确单位。
Metadata version 不是 graph ResourceHandle；handle 不跨 frame/graph 存入长期配置。

依赖边来自 input/output 与少量稳定语义阶段。若现有 FrameGraph 仍按声明顺序执行，pipeline
必须先确定正确顺序并验证；不假定 enum 顺序或 pass number 能自动解决依赖。

## 6. 测试与停止条件

必须覆盖三类证据：合同负测、真实产品输出、GPU 生命周期。具体包括：重复/缺 producer；错误
space/sample；依赖环；undeclared resource access；Bloom 开关；独立 View history；camera cut；
resize；abort/失败提交；rigid motion；skinned 不支持；两 reconstruction owner；MSAA/HDR gates；
错误 Shader/variant；Vulkan/D3D12；固定输入下的 golden 与性能。

按 slice 注册真实 tests，保留已有回归。逐目标确认 CTest case，使用 `^目标名(::|$)`；
执行 [Rendering 验证合同](../reference/rendering/rendering-verification-contract.md#1-验证范围与测试目标)
的验证，新增 GPU cases 纳入 strict gate 的真实适用矩阵。

停止：App/Editor 私有 history；所有 RHI 对象交由 graph 销毁；先造全量 plugin/resolver；
复制 span 却让 callbacks 读取可变旧帧；初帧缺 history 被当 fatal；假 skinned motion；
仍将 Tonemap 特判在 PostChain 外；用不存在测试名或 mock-only 输出报告功能完成。
