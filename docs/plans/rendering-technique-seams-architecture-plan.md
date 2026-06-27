# Duct Engine 渲染技术接缝架构方案(Rendering Technique Seams)

> **状态:已吸收 / superseded。**
> 本文已被 `docs/plans/rendering-industrial-foundation-plan.md` 吸收，只能作为历史设计背景阅读，
> 不再作为 active execution plan、batch source、命名来源或并行实施路线。后续渲染地基实施以
> `docs/plans/rendering-industrial-foundation-plan.md` 为唯一 active execution source。
> 本文中的 renderer 层 `IRenderPath` 命名是历史草案；执行计划统一使用
> `IRenderPipeline` / `RenderPipelineInstance`，避免和 `duct::app::IRenderPath` 混淆。
> 它**不**描述当前已实现的代码;落地前须按 `AGENTS.md` 重新校验代码现实与 foundation 契约。
>
> 归档判据:本方案完成落地(或废弃)后移入 `docs/archive/`。
> 关联:`docs/architecture/01-core/03c-rendering-scene.md`(当前 scene renderer 现实)、
> `docs/architecture/01-core/03a-rendering-rhi.md`(RHI + Frame Graph)、
> `docs/architecture/CODEBASE_REALITY.md`(真实 vs 设计)。

---

## 1. 问题陈述

引擎的设计目标里有一个内在张力:既要**怀旧的传统技术**(天空盒、Blinn-Phong、光栅化传统管线、lightmap、light probe),又要**前沿技术**(PBR、time of day 物理大气、mesh shader、Nanite 类簇 LOD、Lumen 类实时 GI)。

这些技术横跨实时渲染近二十年,而且**清单是开放的、会无限增长的**——五年后必然出现今天还没有名字的新技术。

### 1.1 反面教材:按功能清单堆叠

如果按"功能清单"逐个把技术塞进渲染器,最终会复刻 Unreal 那种**历史包袱**:每个时代的技术各自长出一套耦合,互相渗透,核心慢慢变得谁也不敢动。这正是要避免的结果。

### 1.2 工业级的真正做法:设计接缝,而非技术

工业级引擎能同时跑传统与现代,**不是因为它实现了所有技术,而是因为它把几条抽象接缝(seam)切干净了**。技术只是**插进缝里的、可替换的策略模块**;核心引擎只认识缝,不认识具体技术。

> **本方案要锁定的,是那几条缝的形状和不变量,而不是技术列表本身。**
> 任何"我支持 A/B/C 这几种渲染技术"的设计,十年后都会变成新的历史包袱。

这与项目当前"冻结功能范围、硬化架构"的阶段完全一致:本轮设计缝,不急于实现技术。

---

## 2. 五条接缝(渲染技术的全部插入点)

核心引擎只认识以下五条缝。任何渲染技术——无论新旧——都落进其中某一条。

| # | 接缝 | 它是什么 | 插进去的技术(开放清单) |
|---|------|----------|--------------------------|
| 1 | **RenderPath** | 整帧策略:几何如何变成屏幕像素 | Forward / Forward+ / Deferred / Visibility-Buffer |
| 2 | **ShadingModel** | 逐材质的 BRDF:一个表面如何算光 | Blinn-Phong / Standard PBR / 清漆 / 皮肤 SSS / 布料 / 头发 / Unlit |
| 3 | **GIProvider** | 间接光如何获得 | 常量环境光 / Lightmap / Light Probe·SH / DDGI / Lumen 类 / 硬件 RT |
| 4 | **GeometrySource** | 一个网格如何提交给光栅器 | 传统顶点管线 / GPU-driven indirect / mesh shader·meshlet / Nanite 类簇 LOD |
| 5 | **SkyProvider** | 天空与环境光源 | 天空盒 cubemap / 物理大气散射 / time-of-day |

### 2.1 用户技术清单的落点映射

```text
传统光栅管线 ──────► IRenderPipeline::Forward
现代/GPU-driven ───► IRenderPipeline::Deferred 或 VisibilityBuffer
Blinn-Phong ───────► ShadingModel        (与 PBR 同场景共存)
PBR ───────────────► ShadingModel
lightmap ──────────► GIProvider::Baked
light probe ───────► GIProvider::Probe
Lumen 类 ──────────► GIProvider::Realtime (要求 deferred 级 path)
天空盒 ────────────► SkyProvider::Cubemap
time of day ───────► SkyProvider::Atmosphere
mesh shader ───────► GeometrySource::Meshlet
Nanite 类 ─────────► GeometrySource::ClusterLOD (与普通网格同场景共存)
```

**核心承诺:** 五年后冒出的新技术,一定落进某条已有的缝,只需加一个模块,不动核心。这就是"设计得好、以后不被卡住"的确切含义。

---

## 3. 粒度表(决定缝之间如何组织)

不同缝的选择粒度、选定时机、共存能力差异极大。下表是"正交 vs path-owned"决策的依据。

| 接缝 | 粒度 | 何时选定 | 同帧可共存多个? | 对 path 产出数据的依赖 |
|------|------|----------|------------------|------------------------|
| RenderPath | 整个渲染器 | 配置期,sticky | **否,恰好一条** | (它本身是根) |
| ShadingModel | 逐材质 | 运行时(资产数据) | **是,多种** | 高(进 G-buffer / shader 变体) |
| GeometrySource | 逐网格 | 运行时(资产数据) | **是,多种** | 高(喂同一个光栅目标) |
| GIProvider | 场景 / 配置 | 加载期,基本一种 | 基本一种(+fallback) | 高(需要 path 产出的几何信息) |
| SkyProvider | 场景 | 场景数据 | 一种 | **低**(只喂环境光 + 背景) |

**读表结论:** 5 条缝里有 3 条(着色 / 几何 / GI)对 path 产出的数据有**硬依赖**,只有天空近乎独立。"完全正交、任意组合"在物理上是假的——Lumen 拿不到 deferred 的几何信息就跑不了。

---

## 4. 核心决策

### 4.1 决策一:RenderPath 在配置期选定,运行时不换(sticky)

像 Unreal 的 Project Settings:选定一条 path 后运行时不再切换。**不做"逐物体运行时切路径"**——那是任何成熟引擎都不会做的灾难。

### 4.2 决策二:不做"逐物体混合";澄清 deferred/forward 的物理约束

用户担心的"deferred/forward 混合"是一个**误解,需澄清**:

- Unreal 的 deferred/forward "混合"**不是**开发者给每个物体选路径。
- 它是**透明物体的物理约束**:G-buffer 每像素只能存一层表面材质参数,而透明意味着一个像素叠了多层,数学上无法 deferred。
- 因此**任何 deferred 引擎都自带一条 forward 透明子 pass**。这是每条 path 的**固定内部结构**,不是开发者要做的决定。

结论:透明 forward 子 pass 与"不做混合"的立场不冲突。被拒绝的是"逐物体运行时切路径",这条依然成立。

### 4.3 决策三(核心):核心 provider 由 RenderPath 门控,Sky 保持独立缝(方案 C)

- **高数据依赖的三条缝(ShadingModel / GIProvider / GeometrySource)** → **path-owned**:由 RenderPath 显式声明它支持哪些,非法组合在加载期被拒绝。
- **低耦合、path 无关的 SkyProvider** → **保持独立缝**:不被 path 门控,任何 path 用同一个 sky provider。

#### 为什么是 path-owned 而不是"完全正交"

这是最反直觉、但最硬的一条工程现实:

> **"完全正交、任意组合"听起来最低耦合,实际是耦合最高的方案。**

- 完全正交意味着*每个 provider 都必须应付每一条 path 的数据形状*——lightmap 得同时懂 forward、deferred、vis-buffer 三种 context。这是真正的耦合地狱,还要维护一张膨胀的"谁能配谁"校验矩阵。
- path-owned 下,每个 provider 只需满足*它所属那条 path* 发布的那一份契约。Lumen 只跟 deferred 的 context 打交道,根本不关心 forward。**作用域越小,耦合越小。**

这也正是 Unreal 的真实做法:Lumen 被门控在 Deferred + SM5/6;移动端 Forward 有自己一套受限的 shading model 与 GI。**provider 是被 path 选入、被 path 门控的**,不是自由漂浮的。

#### 关键区分:"数据依赖" ≠ "代码耦合"

- **数据依赖是物理:** Lumen 需要读取深度、法线。换任何架构都躲不掉。
- **代码耦合是坏味道:** 模块 A `#include` 模块 B,B 一改 A 就崩。这才是要消灭的。
- **工业化的解法 = 依赖倒置:** 把不可避免的数据依赖,收进一份**显式、带版本的契约**(`FrameContext`),path 与 provider 两边都只依赖契约,**谁都不 `#include` 谁**。物理依赖仍在,代码耦合归零。

---

## 5. 核心抽象与契约形状

整个渲染架构由四类对象 + 一份契约构成。核心引擎只认识这些;具体技术都是注册进来的模块。

> 以下代码为**契约形状示意**,非最终签名。命名 / 增减字段属落地细节。

### 5.1 `FrameContext` —— 唯一的数据契约(依赖倒置的支点)

path 产出它,provider 消费它。两边都只依赖这个结构。

```cpp
namespace duct::render {

// path 声明自己提供什么能力;provider 声明自己需要什么能力
enum class FrameCapability : uint32_t {
    LinearDepth   = 1 << 0,   // 有可读的线性深度
    GBufferNormal = 1 << 1,   // 有世界空间法线 G-buffer
    GBufferAlbedo = 1 << 2,
    MotionVectors = 1 << 3,
    // ... 开放扩展
};

struct FrameContext {
    // path 已产出的具名 GPU 资源(没有的就是 invalid handle)
    rhi::TextureHandle sceneColor;
    rhi::TextureHandle sceneDepth;
    rhi::TextureHandle gbufferNormal;
    rhi::TextureHandle gbufferAlbedo;
    // ...
    Flags<FrameCapability> provided;   // path 本帧实际提供的能力

    const RenderView&  view;           // 复用已有 RenderViewData
    FrameGraph&        graph;          // 复用已有 frame-graph
};

} // namespace duct::render
```

### 5.2 `IRenderPipeline` —— 整帧策略(配置期选定,sticky)

> RF-00 命名锁定：本节旧稿中的 renderer 层 `IRenderPath` 已重命名为
> `IRenderPipeline`。`duct::app::IRenderPath` 只表示 application adapter，不表示 renderer 内部主抽象。

```cpp
class IRenderPipeline {
public:
    virtual ~IRenderPipeline() = default;
    virtual auto Name() const -> std::string_view = 0;

    // 这条 path 支持哪些 provider —— 门控就发生在这里
    virtual auto SupportedShadingModels() const -> Flags<ShadingModelId> = 0;
    virtual auto SupportedGI() const -> Flags<GIProviderId> = 0;
    virtual auto SupportedGeometry() const -> Flags<GeometrySourceId> = 0;

    // 录制本帧:声明 frame-graph pass,产出 FrameContext
    virtual auto Render(RenderSetup& setup) -> Result<void> = 0;
};
```

### 5.3 `IGIProvider` / `IGeometrySource` / `IShadingModel` —— 被 path 选入的可替换技术

```cpp
class IGIProvider {
public:
    virtual auto Id() const -> GIProviderId = 0;
    virtual auto Requires() const -> Flags<FrameCapability> = 0;   // 我需要 depth+normals
    virtual auto Contribute(FrameContext& ctx) -> Result<void> = 0;
};
```

`IGeometrySource`、`IShadingModel` 同构:各自声明 `Requires()`,各自在 `FrameContext` 上工作。

### 5.4 `ISkyProvider` —— 独立缝(方案 C 的全部体现)

接口与 GI 几乎一样,但**不出现在 `IRenderPipeline::Supported*()` 里**。它通过 `FrameContext` 拿环境信息,任何 pipeline 都能用同一个 sky provider。"C" 在代码里的全部体现,就是它少一层门控。

```cpp
class ISkyProvider {
public:
    virtual auto Id() const -> SkyProviderId = 0;
    virtual auto Requires() const -> Flags<FrameCapability> = 0;
    virtual auto Contribute(FrameContext& ctx) -> Result<void> = 0;
    // 注意:不被任何 IRenderPipeline::Supported*() 门控
};
```

### 5.5 组装与门控(加载期一次性校验,然后 sticky)

```cpp
// 配置期:选一条 path,往里插 provider
auto setup = RenderSetup::Create(pathId);   // 选定,运行时不再换
setup.SetGI(giProviderId);        // path 校验:SupportedGI() 里有吗?没有 → Err
setup.SetGeometry(geomId);        // 同上门控
setup.SetSky(skyProviderId);      // sky 不走门控,直接接受
// 进一步:provider.Requires() ⊆ path 实际 provided 能力?否 → Err
```

**门控 = 两次集合校验:**
1. provider.Id ∈ path.Supported*()?(path 愿不愿意接纳这类技术)
2. provider.Requires() ⊆ path.provided 能力?(path 喂不喂得出这技术要的数据)

任一不满足 → 加载期返回 `Err`,显式拒绝,**不留运行时惊喜,不做 silent fallback**(符合项目 `Result<T>` / 无静默回退的非协商规则)。

---

## 6. 与当前代码的衔接

当前已有(见 `CODEBASE_REALITY.md`):RHI(Vulkan + D3D12 缝)、Frame Graph v0、以及一条**硬编码**的 `scene_color` 前向 PBR + IBL 路径(`engine/application/scene_preview_render_path.*`)。
RF-00 后，这条路径是迁移源：产品 scene rendering 的目标入口必须是
`RenderSetup` / `RenderFrameLifecycle`，再通过 application adapter 接入。

### 6.1 现有路径 = 第一条规范 path

那条 `scene_color` → `tonemap` 链,在本模型里**正好就是第一条规范 path**:

> **`IRenderPipeline::Forward(v1)`** —— 支持
> `ShadingModel::StandardPBR`、`GIProvider::IBL`、`GeometrySource::Traditional`、`SkyProvider::Cubemap`

### 6.2 现有结构里已隐含的契约雏形

- `scene_color`(HDR `R16G16B16A16_SFloat`)+ `SceneDepth`(`D32_SFloat`)交给 tonemap pass → **这就是一份原始的 `FrameContext`**。
- IBL `set=2` descriptor(environment params UBO + cubemap + BRDF LUT)→ **这就是一个 provider 契约**:environment provider 往固定 ABI 里填数据,scene shader 去读。

引擎已经在**无意识地**使用这套模式。"硬化"要做的,是把它从隐式 / 硬编码,变成**显式、具名、可注册的缝**。

### 6.3 硬化的最小动作(不实现任何新技术)

把今天硬编码的 `scene_color` 路径,变成**第一个注册在缝后面、可替换的** `Forward` path;其余四条缝先是空的(各自只有当前那一个 provider),留着以后插。**完全契合"冻结功能、硬化架构"阶段。**

---

## 7. 明确排除项(避免过度切缝)

以下不是顶层缝,提成顶层缝属于过度设计:

| 项 | 它实际是什么 |
|----|--------------|
| 透明(Transparency) | 每条 path 自带的 forward 子 pass(见 §4.2 物理约束) |
| 阴影(CSM / VSM / 点光阴影) | 某条 path 光照子系统的内部结构 |
| 抗锯齿(TAA / MSAA / 上采样) | path 内部或合成链的固定结构 |
| 后处理链(Bloom / SSAO / 色调映射) | frame-graph 末端的合成链(当前 tonemap 已是其一员) |

这些归各自所属的缝内部或合成链,**不提升为第五条以外的新顶层缝**。

---

## 8. 错误处理与不变量

- **加载期能力协商:** 所有组合合法性在加载期一次性裁定(§5.5),返回 `Result<void>`;非法组合显式 `Err`,绝不 silent fallback。
- **运行时 sticky:** pipeline 选定后不可运行时切换;切换 = 重建 `RenderSetup`(显式、重量级操作)。
- **契约版本化:** `FrameContext` / `FrameCapability` 是**带版本的 ABI**;新增能力是加位,不破坏既有 provider。
- **Frame Graph v0 现实约束:** 当前 frame-graph 仅 builder-only + 顺序执行,无自动 barrier / aliasing / pass 剔除。path 在此约束下**显式**声明 pass 与资源转换;自动 barrier / aliasing 是 frame-graph 自身的后续硬化,不是本方案前置。

---

## 9. 分阶段落地路线

每个阶段独立可出货,后一阶段不回头改前一阶段的缝契约。

| 阶段 | 目标 | 产出 | 契合当前阶段? |
|------|------|------|----------------|
| **S0 契约落地** | 定义 `FrameContext` / `IRenderPipeline` / `I*Provider` / `RenderSetup` + 门控校验 | 头文件契约 + 单元测试(门控接受/拒绝矩阵) | ✅ 纯硬化,无新技术 |
| **S1 Forward 收编** | 把硬编码 `scene_color` 改写为注册式 `Forward(v1)` path,现有 PBR/IBL/cubemap 成为其挂载的 provider | 行为不变的重构 + e2e 回归(DamagedHelmet 仍绿) | ✅ 硬化既有切片 |
| **S2 第二条缝实证** | 在 Forward 下加**第二个 provider**(如 `GIProvider::Probe` 或 `ShadingModel::Unlit`),验证缝真的可插拔 | 证明"加技术不动核心"的第一个实例 | ⚠️ 新功能,需解冻许可 |
| **S3 第二条 path** | 落地 `Deferred` path 骨架,验证 `FrameContext` 在多 path 下成立(门控真的拦住非法组合) | Deferred path + 能力协商实证 | ⚠️ 新功能,需解冻许可 |
| **S4+ 前沿技术** | mesh shader / 簇 LOD / 实时 GI 各自作为 provider 插入对应缝 | 按需,每个独立 batch | ⚠️ 远期 |

> S0–S1 属"硬化",可在当前阶段进行;S2 起涉及新技术,须按项目阶段策略显式解冻。

---

## 10. 测试策略

- **门控矩阵单测:** 构造合法 / 非法 (path × provider) 组合,断言加载期接受 / `Err`。这是本架构的**核心正确性面**。
- **契约一致性单测:** provider 的 `Requires()` 与 path 的 `provided` 能力做集合运算的边界用例(空集、超集、缺位)。
- **重构回归:** S1 后,既有真实 glTF e2e(DamagedHelmet skybox / IBL / roughness sweep)必须保持绿——证明"收编不改行为"。
- **可插拔实证:** S2 的第二 provider 必须有独立测试证明它在不改核心的前提下接入。

---

## 11. 未解问题 / 远期挂点(暂不实现,仅记录意图)

- **ShadingModel 与 shader 变体系统的关系:** path-owned shading model 落到 shader permutation 表的具体机制(变体宏 vs 运行时分支 vs 材质模板)留待 S2 细化。
- **GIProvider 多 provider 叠加:** 是否允许 baked + probe fallback 共存(粒度表标"基本一种 + fallback"),叠加语义留待 S2。
- **多视图 / 多 path 并存:** 编辑器视口与运行时视口是否各持一条 path(sticky 的作用域是"渲染器实例"还是"全局")留待 S3 明确。
- **`docscheck` 之外的机器强制:** 本方案落地为 `architecture/` 模块文档后,缝契约可纳入 `standards/` 机器强制清单。

---

## 12. 一句话总结

> **核心只认识五条缝;技术是插进缝里的可替换模块。三条高数据依赖的缝由 RenderPath 门控(path-owned),天空保持独立;真实的数据依赖被 `FrameContext` 这一份显式契约收编,path 与 provider 两边解耦——这样既能跑 Blinn-Phong,也能跑 Lumen,而且加新技术永远不用动核心。**
