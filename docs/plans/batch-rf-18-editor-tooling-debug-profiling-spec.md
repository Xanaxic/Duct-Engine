# RF-18 Rendering 工具、诊断与验证合同

> Status: future tooling specification；新增工具界面需用户另行启动。
> Authority: [ADR-0004](../adr/0004-asset-publication-and-render-resolution-boundaries.md)。
> Entry: [Rendering](../reference/rendering/rendering-verification-contract.md)。

> 当前 RA-0～RA-7 只维护迁移所需诊断/测试证据，不扩展 UI 或 profiler 产品面。
> 下文能力分类在未来开工前重基；原 R-2 等编号属于功能路线，不是当前 RA 批次。

## 1. Owner 与增量接入

Editor 读取 renderer-owned immutable diagnostics snapshots。UI 不持有 Forward/FrameGraph builder/
RHI 私有对象跨帧，不通过扫描内部类字段重建第二份架构事实。

先用已有 runtime/lifecycle/FrameGraph 数据做必要诊断；语义、history、route、stack resolver
真实实现后再增加对应 inspector。没有数据源则显示 unavailable，不画假的“已启用”面板。
复用现有 Editor UI family/control-catalog；本计划不授权重做 Dock 或新开一组空窗口。

## 2. 随能力进入的工具

| 数据来源 | 对应工具与所需信息 |
|---|---|
| 当前 Pipeline/lifecycle | 创建/帧失败、输出 owner、Shader/material/resource 错误 |
| RF-13 | Post 顺序、semantic producer/consumer、空间/sample/extent、history 初始化/失效原因 |
| R-2 | 实际配置/quality/look、构建兼容签名与设备选择诊断、variant/材质支持 |
| RF-14 | light list、sky/IBL source、shadow atlas、indirect 覆盖与组合诊断 |
| RF-15/16 | producer/deformation/submission route、culling/indirect/mesh dispatch 计数、fallback 原因 |
| FrameGraph/GpuRuntime | pass timing、资源使用与 transient/persistent 区别、alias/barrier/queue、retirement |

共享服务 viewer 必须显示 scope key；不能将不同 View 的 HiZ/history 合并为一个 UI 条目。
显示设置时分开技术结构、质量、Look 与 Scene Environment。不存在正式 stack asset 时显示当前
pipeline/settings provenance，不为 UI 提前伪造 AssetId/hash。

## 3. 配置应用与 Shader reload

结构变更：验证候选 → 校验资产/Shader/variant/预算 → 安全边界发布 → 旧状态排空/退休。
验证或构建失败不提交半成品；保留 last-known-good 配置并明确 active/requested 状态。
保留旧 GPU 实例需满足资源预算；device-lost 不承诺旧实例继续可画，必须进入正式 terminal/recovery
政策，不把“保留旧配置”说成“GPU 自动恢复”。普通 Look 参数走声明的非结构路径。

Shader reload 由工具编译候选，验证 reflection/layout/material/pass compatibility，准备依赖资源后
安全发布。失败保持旧有效包或明确不可恢复状态；不让 shipping runtime 携带 watcher/compiler。
不通过全局指针原地换对象使尚在录制/执行的帧读取一半新数据。

## 4. Preview、capture 与 profiling

资产 Preview 使用独立内容上下文与明确 View purpose；不污染编辑 Scene，不为每张缩略图新建
GPU device，不让 Browser 读取 private targets。请求与缓存需绑定 artifact revision、recipe、
尺寸及相关 look/output 契约；project epoch/cancel/retirement 正确。

RenderDoc、PIX、DRED、Vulkan/vendor fault integrations 是可选工具；availability 真实可查询。
Profiler timing 需真实 GPU query/标记，CPU 测量不能伪装 GPU 时间；不以工具安装缺失使正常产品
无法启动。Feature/pass cost、资源峰值、Shader variants 有可追溯基线。

## 5. Golden 与 render-thread 证据

Golden 记录 scene/asset revisions、pipeline/Shader/settings、backend/GPU、camera/view/extent、
time/seed、exposure、jitter/history reset、dynamic resolution 与 output/color contract。
正式 stack signature 存在后追加它；此前用实际输入 provenance，不编造 hash 也不阻塞已有 golden。
ReferencePbrDesktop 与 StylizedDesktop 有独立图像和性能证据；不用单次视觉检查替代阈值比较。

Render-thread slice 必须实际把 owned immutable render-domain 输入移交 worker，并记录真实 graph/
commands；移交后改主线程数据不能改变 worker 结果。只复制 span/pointer 不算 immutable。
验证 abort/resize/output change/device-lost/shutdown 的跨线程 owner 与完成通知。
满足 ADR-0002 全部门槛前不转移 Application frame transaction。

## 6. 测试与落地范围

Editor app + 必要 render diagnostics/profiling/framegraph/shader services + tools + tests。
Lab 保持 downward-only leaf；生产实现先进入正式 owner 再被产品消费，不让产品依赖 lab。

分别覆盖 snapshot 过期/寿命、真实 diagnostics projection、设置失败不半切换、history/route
作用域、缺 capture typed result、golden provenance、资源预算、线程移交与失败 shader reload。
逐 slice 通过 [Rendering 验证合同](../reference/rendering/rendering-verification-contract.md#1-验证范围与测试目标)
的发现/测试/gate；不得先建空目标满足清单。

停止：假 inspector、UI 持跨帧私有 pointer、错误 scope、用 future hash 阻止当前 golden、
GPU 在用对象被原地替换、只建线程不验证快照、无 GPU 查询伪造 profiler、lab 成为产品依赖。
