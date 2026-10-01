# RF-16 Mesh Shader Geometry 执行合同

> Status: future conditional capability specification；Mesh Shader 需用户另行启动。
> Authority: [ADR-0004](../adr/0004-asset-publication-and-render-resolution-boundaries.md)。
> 前置：RF-15 的真实 route/coverage/residency 合同与可测试的硬件能力。

> 共用 [Rendering 验证合同](../reference/rendering/rendering-verification-contract.md)。
> 本文不是本轮前置或交付项；未来开工时按迁移后的接口和真实硬件重新核对。

## 1. 范围与复用

增加可选 mesh-shader submission，不创建 MeshShaderRenderer。复用 Scene/material/pass 意图、
GPU Scene、FrameGraph、residency 和现有 route policy。当前 real-content indexed 路径继续可用。

Meshlet 是本实现选择的 cooked geometry 组织方式，不是所有 Mesh Shader API 的强制资产格式。
Mesh source、deformation 与 submission 仍是不同维度；没有真实 skinned mesh-shader 路径就明确
拒绝该组合，不能因此把 skinning 永久设计成 Mesh Shader 的对立选项。

## 2. RF-16A Cook 与 payload

实现确定性 meshlet builder，验证 vertex/primitive ranges、bounds、cones、limits、可选 LOD 信息。
可选 payload block 有 schema/tool/设置版本；不污染所有 indexed 热路径，不运行时静默 cook。

Artifact key 由真实源/依赖、mesh schema、builder/settings 与影响布局的目标平台决定。
输出/校验 checksum 与运行时 GPU offset 分开。与共享 import/cook publication 集成，变更失败
保持旧产物；Browser 和 Scene 仍引用同一个 source/subasset AssetId。

## 3. RF-16B Capability 与真实执行

核对 Vulkan/D3D12 的 feature query、Shader stage、dispatch limits、bindings 和同步行为。
支持状态来自执行路径，不从文档、枚举或编译一个 Shader 推断。所选 route 无能力时按预先声明的
fallback 或报 Unsupported；GPU 执行失败不能被 fallback 掩盖。

依次实现上传/驻留 → material compatibility → mesh dispatch → Depth/Color/ObjectMask →
mixed scene。Shadow、Velocity、AlphaTest、Transparent、deformation 只对实际有 variants/data
和 tests 的组合开启。所有 pass 的变形/coverage 必须一致，ObjectMask 仍由 geometry domain 生产。

## 4. RF-16C 真实资产与混合验收

同帧证明 indexed direct、GPU-driven indexed、mesh shader 的实际计数与画面；强制 Mesh Shader
的 GPU gate 不得靠 fallback 通过。验证无 meshlet payload、错误版本、越界数据、unsupported
material/pass、损坏 residency、occluded selection、recreate/abort/retirement。

每个 backend 的已支持、未支持、未验证分别记录。无支持硬件可以通过相关 CPU/negative tests，
但不能关闭该 backend 的 positive GPU gate 或标 certified。保持 baseline backend 的既有功能回归。

## 5. Virtual Geometry 的明确边界

完整 demand paging、GPU feedback、cluster hierarchy traversal、crack-free LOD、visibility-buffer
shading 是后续独立方案，不是 RF-16 的附带任务。不要建立空 VirtualGeometryManager 或仅为
“readiness”预留无消费者的 page/cluster/runtime enums。

只有真正的 cook/runtime/debug consumer 需要时，才增加可选版本化 metadata，并验证范围、
稳定 artifact-local identity 与迁移。没有 paging consumer 就不以建立 page schema 为 RF-16 完成条件。

## 6. 修改面与验证

`render_assets/geometry`、mesh_resource 可选 schema、tool meshlet builder、geometry submission、
Forward integration、必要中立 RHI/两 backend、Shader packages、residency、tests。
Asset Browser 不访问 meshlet buffer，不为 Mesh Shader 新增持久资产 ID 域。

tests 覆盖 deterministic cook、payload roundtrip、capability/route、material/pass、ObjectMask、
实际 pure/mixed GPU 输出与负测。运行 [Rendering 验证合同](../reference/rendering/rendering-verification-contract.md#1-验证范围与测试目标)，
positive GPU case 单独发现并强制实际 mesh dispatch。仅验证 feature flag 不能关闭此批。

停止：另造 renderer、场景含 GPU address、每资产强制 meshlets、Editor 重放 private buffers、
未支持 pass 假画、无实际消费者的 virtual-geometry schema、文档代替跨 backend 的执行证据。
