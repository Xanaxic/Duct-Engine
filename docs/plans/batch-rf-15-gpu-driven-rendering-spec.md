# RF-15 GPU-driven Indexed 与混合 Geometry 执行合同

> Status: future capability specification；GPU-driven/compute culling/indirect 需用户另行启动。
> Authority: [ADR-0004](../adr/0004-asset-publication-and-render-resolution-boundaries.md)。
> 前置：真实材质/pass 合同、必要 depth 语义、可工作的当前 indexed 路径；不要求全部未来功能。

> 共用 [Rendering 验证合同](../reference/rendering/rendering-verification-contract.md)。
> RA-5 先迁移现有 geometry-owned ObjectMask，不等待 GPU-driven；未来本规格复用其覆盖合同。
> 下文开工前需按迁移后代码重基，不重复实现已经迁移的 owner，也不作为本轮前置。

## 1. Owner 与能力核查

复用 RenderItemBatch、Forward lifecycle、ShaderLibrary、residency、FrameGraph。
先审计两后端的 compute、storage、indirect、buffer usage、barrier 与真实 draw/dispatch API。
头文件有枚举不等于可执行；缺能力时独立实现并验证中立 RHI 合同，不在上层偷用 Vulkan 私有对象。

Scene extraction 表达 source SceneEntityId/AssetId、bounds、transform、材质与几何意图。
Geometry domain 生成 GPU draw/dispatch，Editor 不生成这些命令。GPU Scene 是 process-local
表示，GPU index/descriptor slot 不能变成 Scene 或 artifact 的持久身份。

Geometry 的 producer、deformation、submission 分开建模：静态/蒙皮表示与 direct/indirect 提交
不是一组互斥类型。不预实现所有组合；只公布当前真实支持的组合与 pass participation。

## 2. RF-15A：两路共用输入与 route

将当前 Traditional indexed 暴露为内部正式 route，再加入 constrained GPU-driven indexed。
配置规定 allowed/preferred/fallback policy；每帧根据 item、材质、payload、View purpose 与当前
可用资源选择实际 route，记录原因。禁止重跑全局插件求解，禁止命令开始执行后偷偷换 route。

在可用 payload 缺失时，仅允许事先批准的 fallback；损坏/类型错误/上传失败不自动当作不支持
来隐藏。supported-but-failed 与 unsupported 是不同结果。

第二 route 真实进入产品时再收口 routing registry。CPU submission 和 GPU-generated indirect
可同帧存在；不为每种组合复制一整套 renderer。

## 3. RF-15B：GPU Scene、剔除与 indirect

按 instance/material/geometry indirection → 上传 → indirect args → frustum culling → compaction
→ 实际 draw 顺序推进。验证 layout、bounds、counter overflow、capacity、零物体与身份映射。
所有 GPU 工作、读取和写入都在 FrameGraph 可见；资源分配/驻留/退休沿现有 owner。

HiZ 在确有 occlusion consumer 时引入。明确 current/previous depth、reverse-Z、mip reduction、
extent、view identity、camera movement、失效与 conservative visibility。不能默认使用未生成的
本帧 depth；测试 disocclusion、新生成物体与运动相机。

按兼容的 scene/view/extent/sample/config key 共享 depth pyramid，不是全帧/全进程唯一一张。
两个 View 深度不同必须隔离。同输入多个消费者复用一份；不同粒度/时序需要独立实例时明确登记。
Async compute 可后置；先用已验证 queue 正确执行，不能为“先进”在无 hazard 合同下跨队列。

## 4. RF-15C：辅助覆盖与 Editor 迁移

Geometry/material 合同声明 Depth、Color、Shadow、Velocity、ObjectMask 的支持范围。
第一组必须真实实现 indexed direct/indirect 的 opaque、depth 与 ObjectMask；其余需要则实际实现，
否则拒绝依赖它的配置。Skin/morph/alpha-test 要有一致变形/coverage 语义，不能用静态白模代替。

```text
Editor selected SceneEntityIds
  → ObjectMask request + occlusion/coverage policy
  → active geometry routes + material participation
  → frame-local mask/depth semantics
  → outline composite
```

选中但被 GPU occlusion-cull 的物体仍需按所选 outline occlusion policy 产生 coverage；不能仅从
主 opaque visible list 过滤，导致遮挡轮廓消失。出视锥、隐藏对象、被遮挡对象分别有明确政策。

迁移产品消费者后删除旧 indexed replay 的正式调用路径及对应旧约定；不在 Editor 增加
GpuDrivenDrawReplay 分支。迁移未闭合时不关闭 RF-15，也不进入要求通用 mask 的 RF-16。

## 5. 验收与停止条件

要求合同负测、synthetic GPU 与真实资产三类证据：pure GPU-driven 路由计数必须非零；mixed
scene 两路计数均非零；每物体 ID/材质不串；剔除/HiZ 与主相机或辅助 View 一致；mask 包含
GPU-culled selected object；缺 payload/坏资源/上传失败/args overflow 明确处理；GPU retirement
无旧帧访问；Vulkan/D3D12 按实际能力独立验证。不允许 fallback 使强制 GPU-driven 测试假通过。

修改范围是 geometry/Forward/必要 RHI/FrameGraph/residency 与 Shader/tests，不涉及 Browser
数据库或源资产 identity。新 CMake target 须有当前产品消费者。

实际 tests 按 routing、GPU Scene、indirect、culling、HiZ、ObjectMask、pure/mixed real-content
分别发现与执行，遵守 [Rendering 验证合同](../reference/rendering/rendering-verification-contract.md#1-验证范围与测试目标)。
保持既有 tests；不因文档名称不同批量重命名测试。

停止：backend draws 进入 Scene 输出、skin 与 submission 互斥、全局只有一个 route、两 View
错共享 HiZ、未声明 hazard、执行失败偷偷走 CPU、Editor 私有 replay、只测 feature flag 不测真实 draw。
