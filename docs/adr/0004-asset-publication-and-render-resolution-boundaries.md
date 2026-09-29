# 0004 Asset publication 与 Render resolution 的执行边界

## Status

accepted

## Context

审查基线：`80faeb6845f6cf4deee0902aab6baedbc3890140`。维护者要求联合复核 Rendering 与
Asset Browser，并形成两个可分批执行的入口。本次只改变文档与目标图，不宣称目标代码已经实现。

ADR-0003 的愿景继续有效：完整官方渲染器、视觉策略可变、Scene/View/Pipeline 分离、静态扩展。
执行层仍有四种混淆：将未来 resolver 当作当前 cook 前置；将 immutable 策略当作 immutable 帧资源；
将 FrameGraph 的图内职责当作所有 GPU 对象的所有权；将 Asset Browser 的导入成功当作已加载场景
热更新成功。现有 ResourceRegistry 按路径复用已加载对象，单改磁盘或 AssetRegistry 不会自动换掉它。

## Decision

本 ADR 在以下具体范围补充并取代 ADR-0003 的过宽表述；不修改历史 ADR，也不推翻其产品愿景。
ADR-0002 的 Application frame transaction 所有权与迁移门槛保持不变。

### 1. 两个执行入口，共享一条资产链

- Asset Browser：本 ADR 与 [资产浏览器架构图](../reference/rendering/duct-asset-browser-architecture.svg)。
- Rendering：`docs/plans/render-stack-architecture-convergence-plan.md`。

Browser 是资产工具的消费者，不是 importer、资产身份、cook schema 或 GPU residency 的 owner。
Editor 可以链接工具库；shipping runtime 和 engine UI surface 不可因此反向依赖工具库。
Editor 与 CLI 共用项目级资产服务、`.ductmeta`、项目索引和导入事务，不建立 Browser 私有数据库。

### 2. 三个不同的解析时机

| 时机 | 输入与产物 | 禁止混入 |
|---|---|---|
| Build / cook | 目标平台、源与依赖指纹、已存在的材质/Shader/技术版本；产出可用 variant 集和兼容签名 | 当前 GPU、帧序号、运行时 handle |
| Pipeline create / recreate | 已构建的 variant 集、设备能力、项目技术与质量政策；产出 immutable 选择政策 | 某帧 SceneDepth handle、逐物体可见性 |
| Frame / view build | Scene revision、View、当前驻留与物体；绑定本帧 semantics、执行允许的路由 | 动态加载扩展、重跑全局模块发现 |

`ResolvedRenderStack` 固定的是可用算法、组合约束和路由规则，不是每一帧的资源、物体或最终分支。
资源流送、新建实体、resize、每光源路由均在既定规则内处理；结构改变才重建 pipeline。
Cook 兼容签名与设备选择诊断签名分开。前者可持久化，后者不能反向成为生成前者的必要输入。
在真实 RenderStack 资产出现前，使用现有 pipeline/material/shader contract 做窄的兼容检查；
不得为预留名称先造无消费者资产、GUID 域、注册表或 hash。

### 3. Semantic 不等于一张纹理

Semantic 合同可以通过 texture、buffer、参数或受约束的 Shader sampling interface 实现。
GI 可以提供世界空间 probes/irradiance 查询，而非强制返回全屏已着色颜色。合同须区分 irradiance、
incident radiance、已乘 BRDF 的 radiance、occlusion，约定坐标、色彩、采样、有效性和作用域。
多个 GI 估计器可能覆盖同一光路，必须有显式替代、残差或权重规则，不能无条件相加。
Reflection 的 fallback 是覆盖/置信度政策，不强制所有项目采用 SSR→RT→Probe。

### 4. 共享服务按作用域去重

HiZ、history、GPU Scene、TLAS 等仅在 scene/view/pipeline/设备/配置键兼容时共享。
“共享一个 producer”不是进程级唯一；两台相机、两种分辨率或两套几何表示可以有独立实例。
声明固定单生产者的 semantic 与多个明确分区的实例并不冲突。

### 5. GPU 所有权分层

FrameGraph 拥有图内资源访问、依赖、barrier、图内 transient 规划与执行顺序。
Pipeline/domain service 拥有 persistent history、PSO/descriptor 等逻辑状态；GpuRuntime/residency/RHI
按现有合同分配、追踪提交和 GPU retirement。持久资源导入图中，不由图结束直接销毁。
禁止第二套图调度/barrier 系统，但不禁止正式 owner 管理跨帧对象。故障处理仍经 ADR-0002。

### 6. 几何的三个轴

区分 producer（mesh/terrain/particle）、deformation（rigid/skinned/morph）与 submission
（indexed direct/indirect/mesh shader）。Skinning 不与 Mesh Shader 在一个互斥 enum 中二选一。
不预建全部组合；每个已实现组合声明 depth/color/shadow/velocity/object-mask 的真实参与能力。
同一物体各 pass 必须使用一致的变形与 alpha coverage 语义。

### 7. 资产发布不等于实时资源替换

源/子资产 `AssetId` 保持稳定；产物以版本化 `ArtifactId` 和不可变输出定位符发布。
项目资产服务提交一整个已验证产物集合后，Editor 才发布 catalog revision。
运行时映射的更新必须在其 owner thread、安全帧边界发生，不允许 worker 修改 ResourceRegistry。
重导入发布后，owner 线程在 domain BeginFrame 换绑 AssetId 到新产物路径，编辑器持有的引用换代，
旧 CPU 资源归零卸载，GPU 常驻层在下一帧边界释放对应记录。worker 仍不修改 ResourceRegistry。
2026-09-29 修订：取代原“首版不做热更新、需重开项目”的决定。

### 8. 图是目标职责图，不是逐盒新建类的指令

RenderScene、View requests、Resolved policies 是 Pipeline 的不同输入，不是从配置串行生成世界。
先从现有 RenderItemBatch、RenderPipelineInstance 和生命周期演化；多视口出现时再增加相应状态。
可用关闭 GI、没有 history、缺少可选预览是合法状态，不是要求伪造资源的理由。

### 9. 扩展按领域毕业

继续禁止 runtime rendering 动态加载。普通配置、Shader 与工具功能无需等待 Mesh Shader、完整
GI 或复杂 Water 系统。高级统一扩展 SDK 仍需双栈和跨域功能证据；某个窄 API 的实现/使用不因此被
全局阻塞。注册表须由同领域真实实现验证；测试替身和 Disabled 不算第二实现。

## Consequences

资产工作可以先推进；render asset 的 schema/Shader compatibility 由领域 owner 决定。
PostChain 基础可消费现有合法开发资源，不必等 shipping pack；shipping gate 仍必须验证 RF-12。
减少前置基础设施，增加事务、状态、作用域和负向测试要求。不承诺任意效果无需修改 RHI：
真正缺失的 sampled-depth、indirect、mesh-shader 等能力仍应在独立 capability slice 中正式补齐。

## Related standards & modules

- standards: layer-discipline, result-error-handling, stable-guid-identity, versioned-persistent-format
- modules: resource, render-core, render-runtime, frame-graph, gpu-runtime, scene-renderer, editor-app
- decisions: [ADR-0002](0002-render-frame-runtime-contract-and-transaction.md),
  [ADR-0003](0003-render-stack-scene-pipeline-and-extension-boundaries.md)
- evidence: [联合审查记录](../reference/rendering/asset-rendering-review.md)
