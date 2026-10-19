# R2 方向光阴影（RF-14C）执行规格

> Status: 已完成，用户人工验收通过（2026-10-19，用户明确授权标记；自动验证及独立 golden 基线缺口沿用各次原始记录，不将人工验收写成缺失基线已补齐）
> Authority: [rendering-sample-scenes-plan §6 R2](../../plans/rendering-sample-scenes-plan.md)、[RF-14 §14C](../../plans/batch-rf-14-lighting-shadows-gi-sky-spec.md)
> 前置：P0 GPU timestamp、R1 材质与导入、当前 Forward 单方向光

## 1. 目标与范围

实现 Cascaded Shadow Maps (CSM)，为 Sponza 室内外场景提供高质量方向光硬阴影与 PCF 软阴影。解决近处透视走样，同时保持中远距离覆盖。

**做**：
- 4 级 CSM，实用混合分割方案（对数 + 均匀，λ=0.8；2026-10-18 用户追加条目 8）
- 四张独立 1024×1024 D32_SFloat 纹理，命名 shadow_map_cascade_0/1/2/3；先补双后端 descriptor array 合同，再以 uShadowMaps[4] 绑定
- 包围球取景 + texel 对齐（§2.4）：相机平移和原地旋转时阴影边缘不闪烁
- 以每级 texel 世界尺寸为单位的法线偏移 + 深度偏移（§2.5）
- PCF 4-tap 硬件过滤；更大核不属于本批默认实现
- 级间淡化带（blend band），消除可见接缝
- 每级 XY 范围只由相机 split 决定；光源 z 区间由投影者包围盒确定（§2.3）
- Alpha MASK 材质的 shadow caster 支持（`alphaMode=MASK` 的几何在 depth pass 执行 `discard`）

**不做**（推迟或明确排除）**：
- 按投影者/接收者收紧每级 XY 范围：会破坏 §2.4 的旋转稳定性
- RHI 光栅化 depth bias（需扩双后端管线状态，另行决定）
- PCSS / VSM / ESM（本批使用 4-tap 硬件 PCF）
- Point / Spot 光源阴影（本批只做 directional）
- 多个方向光的阴影（单光源验证通过后再扩展）
- 动态级数调整、per-object 阴影开关
- Shadow atlas 复用、persistent shadow cache

## 2. 算法选型与依据

### 2.1 CSM 级数与分辨率

本批固定选择，不是对其他引擎默认值的复述：

| 参数 | 值 | 理由 |
|---|---|---|
| 级数 | 4 | Sponza 室内外混合，近处需精度，远处天井 + 庭院需覆盖 |
| 每级分辨率 | 1024×1024 | 四张独立纹理；包围球取景使有效分辨率低于紧贴 AABB，以实测截图判断是否足够 |
| 深度格式 | D32_SFloat | RHI 已支持，精度充足，避免 D16 的量化伪影；不用 D24S8（无需 stencil） |

### 2.2 分割方案

使用 **实用混合分割**（Practical Split Scheme, GPU Gems 3）：

$$
C_i = \lambda C_{\text{log},i} + (1-\lambda) C_{\text{uniform},i}
$$

其中：
- $C_{\text{log},i} = n \left( \frac{f}{n} \right)^{i/m}$（对数分割，理论最优透视走样分布）
- $C_{\text{uniform},i} = n + \frac{i}{m}(f - n)$（均匀分割）
- $\lambda = 0.8$（用户指定默认权重）
- $n$ 为相机 near，$f=\min(cameraFar, shadowDistance)$；shadowDistance 默认 100 m，必须为正。
- $m=4$（级数）；$i \in [0, 4]$（分割平面索引）

**理由**：对数分割在近处分配过多、中远不足；均匀分割近处不足、远处冗余。混合方案平衡两者，适应 Sponza 的室内外过渡。

正交相机采用均匀四级分割，覆盖 near 到上述有效 far，包括 near 为零或负数的情况；
不把正交裁剪区间套入要求 near>0 的对数公式。透视相机仍使用上述 λ=0.8 混合分割。
有效区间为空时不生成阴影 pass。有效 far>0 保留 `0.9*far`～`far` 淡出；far≤0 用实际覆盖
端点 `[near, far]` 的末尾 10%：`width=0.1*(far-near)`、`start=far-width`。
例如 [-100,-1] 在 -10.9～-1 淡出，far=0 也不零除。两种情况统一计算
`mix(shadow, 1, saturate((depth-start)/width))`；这里保留正 far 外观，跨零处不连续。
淡出和选级都使用沿相机前方的 view depth，不使用到相机的直线距离；范围外像素按受光处理。
near=.1、cameraFar=1000、shadowDistance=100 时
第 0 级 split 约 5.465 m；shadowDistance 大于 cameraFar 时以 cameraFar 为准。

### 2.3 投影范围

RF-14C 只要求范围明确，不要求与场景无关。本批：

1. 光源视图旋转只由光方向决定（up 取世界 Y，光方向接近竖直时取 Z），不随相机朝向变化；
   光源空间网格原点固定在世界原点，不锚定相机位置。
2. 每级取该级 view 区间（含 §2.6 向前延伸的 blend 段）8 个角点的包围球。半径只由投影参数与
   split 决定，向上取整到固定步长以消除浮点抖动。XY 范围 = 球心 ± r，
   `texelWorld[c] = 2r / 1024`。
3. 光源 z 区间：上游端取 min(本帧收集的投影者——含视锥外 OPAQUE/MASK——世界包围盒最上游点,
   包围球最上游点)，下游端取包围球最下游点。不使用固定上游距离；z 区间只影响深度精度与投影者
   收录，不影响 XY 稳定性。
4. shadow matrix = `Ortho * lightView`（引擎列向量约定）。
5. RecordShadow 前按每级实际正交盒剔除投影者世界 AABB，只提交与本级盒相交的 draw。
   此剔除发生在完整 caster 收集之后，保留视锥外投影者；不更改取景稳定化的 XY 范围。

### 2.4 稳定化

球心在光源空间的 XY 对齐到 `texelWorld[c]` 网格后再构造正交投影。每级尺寸不随朝向变化、网格
原点固定，因此相机平移与原地旋转时同一世界点落在相同 texel 位置（小数部分不变）。代价是
包围球大于紧贴 AABB，有效分辨率下降。

依据：Valient《Stable Rendering of Cascaded Shadow Maps》（ShaderX6）、Microsoft《Common
Techniques to Improve Shadow Depth Maps》中 texel 大小移动与固定尺寸取景、MJP《A Sampling of
Shadow Techniques》的 stabilized cascades。

### 2.5 偏移

偏移不以归一化深度表达：正交深度区间随场景和级别变化，同一数值在不同级对应的世界距离不同。
两项均以该级 texel 世界尺寸为单位，blend 时两级各用自己的换算：

1. **法线偏移**：采样位置沿几何法线（插值顶点法线，不用法线贴图结果）移动
   `normalOffset × texelWorld[c] × (1 − saturate(N·L))`。
2. **深度偏移**：比较深度减去 `depthBias × texelWorld[c] / depthRange[c]`（正交投影下世界距离
   到 clip 深度的线性换算）。

`depthBias`、`normalOffset` 单位为 texel，Inspector 提示范围 0–4。本轮三机位、双后端静态对照后，
代码默认值保留为 **1.0 / 1.0 texel**：0/0 在天井受光墙面产生条纹状 acne，1/1 消除这些条纹；
4/4 会进一步缩小接触处的细阴影，不作为默认值。过大导致 Peter Panning，过小导致 shadow acne。

依据：用户的偏移合同及 2026-10-18 阴影距离追加条目；`engine/scene/components/light.h` 的默认值；
`build/verification/r2-directional-shadow/final-corrections/comparisons/` 的双后端三偏移对照。
当前原始三机位和拱门 PNG/相机参数在 `final-corrections/captures/editor/{default,small,large}/`，
均使用编辑器 near=.1、far=1000。`rework/` 保留距离上限调整前的证据。静态图中多处地面已处于
全阴影，不能据此充分判断所有柱脚/墙脚接触质量；该项连同连续运动、Inspector 调参仍由用户人工验收。

### 2.6 PCF 过滤

本批使用 4-tap 硬件 PCF（`SampleCmpLevelZero` with linear compare filter）。更大核待单独性能与交互合同。

级间 **blend band**：每级 split 区间末端 15% 区域同时采样相邻两级并线性插值，消除接缝。Shader 动态分支，大部分像素只读一级。

**不做**：PCSS（penumbra 估计 + 可变核）、anisotropic filtering on shadow（实用性低）。

### 2.7 Alpha 材质支持

Shadow caster pass 使用简化 shader，只输出深度。对 `alphaMode=MASK` 的材质：
- Vertex shader 传递 UV + base color texture coordinate
- Pixel shader 采样 base color alpha，`if (alpha < alphaCutoff) discard;`

不做 `BLEND` 模式的半透明阴影（需 variance/moment shadow 或 deep shadow，复杂度高）。

## 3. Pass 预算

从 [rendering-sample-scenes-plan §5](../../plans/rendering-sample-scenes-plan.md) 的**后续功能可分配余量**中划出：

| 分辨率 | 可分配余量 | 本批预算分配 | 细分 |
|---|---|---|---|
| 1080p | 9.4 ms | **2.0 ms** | Shadow depth: 0.8 ms; Scene shading (含 PCF): 1.2 ms |
| 1440p | 13.2 ms | **3.0 ms** | Shadow depth: 1.2 ms; Scene shading: 1.8 ms |
| 4K | 31.9 ms | **6.0 ms** | Shadow depth: 2.5 ms; Scene shading: 3.5 ms |

预算是本批分配上限，不来自逐项估算。返工前（紧贴 AABB）实测：四级 shadow depth 合计
0.13–0.29 ms，新增合计 ≤ 0.32 ms（`build/verification/r2-directional-shadow/budget-tables.md`）。
阴影距离与逐级剔除后的六组重测：shadow depth 均值 0.081–0.113 ms，新增合计最大 0.168312 ms，
全部通过原预算；完整配置和波动限制见 [Sponza 基线](../../reference/rendering/sponza-gpu-baseline.md)。

超出预算时先调查并报告，不自动改成 3 级或 512 分辨率；本批固定 4×1024。

## 4. 实现细节

### 4.1 RHI 扩展

- 复用已有 `RenderingInfo::depthAttachment`，增加显式 `hasColor=false`，不引入另一套 render pass 描述。
- Vulkan 使用已有 dynamic rendering，colorAttachmentCount=0；D3D12 使用 OMSetRenderTargets(0, nullptr, DSV)。
- 无颜色时允许 vertex-only pipeline；MASK 另带 fragment shader。
- descriptor array：布局 count 表示固定元素数，BindGroupWrite.arrayElement 逐元素写入；越界失败；D3D12 表连续分配且全部元素参与资源保活。
- shader manifest 的 resource 行允许第十列 count，省略表示标量 1；0 或非法值失败。

### 4.2 Frame Graph Pass 组织

新增 4 个 depth pass + 1 个修改的 scene_color pass：

```
shadow_depth_0 (Owner=Scene, passType=Graphics)
  ├─ Input: scene geometry (all OPAQUE + MASK)
  ├─ Output: shadow_map_cascade_0 (Texture, 1024×1024, D32_SFloat, DepthStencilAttachment)
  └─ Shader: shadow_depth.vert + shadow_depth_mask.frag (optional discard)

shadow_depth_1 / shadow_depth_2 / shadow_depth_3 (同上)

scene_color (原有，修改)
  ├─ Input: shadow_map_cascade_0/1/2/3 (Sampled)
  ├─ 原有 inputs 保持
  ├─ Pixel shader 增加 CSM 选择 + PCF 采样
  └─ Uniform: 4×shadowMatrix, 4×splitDepth, 4×texelWorld, 4×depthRange, depthBias, normalOffset, blendBandSize
```

### 4.3 Shader 接口

接口以源码为准，规格不维护伪代码。

**Shadow depth**：`shaders/scene_renderer/shadow_depth.vert.*`；MASK 用 `shadow_depth_mask.frag.*`，保留现有
Standard PBR 的 UV 选择/变换、base color factor 与 vertex color alpha。

**Scene shading**：级选择、法线偏移、深度偏移、PCF 与 blend 见
`shaders/scene_renderer/shadow_sampling.glsli` / `.hlsl`。

### 4.4 CPU 端逻辑

`engine/rendering/pipelines/forward/cascaded_shadow_manager.*`。输入：相机 view/projection、指向光源的方向、
shadowDistance、本帧投影者世界包围盒；输出每级 shadow matrix、split depth、`texelWorld`、`depthRange`。流程：split（§2.2）→
每级包围球与半径取整（§2.3）→ 球心 texel 对齐（§2.4）→ z 区间（§2.3）→ `Ortho * lightView`。

### 4.5 Forward Pipeline 修改

在现有 PipelineInstance 的 PrepareGpuFrame / AssembleFrameGraph 中：
1. 检查 scene 中是否有 `DirectionalLight` 且 `castsShadow=true`
2. 是：调用 `shadowManager.Update(camera, light)`
3. 注册 4 个 `shadow_depth_N` pass 到 frame graph，依次绘制 OPAQUE + MASK 几何
4. `scene_color` pass 声明依赖 4 个 shadow map texture（`AddTextureRead`）
5. 绑定 shadow uniforms 到 descriptor set，传入 shader

### 4.6 材质系统适配

已有 `alphaMode` / `alphaCutoff` 字段（R1a 引入）。Shadow depth pass 需要：
- OPAQUE：正常绘制，无 pixel shader（depth-only）
- MASK：绑定 base color texture + alphaCutoff，pixel shader discard
- BLEND：不参与 shadow caster（半透明物体不投影，或投模糊影需复杂算法）

新增 `MaterialResource::IsShadowCaster()` 判断 OPAQUE || MASK。

## 5. 验收方法

### 5.1 功能验收

**固定机位对照**（Sponza 室内外 3 个位置）：
1. **室内柱廊**：近处柱子自阴影无 acne，柱脚/墙脚接触处阴影不脱离
2. **庭院中心**：地面植物投影，中距离柱子阴影无明显走样
3. **天井仰视**：远处梁柱阴影覆盖，边缘无级间接缝

**交互验证**（用户人工验收）：
- 原地旋转相机：阴影边缘不闪烁
- 平移相机：阴影边缘不闪烁；级间过渡平滑
- 改变光源方向：阴影方向正确，形状合理

**材质验证**：
- OPAQUE 物体（石墙、地面）：正常投影
- MASK 物体（带镂空的装饰）：镂空区域无阴影，实心区域有投影
- BLEND 物体（半透明窗户，如有）：不投影或根据实现策略验证

### 5.2 性能验收

在 Vulkan 和 D3D12 上各跑一次 Sponza 基准（1080p / 1440p / 4K），记录：
- 4 个 `shadow_depth_N` pass 的总耗时（GPU timestamp）
- `scene_color` pass 的新耗时（对比 R1c 基线）
- 整帧 GPU 总时间

**门禁**：
- 1080p：shadow depth ≤ 0.8 ms，scene_color 增量 ≤ 1.2 ms，新增 shadow depth + scene_color 增量 ≤ 2.0 ms
- 1440p：shadow depth ≤ 1.2 ms，scene_color 增量 ≤ 1.8 ms，新增 shadow depth + scene_color 增量 ≤ 3.0 ms
- 4K：shadow depth ≤ 2.5 ms，scene_color 增量 ≤ 3.5 ms，新增 shadow depth + scene_color 增量 ≤ 6.0 ms

超出预算按 §3 调查报告，不自动降级。

### 5.3 质量对照

人工对照 Khronos Sponza 参考截图（glTF-Sample-Assets repo 官方渲染）：
- 阴影方向与参考一致
- 自阴影无明显 acne 或 Peter Panning
- 边缘为 4-tap PCF 硬阴影

不要求像素级匹配（参考图可能用不同算法），只验证视觉合理性。

### 5.4 稳定性与回归

- 当前 CTest 回归保持通过（实际数量以本次发现与运行结果为准）
- 新增测试：
  - `test_shadow_depth_pass.cpp`：depth texture 创建、clear、绑定
  - `test_csm_split_calculation.cpp`：split depth 计算正确性（near=0.1, far=1000, 4 级）
  - `test_shadow_matrix_texel_snap.cpp`：同一位置原地旋转相机、或沿任意方向平移时，各级投影尺寸不变，
    固定世界点的 shadow texel 坐标小数部分不变；各级覆盖其 view 区间（含 blend 段）全部角点
  - 偏移换算：同一 texel 数在不同级、不同 `depthRange` 下得到的世界距离按 `texelWorld[c]` 缩放
- near=.1、far=1000、shadowDistance=100 时，第 0 级 split≤6 m；距离超过相机 far 时按 far 截断。
- 0.9D 不改变可见度，0.95D 为原可见度与受光的中点，D 及更远处完全受光；验证在线性光照域进行。
- 每级只保留与实际正交盒相交的 caster 世界 AABB；范围外 caster 不进入该级 draw 列表，次帧重新计算。
- GPU 回归：DamagedHelmet、FlightHelmet 原场景阴影正确（单物体 + 环境光，无复杂遮挡）

### 5.5 文档同步

- 更新 [CODEBASE_REALITY](../../architecture/CODEBASE_REALITY.md)：现有阴影算法、pass 组织
- 新增 [Shadow System 模块合同](../../architecture/01-core/03k-render-pipeline-forward.md)（如需要）
- 更新 [Forward Pipeline 合同](../../architecture/01-core/03k-render-pipeline-forward.md)：shadow pass 依赖与 uniform 接口
- 更新 [Sponza GPU 基线](../../reference/rendering/sponza-gpu-baseline.md)：新基线数据（shadow 开启后）

## 6. 不确定项与风险

| 问题 | 影响 | 缓解 |
|---|---|---|
| 偏移取值（acne vs Peter Panning） | 视觉质量 | Inspector 复用浮点输入/拖拽，开启 castsShadow 后显示 Shadow Depth Bias、Shadow Normal Offset（texel）；三机位定默认值 |
| Alpha MASK 材质的 shadow depth 性能 | Shadow depth 超预算 | 限制 MASK 材质数量，或简化 pixel shader（只读 alpha 通道） |
| 4 级 CSM 对 Sponza 仍不够（极近 + 极远） | 近处仍有走样 | 接受限制，或增加到 5 级（需调整预算） |
| 包围球降低有效分辨率 | 近处阴影变糊 | 与返工前截图对比并报告；不自行改回紧贴 AABB |

## 7. 交付清单

- [x] RHI depth-only pass 支持（Vulkan + D3D12）
- [x] Frame graph `shadow_depth_N` pass（4 个）
- [x] Shadow depth shader（vertex + pixel for MASK）
- [x] `CascadedShadowManager`：包围球取景、球心 texel 对齐、真实投影者世界包围盒决定 z 区间
- [x] Scene shading：几何法线偏移 + texel/depthRange 深度换算，两级 blend 分别换算
- [x] Forward pipeline 集成（shadow pass 注册、uniform 绑定）
- [x] 材质 `IsShadowCaster()` 判断
- [x] DirectionalLight schema 3、持久化与 Inspector 使用 texel 偏移及米制 shadowDistance，无旧别名
- [x] 测试按 §5.4 更新；本轮严格 GPU 门禁 79 项通过、零跳过，最新 shader 的双后端 ForwardShadow 4 项及拱门环境光 4 项通过
- [x] 本轮完整 CTest：4976 项通过、零失败；日常配置另有195个GPU用例Disabled，不计作通过。clang-format、error policy、23个shader校验、diff检查通过；20个已有测试文件修改逐项说明
- [x] Vulkan + D3D12 Sponza 基准重测（1080p/1440p/4K，六组预算均通过）
- [x] 32 张 1600×900 原图：默认相机裁剪面的三机位 × 双后端 × 三偏移组 18 张；拱门开关阴影及偏移 8 张；收紧裁剪面对照 6 张。默认值 1/1 texel
- [x] schema 2 历史 payload 进入 opaque store、旋转编辑缓存、错误日志与退出提示、shadowDistance、逐级 caster 剔除
- [x] 拱门黑带归因并修复：掠射角 N·V≤0 时错误关闭 IBL，与 CSM 开关无关；保留同机位 shader 修复前后图
- [x] 文档同步（CODEBASE_REALITY、Forward 合同、scene-world schema、基线）
- [x] 用户人工验收（相机旋转/平移、Inspector 调参；2026-10-19 用户明确确认通过）

本轮收尾原始证据、失败尝试与最终结果在 `build/verification/r2-directional-shadow/final-corrections/`，
入口为 `verification.md`。`rework/` 为距离上限调整前的稳定化结果；根目录是更早的紧贴 AABB 结果，
均作为返工前对照保留。连续运动、接触阴影质量和 Inspector 输入手感已由用户验收通过。

## 8. 后续扩展（不在本批）

- Point / Spot 光源阴影（需 cube map 或 hemicube）
- 多方向光（需 shadow atlas 管理）
- PCSS 软阴影（需 blocker search + 可变核）
- VSM / ESM / EVSM（需双通道 depth + variance 存储）
- 按投影者/接收者收紧 XY 的 scene-dependent 取景（需另解决旋转稳定性）
- 动态级数调整（按相机速度、场景复杂度）
- Persistent shadow cache（静态场景复用上一帧 shadow）

## 9. 本轮裁定补充

- DirectionalLight.castsShadow 对新建方向光默认为 false。Inspector 复选框显式开启；偏移字段为 `shadowDepthBias`、`shadowNormalOffset`（texel 单位，§2.5），shadowDistance 默认为 100 m。当前 schema 3 删除 directionTowardLight；schema 2 记录按 opaque 合同保留，不解码、不迁移，不保留旧字段别名。依据：2026-10-18 用户收尾条目 1、追加条目 8。
- 编辑器真实入口为 `Create → Light → Directional`，创建后自动选中；Inspector 勾选 `Casts Shadow` 开启。创建和属性修改进入现有场景命令栈，支持撤销/重做与保存；不能以测试构造的方向光替代产品创建入口验收。
- 默认关闭时保持原场景路径与画面；开启时收集视锥外 OPAQUE/MASK caster，作者隐藏对象与 BLEND 不投影。
