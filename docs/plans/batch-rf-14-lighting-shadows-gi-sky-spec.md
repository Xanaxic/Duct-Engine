# RF-14 Lighting / Environment 执行合同

> Status: future capability specification；多灯/第二天空/新阴影需用户另行启动。
> Authority: [ADR-0004](../adr/0004-asset-publication-and-render-resolution-boundaries.md)。
> 前置：RF-13A 的必要输出语义、现有合法资源路径；不等待全部 TAA/pack/GI SDK。

> 共用 [Rendering 验证合同](../reference/rendering/rendering-verification-contract.md)，
> 只迁移已有灯光、HDRI/IBL 与职责。下文为未来功能合同，开工前重基；必要语义可由 RA-4 提供，
> Bloom 不构成 lighting 前置。本轮不执行本文新增算法。

## 1. 现实与 owner

当前有单 directional light、HDRI sky/IBL 与正式 residency。
`EnvironmentResource` 只保存 environment/irradiance/prefilter cubemap；BRDF LUT 是独立纹理。
不要继续引用已移除的 GpuEnvironmentCache 作为待迁移实现，更不能重造一套私有 GPU cache。

Lighting 负责 light data、direct evaluation、shadow 和 indirect/reflection 的消费/组合；
Environment 负责 view 所见的 sky/atmosphere/lighting source。selected Pipeline 负责整帧 composition；
资源格式和 cook 属于 render-assets/tool owner；GPU residency 仍沿现有合同。

## 2. 范围

交付多灯数据、HDRI 与 Procedural 两个真实 SkyModel、天空与环境照明源分离、第一条 shadow
technique、明确的间接照明/反射语义与 diagnostics。不承诺 DDGI、RTGI、完整大气或虚拟阴影。

修改面：现有 scene light/environment extraction、Forward、render-assets/resource 类型与必要
light/sky/shadow 实现、Shader package、tests。目录是职责建议，不是逐项创建新库的清单。

## 3. 实施 slice

### RF-14A 多灯数据与现有环境保持

Directional/Point/Spot 是 Scene 纯数据。定义单位、线性色彩、位置/方向、范围/cone、稳定 Scene
身份、layer/channel 与 shadow request。验证非有限值、退化方向和 buffer limits。

从单灯 UBO 假设演化为有版本且布局验证的 GPU light data。普通灯允许多实例；仅明确的 sun/角色
限制可唯一，不能用“多个 directional 就一定错”代替角色政策。
验收真实多灯画面、layout/bounds tests，原 PBR/IBL 输出回归。

### RF-14B 两个 SkyModel 与独立照明源

先保持 HDRI，再实现有真实 Shader/draw 的 Procedural Sky。两者进入产品后才收口窄 SkyModel
注册/选择合同。Scene Environment 选择内容；RenderStack 仅限制支持集合。

必须支持：黑背景+HDRI 照明；程序化背景+独立 HDRI；可见天空+照明关闭；显式无环境模式。
Procedural→IBL 若未实现更新/卷积，明确只能选择独立 HDRI 或关闭，不伪造 sky-derived lighting。
环境采样约定、辐照度与 BRDF 系数、色彩与 LOD/bake settings 保持一致。

Physical Atmosphere 后续可提供 SkyRadiance、transmittance、aerial perspective，而非强迫返回
cubemap。当前没有消费者则不建 atmosphere registry。每个 view 的 environment resolution 负责
混合/优先级；不是进程级唯一环境。太阳盘与 direct sun 的能量避免重复计入。

### RF-14C 第一阴影路径

选明确范围的 shadow-map/atlas 路径，验证光源类型、cascade/atlas bounds、bias、过滤、depth
convention、alpha coverage 与实际 deformation。未支持 point/spot shadow 必须可见拒绝请求，
不能把灯能发光写成灯已能投影。shadow requests 可按 light/view/quality 路由，不预造完整 VSM/RT。

### RF-14D Indirect / Reflection 合同

当前 diffuse IBL 和 specular IBL 是真实来源。GI 是光传输估计，不是必须输出某张 2D texture；
可用 probes/SH/buffer/sampling interface，但需要明确所选 material/BRDF 支持与采样合同。
区分 incident radiance、irradiance、已着色 radiance、AO。AO 不是另一份 GI 能量。

Lightmap/DDGI/SSGI/RTGI 可能覆盖相同贡献；添加第二算法时必须声明替代/残差/权重、空间范围、
有效性与缺失策略，不能“所有 contribution +=”。反射按覆盖和置信度组合，SSR→RT→Probe 只是
可选政策，不要求所有项目使用同一链。只有真实第二算法出现才设计该域通用 combiner/registry。

## 4. 错误与资源

无环境可以是显式合法政策；缺失被选择的资产、Shader、必需 capability 才是错误。
Binding 的 inert resource 只能服务已声明的 disabled policy，不能掩盖坏引用。
IBL/BRDF LUT、shadow atlas、environment 历史与 GPU handles 按正式 residency/lifecycle 管理。
新 semantic 需真 producer/consumer；不把 GI、sky 数据格式固定成 renderer-private handle。

## 5. 验收

必须覆盖 light extraction/layout、HDRI/Procedural 真实输出、sky/IBL 分离、独立 LUT、no-environment
政策、错误资产与双环境冲突处理、shadow atlas/depth/alpha、重复计光负测、view 隔离、
Vulkan/D3D12 与独立 lighting/shadow/sky 图像证据。高级 GI 未实现必须明示，不能 Disabled 测试即
声称 GI 完成。Shipping cooked-load 另与 RF-12 联合验收。

测试按当前 CMake 真实目标组织，逐组发现非零 cases，运行
[Rendering 验证合同](../reference/rendering/rendering-verification-contract.md#1-验证范围与测试目标)。
各 slice 必须独立可观察；单个 real-model smoke 不取代全部 lighting/shadow/sky gates。

停止：第二 residency owner、虚构 `.ductenv` LUT、全局 GI 单例槽、无条件 GI 相加、
SkyModel 绑定全部 Atmosphere 能力、未知 Shader 降成默认天空、无实现却开放质量选项。
