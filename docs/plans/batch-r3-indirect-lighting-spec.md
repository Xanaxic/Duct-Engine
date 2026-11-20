# R3 间接光设计规格

> 状态：R3a第1–5片与第0步性能修正已实施；第5片 capture、GGX、整代预览和事务发布见§6.10。
> 第6片已按维护者最终A/B规格接入DomainSession自动排队、菜单与烘焙UI；实际截图、帧统计和人工验收仍待完成。
> 第1–2片历史基点 `09b790db` 及结果见§6.5；第5片起点 `df789d24`（XB之后），2026-10-20；不代表完整R3a人工验收通过。
> 第3–4片起点为 `59b347ea`，已提交为`09cece28`；验证见§6.7。XB注册表批次已完成（§6.8）；它不含第5片发布，后续实现见§6.10。
> 上级依据：[样例计划](rendering-sample-scenes-plan.md) §5、§6 R3/R4/R7、R-U8/R-U11，
> [RF-14D](batch-rf-14-lighting-shadows-gi-sky-spec.md#rf-14d-indirect--reflection-合同)。
> 不保存Sponza场景、不修改其他规格、不引入新外部依赖；XB、benchmark及第0步已分别提交，第5片与编辑器补充仅自查、不提交。
> §1.3临时shader实验已完成并撤回；本轮正式实现另见§6.5，两者的证据分别保留。
> §7.1的D01–D16为已裁定的目标行为，不代表已经实现；依赖引入、UI及资源容量准入的剩余阻塞见§7.2。

> 缺口收口片 4：HDR 卷积当前由 `render_assets::ConvolveEnvironment` 完成；共用 GGX 为
> `PrepareCubePrefilter` / `PrefilterCubeFace`，不携带探针身份。工具入口为
> `duct_asset_importer --import-environment <in.hdr> --output <out.ductenv>`，不再启动 Python。
> 下文历史基点中已删除工具的源码位置仅作当时算法证据，不是现行调用入口。

## 1. 当前事实与问题归因

### 1.1 Forward 的实际组合

下表记录`09b790db`基点事实；本轮共享查询与D13接线见§6.5。路径相对仓库根目录，行号对应该基点。

| 事实 | 源码依据 |
|---|---|
| 漫反射 direct 与 GGX 镜面 direct 由单方向光计算；法线贴图影响着色法线 | `shaders/scene_renderer/scene_shading.glsli:96–148`；HLSL 对应 `scene.frag.hlsl:105–157` |
| 先设 `ambient = albedo * ambientStrength`；IBL 开启后整项替换为 `kD * irradiance * albedo / π + prefilteredRadiance * splitSumBRDF`，不与常数 ambient 相加 | `scene_shading.glsli:150–168`；`scene.frag.hlsl:160–179` |
| AO = `mix(1, textureAO.r, strength)`；最终为 `ambient * AO + direct * CSM + emissive`。当前同一个 AO 标量同时乘 diffuse/specular indirect，不乘 direct/emissive | `scene_shading.glsli:170–175`；`scene.frag.hlsl:181–186` |
| irradiance bake 已包含余弦卷积的 π；consumer 除 π，不能再次卷积或重复除 π | `tools/generate_ductenv_from_hdr.py:277–308`；`scene_shading.glsli:158–159` |
| 有有效环境就开启 IBL；显式允许无环境时使用 inert binding 并关闭 IBL。被选资产损坏、空引用、多活动环境不能偷偷当作“无环境” | `engine/rendering/pipelines/forward/forward_environment.cpp:137–205`；`forward_frame_uniforms.cpp:23–29` |
| 编辑器灰背景不代表没有环境照明：viewport fallback 是默认环境，`drawSkybox=false` | `editor-app/app/workbench/viewport/editor_viewport_controller.cpp:255–260`；`editor-app/app/render/editor_render_path.cpp:1220–1224` |
| 场景环境选择目前最多一个活动实例；不是现成的局部探针选择器 | `engine/rendering/scene_renderer/render_environment_system.cpp:40–92` |
| `.ductenv` 当前存环境 cube、irradiance cube、prefilter cube；BRDF LUT 独立，GPU 驻留沿现有 owner | `engine/resource/resource_types/environment_resource.h:15–28`；`forward_environment.cpp:21–105` |
| 已有材质 UV1 存储/导入，不等于已有 lightmap 展开、atlas 或实例映射 | `tools/asset_importer/gltf_mesh_import.cpp:268–269,358–370` |
| 当前Sponza对照入口以一个MeshRenderer挂整个导入模型；只有物体中心的一次probe选择不足以表达同模型室内外不同体积 | `tests/integration/rendering/test_gpu_real_model_e2e.cpp:3134–3158`，本次实际资产有103个primitive；上级“按物体选择”的粒度取舍见D02 |
| R4 尚未实现：公共 binding 只有 UniformBuffer / CombinedImageSampler；枚举中的 Compute stage 不等于已有 compute pipeline/Dispatch | `engine/rendering/rhi/rhi_bind_group.h:13–23`；[R4 既定范围](rendering-sample-scenes-plan.md#r4--rhi-storage-buffer-与-compute) |

### 1.2 Sponza 的 AO 核对

核对的是清单固定的 Khronos Sponza，不能泛指所有来源或用户另外导入的 Sponza。

- 清单 revision：`8ea0867004bd62e22abc5a80fc827f5e734a3833`，见
  `tests/data/gltf_samples_manifest.json:1–3,279–282`。
- 本地原始 `Sponza.gltf` SHA256：
  `646c10cbc8fab990ca29f363e90e2d65155f3a3569506852eb1434a9465b9501`。
- **本次实际读取**：25 个材质，0 个 `occlusionTexture` 绑定；24 个 metallic/roughness 绑定。
  103 个 primitive，0 个提供 `TEXCOORD_1`。不能因 metallic/roughness 图存在，就把它的 R 通道擅自当作 AO。
- 导入器按 glTF 的 `occlusion_texture` 读取 URI、strength；空 URI 保留空引用，不自动生成 AO。
  依据：`tools/asset_importer/gltf_mesh_import.cpp:105–129`、
  `material_asset_output.cpp:388–405`。
- Forward 空 AO 引用走白色 fallback，故实际 AO 因子为 1，对图像没有遮蔽作用。
  依据：`engine/rendering/pipelines/forward/forward_material_bindings.cpp:48–58,226–228`、
  `engine/rendering/render_assets/material/standard_pbr_material.cpp:27–49`。

结论：这个样例没有绑定可生效的 AO，**不是已有 AO 被导入器丢掉**。材质/UV 核对原始结果保留于
`build/verification/r3-indirect-lighting/sponza-ao-audit.json`，不是新产品资产。

### 1.3 方向光核对与两组隔离实验

**入口参数已查证，不能把99.7792%近黑直接解释成“灯关闭”。**

| 设置 | RealModelComparison / Sponza实际值 | 源码依据 |
|---|---|---|
| 光源世界旋转 | `TryFromToRotation((0,0,-1),(.35,.8,.45))`；按源码公式计算xyzw约`(.782252,-.342235,0,.520534)`，不是Inspector欧拉角或GPU读回 | `tests/integration/rendering/test_gpu_real_model_e2e.cpp:3186–3200`；`engine/core/math/quat.h:273–300` |
| 朝向语义 | `directionTowardLight≈(.356291,.814379,.458088)`；光传播方向为其负方向 | `engine/rendering/scene_renderer/render_lighting_system.cpp:88–91,138–153`，将世界旋转作用于局部`-Z`后归一；shader的`L`指向光源 |
| Color / Intensity / Ambient Strength | 白色 / **4.0** / **.12**；IBL有效时.12不会另加一次 | 同入口`3196–3199`；`engine/scene/components/light.h:8–15`；§1.1 |
| Casts Shadow / Shadow Distance | 本次环境参数`DUCT_REAL_MODEL_SHADOWS=on`，故true；入口未覆盖distance，沿用**100m**；Depth Bias/Normal Offset均1 texel | 入口`3193–3199,4248–4260`及`light.h:12–15` |
| 相机 | 原柱廊`interior`：eye=(9,-4.4,3.7)，target=(-9,-4.4,3.7)；补拍`atrium`：eye=(0,-4,0)，target=(0,4,.5) | 同文件`4275–4280`；`.camera.json`亦记录实际值 |
| 环境/裁剪 | 活动默认环境；FOV60°、near=.1、far=1000、1600×900 | 同文件`3203–3211,3119–3121,4261–4270`及图像sidecar |

注意**性能入口不是这套灯光**：`tests/benchmark/rendering/bench_gpu_frame_timing.cpp:245–253`
使用朝向(0,1,0)、默认intensity=1、ambient=.03，阴影由启动参数决定；不要把它与本次静态对照图混为同一配置。
本次没有发现入口关闭太阳/强度为零/方向朝下的设置错误，也没有修改光照设置。
该角度和取景不适合证明“太阳照到地面”；这属于诊断机位的覆盖不足，不作为改灯的授权。

**统一方法**：沿已有`Manifest/RealModelComparison.RendersForwardPng/Sponza`真实Forward入口
（同文件`4235–4293`、`RenderImportedModelImage:2914`），只临时改GLSL
`shaders/scene_renderer/scene_shading.glsli:174`和HLSL `scene.frag.hlsl:185`的最终颜色式：

| variant | 最终颜色表达式 |
|---|---|
| 默认 `default` | `ambient * occlusion + direct + emissive` |
| 间接光置零 `indirect-zero` | `ambient * 0.0 * occlusion + direct + emissive` |
| 仅间接光 `indirect-only` | `ambient * occlusion + direct * 0.0 + emissive` |

25个材质的emissive factor均为零，保留emissive不影响本样例隔离。没有改BRDF、CSM、
环境、曝光或材质；没有保存场景。天空走单独的skybox pass，**不被上述表面shader实验置零**。
所以全图亮度包含天空，不能拿来计算太阳贡献；补拍另报人工指定、完全落在几何上的ROI。
Y′8均为显示编码RGB8的`.2126R+.7152G+.0722B`，经过tonemap，**不是线性HDR能量百分比**。

| 机位/区域（像素左上含、右下不含） | 默认平均Y′8 | 间接光置零 | 仅间接光 | 其他实测 |
|---|---:|---:|---:|---|
| 原柱廊，全图 | 50.131 | .049 | 50.075 | 间接光置零时99.7792%像素三通道均≤5；仅间接时99.6717%与默认RGB字节相同 |
| 中庭`courtyard`，全图（含天空） | 52.690 | 2.623 | 52.055 | 置零后96.3658%近黑；只是探索图，不能当阳光地面对照 |
| 中庭地面ROI `(450,700)–(1100,900)` | 78.974 | **0** | 78.974 | 100%像素在去direct后与默认相同，该地面仍处于阴影中 |
| 天井`atrium`，全图（含天空） | 76.476 | 42.368 | 72.178 | 天空保留导致全图均值不可用于光能归因 |
| **天井受光墙面ROI** `(300,200)–(1300,250)` | **144.483** | **66.791** | **107.502** | 去direct后仅10.386%像素与默认相同，直接光贡献清楚可见 |
| 天井背阴墙面ROI `(300,555)–(1300,600)` | 53.366 | **0** | 53.366 | 去direct后100%像素与默认相同；与受光面组成同图的直射/背阴对照 |

**原柱廊是不是完全在阴影里？不是全图每一点都如此，但可见主体处于阴影。**
补充同柱廊机位、仍间接光置零、只将已有运行参数改为`SHADOWS=off`：平均Y′8由.049升至27.082，
近黑像素由99.7792%降至51.7710%，地面/部分立面恢复直接光。剩余黑面还受`N·L`等BRDF条件限制
（GLSL `124–148`），不能全部叫作阴影。原图仍有少量直接光，故不宣称“全图完全被遮挡”。
模型中心化后的包围球半径约18.548m，加柱廊eye距原点约10.68m，最远观察点上界不足30m，
也不能把此现象归给100m距离的90–100m淡出段。
对源glTF的四个离地采样点（y=-5，高于约y=-5.232的可见地面）沿L作诊断射线均遇到OPAQUE面，
距离分别约2.623/.255/3.521/2.795m。只作双面几何求交、排除MASK，支持所测点存在几何遮挡；
不是逐像素GPU/背面剔除的可见性证明，详见`followup/geometric-sun-rays.json`。

**对照图与复核材料**（均本地、不进Git）：

- 原柱廊三图：[默认](../../build/verification/r3-indirect-lighting/captures/default/vulkan/Sponza.png)、
  [间接光置零](../../build/verification/r3-indirect-lighting/captures/indirect-zero/vulkan/Sponza.png)、
  [仅间接光](../../build/verification/r3-indirect-lighting/captures/indirect-only/vulkan/Sponza.png)。
- **新天井三图**：[默认](../../build/verification/r3-indirect-lighting/followup/atrium/captures/default/vulkan/Sponza.png)、
  [间接光置零](../../build/verification/r3-indirect-lighting/followup/atrium/captures/indirect-zero/vulkan/Sponza.png)、
  [仅间接光](../../build/verification/r3-indirect-lighting/followup/atrium/captures/indirect-only/vulkan/Sponza.png)。
  这是已有天井受光上部墙面机位；没有把中庭阴影地面冒称为日照地面，也未增加新的C++相机入口。
- [柱廊直接光、阴影关闭](../../build/verification/r3-indirect-lighting/followup/atrium/captures/interior-direct-shadow-off/vulkan/Sponza.png)。
  首轮同名探索图漏编译无阴影shader，**无效、未计入统计**；`followup/interior-shadow-off-invalid.txt`标记，
  上述有效补拍同时编译`scene.frag.*`和`scene_shadowed.*`，没有用错误对照支撑结论。
- `followup/image-statistics.json`保存各ROI、指标与公式计算的光向量；每组相机sidecar字节一致。
  `followup/atrium/run-experiment.ps1`、`experiment-runs.json`、逐次result/log及source.diff记录运行。
  原柱廊3次、新中庭3次、新天井3次及有效关闭阴影1次，均各完成1项出图；这不是质量验收golden。

最终所有临时源/产物/包清单逐字节恢复：新实验的**7个文件SHA256全部相等**（两源、四份SPIR-V/DXIL、
`shader_packages.ductshader`），见`followup/atrium/restored-shader-hashes.json`；首轮只动5个文件亦已恢复。
恢复后现有`tools/validate_shaders.py`的23项源/产物/manifest校验通过，见`followup/shader-validation.log`。
最终`git diff --stat -- shaders engine editor-app tests tools`为空；仅本文修订、原有R2状态差异保留。
HLSL四份隔离产物编译成功，但本次**只出Vulkan图，没有实测D3D12图像**，不声称图像完全等价。
正式关闭indirect/indirect-only/AO-only/producer调试视图按已裁定D13列入R3a，本轮不实现。

### 1.4 “该暗不暗”的成因分层

| 成因 | 证据与确定程度 | 应由哪项解决 |
|---|---|---|
| 全局天空 irradiance 按法线采样，缺少位置和墙体可见性；室内仍收到室外天空能量 | shader输入/采样已证实；§1.3只在背阴柱廊/天井背阴ROI支持indirect主导；天井受光ROI有显著direct，尚不能量化diffuse/specular各占多少 | 照明探针/方向性 lightmap，不能靠调黑全部 HDRI |
| 全局 specular IBL 没有室内反射范围；粗糙表面也可能出现天空色泄漏 | 当前 shader 已证实；[Epic 反射环境说明][S1]也明确此类限制 | 局部反射探针、空间选择及可见性；盒形视差校正本身不解决隔墙漏光 |
| 样例没有 AO 绑定，局部接触/凹角没有这层近场遮蔽 | §1.2 已证实 | 材质 AO 或近场屏幕 AO；它们不产生反弹光 |
| 无 IBL 时常数 ambient 没有遮挡信息 | shader 已证实；当前 IBL 开启时它不是另一个被相加的亮度来源 | 纳入显式缺失策略，禁止再叠加一个常数补亮项 |
| 当前灯光/取景让柱廊和所拍中庭地面落在阴影；CSM只挡方向光，不能为间接光提供墙体可见性 | §1.3开/关阴影对照与采样射线；`scene_shading.glsli:170–174`、`shadow_sampling.glsli:27–43`。原机位不足30m，不是100m距离淡出 | 先确认观察点/距离，不能把所有亮处都归咎于 GI |
| 曝光、材质反照率、环境白平衡影响观感 | 本轮没有有效隔离实验，不能认定为新增 bug | 固定条件后再判断，不在本规格顺手修改 |

## 2. 已裁定的间接光输入合同（待实现）

### 2.1 既定边界

RF-14D / R-U7 / R-U8 已决定：区分 irradiance、incident/specular radiance、已着色 radiance、AO；
第二实现声明替换/残差/权重，不能无条件相加；只有一个 Forward provider。
以下字段和政策按§7.1用户裁定落实；均为目标合同，不能视作当前已有API。

### 2.2 查询与返回语义

输入为世界位置、几何/着色法线、视线与 roughness；有有效 lightmap 的表面另提供稳定实例绑定和
atlas UV。probe/volume 的选择由真实 Scene 身份、覆盖与有效性决定，不由临时 RHI handle 或路径 hash 决定。

| 量 | 明确语义 | 缺失与有效性 |
|---|---|---|
| `irradiance(p,n)`，RGB | 线性 HDR、入射光经余弦积分后的 E；不含接收面的 albedo/metallic/BRDF。间接 diffuse 为 `kD * albedo * E / π` | 黑色可为有效结果，不能拿“值为零”判断缺失；单独有覆盖/有效状态 |
| `specularRadiance(p,r,roughness)`，RGB | 与现有 GGX prefilter 约定一致的入射预滤波 radiance；尚未乘接收面 Fresnel 和 BRDF LUT | 与 diffuse 独立选择/回退；diffuse probe 不能伪装成高频镜面反射 |
| `diffuseVisibility` / `specularVisibility` | 无量纲衰减因子及其尺度/是否已计入 producer；不是另一份光能 | 缺少额外 AO 时为 1；bake 已含的墙体遮挡不再重复乘一次宏观遮挡 |
| `coverage`、`validity`、producer 身份 | 分清未覆盖、无效资源、有效黑色、显式关闭；混合权重与颜色解耦 | 权重只在同一语义域内归一化；坏资产不转成 valid=false 来隐藏错误 |
| probe 可见性辅助数据 | 方向距离一阶/二阶矩与有效 probe 状态；用于插值权重，不是直接加到颜色里的 AO | 缺少数据只能选择已批准的另一表示，不伪造“已具备防漏光” |

E/radiance 使用当前渲染线性 RGB 能量标度，不在没有物理灯光单位标定时声称单位已经是 SI。
空间距离使用米，方向基底使用明确的世界坐标约定；存盘不烘入相机曝光、tonemap 或屏幕分辨率。

### 2.3 生产者选择与混合

1. **Diffuse**：有有效静态表面 lightmap 时选 lightmap；否则选覆盖位置的照明 probe；否则选全局环境。
   lightmap 和 probe 估计相同的漫反射入射光，不能两份相加。R7 在指定覆盖内替换 baked probe/对应
   diffuse 来源；若要混合，定义 `E = w * E_realtime + (1-w) * E_baked`，不是额外 `+=`。
   这里不预授权残差算法；必须有独立定义并证明未重复计入，才允许实现。
2. **Specular**：盒形局部反射覆盖时替代全局 prefilter；体积边缘只作同域归一化过渡，
   总权重包含全局剩余项且和为 1。重叠规则和最多两个局部probe的归一混合见D02及§6.2。
   2026-10-23 用户批准：已烘焙体积内的全局天空镜面及其剩余项受方向性几何可见度约束；
   局部反射 cube 不重复乘天空遮挡。数据、GGX 卷积与 DIRV v3 见 [R3b §1.8](batch-r3b-irradiance-probes-spec.md#18-方向性天空镜面遮挡2026-10-23-用户批准)。
3. **AO**：只衰减 indirect，不压暗 CSM direct 或 emissive。材质 AO 与屏幕 AO 有重叠尺度时，
   采用 `min` 而非直接连乘（第二AO producer实际加入时实现）；独立 specular occlusion 由 roughness/方向信息推导，不默认
   把 diffuse AO 等量乘到所有镜面。以上为第二producer加入时的目标；R3a的global基准仍保持现有
   同标量AO行为（D15）。[Filament 的 occlusion 分层][S2]是参考，不是已批准的新公式。
4. **常数 ambient**：为保留当前无环境行为，可作为显式最低级 fallback；有 E 来源时仍不相加。
   显式关闭 indirect 时返回零光能，不能由 ambient 偷偷补亮。按D03保留该显式fallback。
5. **Direct 的归属**：lightmap/probe diffuse 不保存已经由运行时 analytic light/CSM 计算的同一份直接照明；
   可以保存光照经其他表面反射后的能量。capture 可记录被观察表面的出射光作为入射反射来源，
   但 consumer 不再次对 capture 内容乘该表面的 albedo。HDRI 太阳与 analytic sun 也必须声明能量归属，
   不能以两个“环境类型”规避重复计光问题。

有体积但插值邻居全部被判无效时，返回“区域内没有有效估计”的可诊断结果，
先按保守黑色显示，不直接穿墙退回明亮天空；体积外才正常回退全局环境。此取舍已按D04裁定。

### 2.4 Forward、Deferred 与 R5 的边界

将语义和共享 shader 采样定义放在 rendering 的 lighting 职责下，Scene 只保存纯数据与资产引用；
不把合同命名为 Forward 专属 uniform，也不将 GI 强制固定成屏幕 texture。
当前消费者是 Forward 的 `scene_shading.glsli` / `scene.frag.hlsl`，未来 Deferred 可从 G-buffer
重建同样的查询量后消费同一 E/radiance/AO 语义；本批不新增 Deferred、通用 GI registry 或空接口。

R5 Clustered Forward 管**直接局部光源选取**，不会替代本合同，也不是 R3a/R3b 采样的前置。
probe/lightmap 选择不能由“当前簇有无灯”推导。之后若确有共同的空间加速需求，再决定是否共享
体积索引；不预先将 probe 混入 light list，亦不另开 baked/realtime PipelineProvider。

### 2.5 所有权、发布与失败

- Scene 组件持有覆盖、capture/grid 布局、静态接收信息、稳定资产引用；不持有 native GPU 对象。
  提取结果随当前 frame/view 冻结，两个 view/Play 世界不能互相复用错误的选择状态。
- bake/cook 属于工具和 render-assets；`.ductenv` 的现有 global 内容保持可读，局部 probe 不强塞成
  带虚构 BRDF LUT 的旧环境文件。局部反射资产有自身类型/版本及capture依赖，复用现有cube/mip加载能力；不加兼容别名或迁移。D08决定存储归属。
- reflection capture冻结已发布的diffuse与global specular输入，不读取局部reflection结果及编辑器图标/UI；
  不在六面之间切换输入，不递归采样本次尚未发布的结果。先用现有global基准，R3b/lightmap发布后
  重capture；依赖改变需要重bake。沿真实完整PBR capture，能量归属见D10，不另开受限着色公式。
- CPU baker 读取主线程冻结的几何/材质/灯光输入；GPU capture 走现有 renderer、FrameGraph 与
  readback/retirement owner。GPU 驻留仍由 RenderResidency / GPU Runtime 管理，不新增私有缓存。
- bake按D12后台渐进；每个采样阶段只发布完整预览快照，最终产物通过现有资产事务发布。
  失败/取消不覆盖最后完整结果，过期任务不发布；失效、自动排队、GPU退休与UI状态见§6.3。
  预览不是每阶段落盘，自动重烘焙也不自动保存Scene作者文件。
- 体积未覆盖、没有 lightmap、用户选择关闭是正常状态；被选资产缺失/损坏、基底版本不支持、
  不可用的必需 RHI capability 走当前错误合同并保留上下文，不静默改成全局天空。
- R3只实现D12所需的离线渐进任务；不预置R7的逐帧probe更新、temporal history、自动重试或光追抽象。

## 3. 方案对比与成本依据

### 3.1 数值口径

**没有 R3 实现，所以没有 Duct 的 R3 实测 GPU 毫秒或 bake 秒数。**
下文“实测”仅指已有本地 R2 数值或来源明确标出的厂商测量；“估算”均不能当验收证明。
格式容量由所列参数计算，标为“估算（公式）”；没有可移植性能来源的目标数字直标
“无来源估计”，不借外部引擎或另一块 GPU 的数字替 RTX 5060 Ti 背书。

### 3.2 能力、编辑预览与依赖

| 方案 | 解决什么 / 漏光与限制 | 编辑器怎样预览 | 动态物体 / R4、光追依赖 |
|---|---|---|---|
| 局部反射 probe | 捕获静态环境的镜面 radiance；盒形投影改善视差，不挡墙。用房间体积、重叠权重及局部遮蔽约束泄漏；镜面平面反射/动态物体反射不保证。[S1] | 改位置/范围后重新捕获，再原位看材质；范围调整与已烘焙内容可即时预览，重新捕获及预滤波不能承诺同帧完成 | 移动物体能接收静态反射，但不会自动出现在旧 cube 中。raster capture + CPU 预滤波可不依赖 R4/硬件 RT |
| 照明 probe 网格：SH 或方向纹理 | 空间插值提供低频 diffuse；SH 本身不带遮挡。墙两侧插值会漏，需 probe 有效性、方向距离、位置偏移/分区；盲目加密不能证明穿墙已解决。[S3][S4] | 已 bake 数据随对象移动即时采样；灯/遮挡物改变后重烘焙，按D12先低采样预览、后台逐步细化，不能承诺同帧收敛 | 动态 receiver 有效；动态 caster/新光照不能更新旧 bake。CPU 路径追踪可不依赖 R4 或硬件 RT；基于栅格的一次 capture 只代表有限反弹，不冒称完整 GI |
| SSAO | 屏幕近场遮蔽，补接触；不供能、不表达屏幕外墙体或真正室内反弹。会有屏边缺失/薄片 halo，需范围、厚度与滤波控制 | 每帧实时开关、AO-only 与材质对照；不需要 bake | 对当前深度中可见的动态物体有效。pixel shader 可实现，不必硬绑 R4；仍需要深度可读和正确的组合位置 |
| GTAO / XeGTAO 类 | 更有依据的近场遮蔽积分，但仍受屏幕深度 height-field 限制；不是消除天空穿墙的完整替代。[S5] | 空间滤波可先不依赖 TAA；无 TAA 时不能声称已获得 temporal 积累质量 | 引用实现走 compute，故需 R4；可重写 pixel 路线但增加维护成本。需要深度/可选法线及中间资源，无硬件 RT 前置 |
| 方向性 lightmap | 静态接收面局部可见性和低频方向光照，最适合稳定建筑；chart padding/dilation、有效 texel 与正确 bake 几何防缝/漏光。AHD 只是一种近似方向基底，多方向信号会损失。[S6][S7] | 已 bake 纹理即时预览和法线贴图响应；改几何/光必须重烘焙。选择质量、开始/取消/错误与失效反馈需 UI 先审 | 不跟随移动/变形 receiver；这些对象转用 probe。CPU baker 可不依赖 R4；GPU baker 不能只靠 Dispatch，还需要软件求交或另立 RT 基础；UV 展开是新依赖候选 [S8] |
| DDGI 类实时 probe | 更新 diffuse irradiance 及方向距离，响应光/几何变化；仍有低分辨率/时域收敛/薄墙泄漏，relocation、classification 和可见性权重只是缓解。[S4][S9] | 运行中渐进更新，需呈现收敛/无效区域；不是开关后立即无噪声 | 动态 receiver/caster 可参与。RTXGI 具体实现需要 DXR/Vulkan RT 与 compute；“DDGI 类”也可用软件追踪，但该求交/加速结构能力不是 R4 赠送的 [S9] |

**AO 对 Forward 的额外接线不能漏算**：当前 AO 已在 geometry shader 内消费，若屏幕 AO 到 scene_color
之后才得到，不能简单把最终颜色乘暗，那会一起压暗 direct/emissive。候选是先有深度/法线再算 AO，
或保留可独立合成的 indirect 通道；两者都改变 pass/带宽，需单独设计和计时。
本规格不以“R4 完成”掩盖这项几何/组合前置，也不自动给 R5 增设 depth prepass。

### 3.3 Bake 时间：可复算的工作量，而非虚构实测

这些示例参数用于比较规模，**未裁定为质量档或默认值**。总时间还包括提取、BVH 构建、
材质读取、滤波、编码和 IO，不能只报下面的计算部分当端到端时间。

| 方案 | 时间与依据 |
|---|---|
| 反射 probe | **估算（工作量）**：P个probe至少capture `6P`次；沿当前预滤波方式，256²的mip0直接缩放，其余完整mips每texel 64次sample，约`8.39M × P`次查样。`T ≈ 6P·t_capture + 8.39M·P/Q_filter + T_IO`。仅示例假设`Q_filter=1M samples/s`时为 **8.39 s/probe（无来源估计，只计滤波）**；本机吞吐未测，不能承诺UI等待时间。当前CPU入口见 `tools/generate_ductenv_from_hdr.py:277–389` |
| 照明 probe | **估算（公式）**：1024 probes × 4096 paths = 4.194M paths。若完整路径吞吐为 `1M paths/s`，追踪约 **4.19 s（无来源估计）**；该吞吐是假设，不是本机测量。反弹次数/NEE 必须计入一次完整 path 的成本；多反弹采样依据 [S10]，不能拿单射线吞吐代替 |
| SSAO / GTAO | **估算（算法行为）**：无需离线 bake，离线时间为 0；shader 编译不是照明烘焙。运行滤波仍有开销 [S5] |
| 方向性 lightmap | **估算（公式）**：一个4096² atlas、有效覆盖率50%、256 paths/有效 texel，为2.147B paths；同一假设吞吐下追踪约 **2147 s ≈35.8 min（无来源估计）**。不含 UV、denoise、边界扩张和编码，亦不承诺256 samples足够收敛；参考 [S10] 的采样与方差约束 |
| DDGI | **估算（算法行为）**：没有必须的离线 bake；有首次/变更后收敛时间。1024 probes ×256 rays=262144 rays/一次全更新；只更新子集就延长覆盖/收敛时间。真实毫秒与帧数待 R7 测量，不以“零 bake”写成零成本 [S4][S9] |

### 3.4 运行 GPU 成本：三分辨率比较

单位 ms/帧；均包含采样/组合，更新型另列更新。下表全部是**无来源估计的规划区间**，
不是引用论文的性能结论，也不是已批准门禁；依据是像素数、采样数量、是否另增 pass 的工作量模型。
1080p/1440p/4K 分别指1920×1080、2560×1440、3840×2160。

| 方案与示例工作量 | 1080p 估计 | 1440p 估计 | 4K 估计 | 估算模型 / 可查实现 |
|---|---:|---:|---:|---|
| 局部反射，最多混合两个256² local probe及global剩余项 | 0.05–0.20 | 0.10–0.35 | 0.20–0.80 | 相比原global单采样，最多增加两次cube采样及体积/盒相交；此区间无实测依据，须测最坏重叠，不含后台recapture，[S1] |
| SH9 grid，每点邻近8 probes，另有可见性 | 0.10–0.30 | 0.15–0.50 | 0.30–1.00 | 系数带宽+方向基底+插值/可见性；[S3][S4]只支持算法，不支持这些毫秒 |
| 八面体 irradiance+distance grid，每点邻近8 probes | 0.15–0.40 | 0.25–0.70 | 0.50–1.40 | 每邻居方向纹理/距离/metadata读取；[S4][S9] |
| SSAO，半分辨率+边缘感知上采样 | 0.20–0.60 | 0.35–1.00 | 0.70–2.00 | 深度查样/滤波；若新增几何 pass，还需另计；不是带宽已实测值 |
| GTAO，全分辨率空间滤波 | 0.30–0.80 | 0.50–1.30 | 1.00–2.50 | depth mip/main/denoise；可选法线和组合前置另计 [S5] |
| 方向性 lightmap，约3份方向数据采样 | 0.05–0.15 | 0.10–0.30 | 0.20–0.60 | atlas读取与方向重建；替代该表面的probe diffuse，不把两者都算满 [S6][S7] |
| DDGI，1024×256 rays全更新+屏幕gather | 0.8–3.0 | 1.0–3.5 | 1.5–5.0 | 更新成本主要随probe/rays，gather随像素；AS维护、几何和材质复杂度可令它超区间。不是 R7 预算承诺 [S4][S9] |

可校验的**外部实测**只有来源明确的数据，例如 XeGTAO README 的 full-resolution High：
RTX2060 在1080p约0.56 ms，RTX3070 在4K约1.4 ms；bent-normal 扩展约增加25%。
它们不是同一 GPU 的缩放曲线，更不是本机 RTX5060Ti 的预测；1440p没有可直接引用的本机数据。[S5]

### 3.5 存储、显存与 Git

容量均为**估算（格式/数量公式）**，不含容器索引、对齐、压缩器 metadata 和驱动分配。
常驻与离线产物分开；所有数量/格式是比较条件，不是已决定的资源上限。

| 方案 | 容量模型与示例 | Git 建议 |
|---|---|---|
| 反射 probe | 256²、6面、完整mips、RGBA16F约4.00 MiB/probe；8个约32 MiB。BC6H按4×4/16B公式约0.5002 MiB/probe，8个约4.00 MiB [S11]；capture暂存另算 | 布局/引用/配方可入Git；可重建大cube不进普通Git，已验收且许可允许的小fixture另定；共享产物走工件存储或批准后的LFS |
| SH9 probe | RGB16F紧凑系数 `9×3×2=54 B/probe`，1024个约0.0527 MiB；GPU padding、位置/有效性与方向可见性另算 | 同上，不能只报SH系数便声称整个防漏光体积这么小 |
| 八面体 probe | irradiance 6²内区+边框为8² RGBA16F，distance 14²内区+边框为16² RG16F；另估16B metadata，共1552B/probe，1024个约1.516 MiB [S4]；R3首次加载/发布暂存另算 | 小型合成fixture可审后入Git；Sponza bake按R-U1a仅本地，不入库 |
| SSAO / GTAO | 无烘焙磁盘图。示例工作集取view-depth mip链约8/3 B/全分辨率像素+raw AO/edge/final约3B，即约11.2/19.9/44.8 MiB（1080p/1440p/4K，估算）；法线、历史、对齐另算 [S5] | shader/参数入Git；运行瞬态纹理不入Git |
| 方向性 lightmap | 若以3份RGBA16F方向数据、4096²完整mips作上界例，为约512 MiB/atlas；若候选编码为2份BC6H+1份BC7，约64 MiB/atlas（估算，不代表编码误差已通过）[S7][S11] | 元数据/依赖与小fixture可入Git；Sponza图像/烘焙产物不入库。大产物不要随每次bake写普通Git历史 |
| DDGI | 复用上例静态probe数据约1.516 MiB；1024×256 rays按8B/ray再约2 MiB scratch；AS、几何/material RT数据、历史/variability另算，不能把3.516 MiB当完整显存 [S4] | 参数与shader入Git；每帧probe状态、ray scratch不入Git；是否保存warm-start是R7决定 |

R3a 阶段的内置 `kiara_1_dawn.ductenv` 为 RGBA16F，71352340B（约68.05 MiB），T1 前未重烘焙。
T1 片 3 已按 T-D06 重新生成：DENV2 env/prefilter BC6H、irradiance RGBA16F，8962432B；
仅最终 kiara 与 meta 以普通 Git 替换，源 HDR 和局部 bake 仍保持本地。

### 3.6 总预算核算与已裁定分配

上级§5是预算，不是已测耗时：整帧10/14/33 ms，基础预留.6/.8/1.1 ms，
R2已分配2/3/6 ms。扣完R2后的可分配空间为 **7.4/10.2/25.9 ms（预算算术）**。
不能因最新实测阴影更便宜就擅自回收预算，亦不能把逐pass P99相加当整帧P99。

| 项目 | 1080p | 1440p | 4K | 性质 |
|---|---:|---:|---:|---|
| R2后剩余 | 7.4 | 10.2 | 25.9 | 已有预算相减，非性能实测 |
| R3总新增上限 | 1.0 | 1.5 | 3.0 | **已裁定的规划上限，仍是估算**，覆盖反射选择+diffuse选择/采样+组合；不含AO/DDGI更新 |
| 留给R4/R5/R6/R7、编辑器合成及波动 | 6.4 | 8.7 | 22.9 | 采用D11后预算余量，不是空闲GPU时间实测 |

本机近期**已有实测**（2026-10-19，固定路线、双后端，每次120预热/600测量）：
开阴影整帧的跨后端最高均值约.290/.394/.735 ms，P99最高约.334/.567/.957 ms。
出处：[Sponza 基线“阴影可见集驻留配对复测”](../reference/rendering/sponza-gpu-baseline.md#阴影可见集驻留配对复测2026-10-19)。
它不含编辑器合成/Present/CPU等待，也没有probe/lightmap/AO，不用它声称R3预算已达标。

## 4. R7 可以直接复用什么

### 4.1 已裁定的布局与表示

按D05，**R3b采用轴对齐规则grid + 八面体irradiance/方向距离矩**，
而不是只存SH9；代价是§3.5所列的容量/采样增加。R3允许“等效方向基底”；本轮不编辑上级计划。
SH9+独立距离图也可成立，但其irradiance表示要由R7继续维护，不能称为RTXGI存储直接兼容。

本批明确：

- 体积保存米制原点、轴向/步长、三轴数量、稳定Scene/Asset身份。初版只准轴对齐；
  grid坐标不锚定相机，不将未来scrolling runtime offset存成当前作者数据。
- 线性索引 `x + Nx*(y + Ny*z)`、世界方向的八面体映射、边框复制/过滤规则、probe偏移与有效状态，
  由baker/consumer共用定义。当前RHI未完整开放texture-array视图，先用2D atlas，勿偷偷扩成R4之外的array前置。
- irradiance保存线性E，不烘入接收材质；distance可保存 `d/Dmax` 与 `(d/Dmax)^2`，metadata明确Dmax米制，
  解码为米/平方米后计算方差，避免直接以FP16存大距离平方溢出。方向表示已定；内区尺寸/数值精度
  由小fixture验证薄墙、长射线与过滤误差后定稿，不更改表示。
- 采样邻近8个probe，采用三线性、法线方向和距离可见性权重并归一化；probe在几何内的判定与
  位置修正必须同baker语义，不能靠高brightness或全局AO补洞。有效黑色保留；无有效邻居按D04处理。
- R3 bake完成后加载只读；R7用同一逻辑布局/atlas/采样函数更新E和距离矩。
  这是**本引擎算法复用**，不是承诺与RTXGI SDK的字节格式、gamma编码或资源接口直接兼容。

### 4.2 现在定与以后定

| 现在定，避免R3资产到R7整体推翻 | 推到R7，不提前实现 |
|---|---|
| E/π与radiance语义、世界坐标/单位、grid索引、方向参数化、距离矩单位/编码、有效状态和空洞策略 | rays/probe、更新子集、调度频率、temporal hysteresis、收敛判断 |
| baked/realtime替换范围、静态lightmap与动态receiver归属、显式关闭/缺失行为 | scrolling/无限体积、probe relocation更新算法、多体积分层 |
| 资产身份/版本/依赖、实例与atlas绑定、正式residency/发布/取消责任 | hardware RT还是软件求交、AS更新/压缩、RT shader/material支持集合 |

R4只补storage/compute/barrier，不解决ray traversal、BLAS/TLAS、RT pipeline或软件BVH。
R7若选RTXGI路线，还必须另列双后端RT前置；不能在本规格虚构“R4完成即可接DDGI”。

## 5. 已裁定的子批范围与顺序

### 5.1 子批交付

| 子批 | 范围 / 当前真实消费者 | 前置与退出标准 |
|---|---|---|
| **R3a** | 现有global IBL接共享indirect语义；局部反射体积、真实raster capture、CPU渐进预滤波、整快照发布、静态binding的逐像素选择/盒形校正；出图与编辑器共享调试视图。Forward消费，不新开provider，不改变diffuse来源 | §6可执行切片；UI/资源准入阻塞见§7.2。无Embree、无R4前置；global基准保持，镜面空间变化可见；不把仍漏天空的diffuse说成GI完成 |
| **R3b** | 轴对齐照明probe volume，octahedral E/方向距离矩、2D atlas、离线光传输baker及渐进预览；动态receiver接diffuse查询；复用R3a任务/发布责任 | T1后；求交依赖须另批（D06仅批准评估），不能以无bounce六面capture冒充多反弹。墙两侧/门洞/有效黑色/失效重排队与取消通过 |
| **R3c** | 唯一lightmap UV/atlas/实例绑定、AHD候选误差对照与方向编码；共用baker；静态lightmap优先，其余probe；沿用渐进全快照 | T1后；xatlas f700c779 只纳入导入/cook设计，正式依赖另批；保留UV0/UV1，真实mesh格式/重导入合同定稿；padding、法线响应、静动分工、增量失效验证 |

D13已批准的R3a范围：两个入口均提供**关闭indirect、indirect-only、AO-only**；producer诊断随真实
producer加入，显示实际来源/覆盖/权重，不出现尚未实现的producer。按view生效，不保存进Scene照明数据；
关闭indirect不关闭天空绘制，调试图必须注明/隔离天空，避免重复本次全图统计误判。
诊断菜单按B01实施；局部反射/bake UI的布局、文案和交互另审；出图与编辑器共用着色公式。

### 5.2 T1与R4顺序

**D01已批准：完整R3a → T1 → R3b → R3c。** 条件：R3a局部probe可先用本地RGBA16F，
不重烘焙现有全局环境，不把大产物放普通Git；T1后重新cook局部产物一次，不新增兼容/迁移层。当前缺口收口片 6 采用 GPU Quality 编码与 DRFL2；预览仍为 FP16。
代价：未压缩容量/IO与一次重cook（8个256² cube的约32MiB只是§3容量例，不是已裁定的槽数）。
原顺序先付BC格式/编码器成本能减少重cook，但会延后可见反射闭环；只先做语义则不能验收完整R3a。
这是本次用户对D01的明确裁定，执行时优先于上级计划旧顺序；按本轮边界**不修改其他规格**。

**D14已批准条件顺序**：R4不作为R3b前置；R3b后，只有R3c已经确定使用compute滤波/扩张等
真实消费者时才插入R4，否则保持R3c后。不得为调序编造consumer。提前的代价是双后端基础建设延后
lightmap画面；R4不提供求交/AS/RT pipeline，不能承诺光传输自动提速。GTAO仍在R4后另批，未并入R3。

## 6. R3a可执行计划（第1–4片已实施；第5片执行合同见§6.10）

### 6.1 入口、管理职责与接线位置

下表的“新增”为计划工作，不是已存在API。实现不依赖查看本次对话或运行忽略目录里的脚本。

| 边界 / 真实入口 | 已有源码与责任 | R3a要做什么 |
|---|---|---|
| 编辑与任务owner | `editor-app/app/product/editor_domain_session.cpp:142–193,454–523`的DomainSession拥有服务并在BeginFrame Poll资产、EndFrame结束交互；`interaction/editor_scene_edit_coordinator.cpp:787–790`的DocumentGeneration只标识切文档 | 在产品层新增`editor_lighting_bake.h/.cpp`，由DomainSession::Impl持有；BeginFrame处理依赖/完成消息，EndFrame在作者交互结束后排队；关闭项目/Shutdown先取消并回收bake，再关闭资产/释放render服务。不能让Scene组件、surface或Forward拥有后台任务 |
| 场景编辑版本 | `engine/ui/editor_framework/editor_command_stack.h:43–58`有Execute/Undo/Redo/合并手势；`editor-app/app/workbench/document/editor_scene_document.cpp:142–165`已有SourceRevision（序列化内容摘要） | 在实际CommandStack变更边界补编辑序号，覆盖合并拖动、取消回滚及失败后可能残留的变更；bake捕获/最终校验复用SourceRevision，不每帧序列化或另造路径hash。选择、相机移动不触发烘焙 |
| 输入冻结 | `engine/scene/scene_world.h:49–52`有CaptureSubtree/CloneTo；`engine/rendering/render_runtime/render_runtime_instance.h:73–83`有AttachWorld/Extract/BuildFrameGraph | owner线程克隆作者world并冻结实际CPU输入/GPU绑定；六面都读取这一版几何/材质/灯/环境及已发布diffuse/global specular。普通资源lease只保证生命周期，不能冒充版本快照；复制必需不可变CPU数据，GPU绑定由现有owner保留至退休。clone/冻结失败不启动任务 |
| 编辑器渲染 | `editor-app/app/render/editor_render_path.cpp:1220–1224`注入preview环境；`engine/rendering/render_runtime/render_view_request.h:46–62`已有每view输入 | 新增每view indirect/debug选择及capture策略，正常viewport/Play/分屏互相隔离。Bake的6个90°视图采用独立正式OutputId；不改pane/工作区，不借Profiler页面做bake |
| 线性HDR capture | `forward_render_pipeline.cpp:563,1002–1009,1072–1077,1234–1237`构图/tonemap及发布SceneColor；`render_runtime_instance.h:92–93`公开SceneColor binding | 沿同一个Forward注册capture/readback图节点，从**tonemap前HDR**复制六面，排除编辑器overlay和局部reflection；未有现成六面capture服务，须在rendering职责中补齐，不能调用test helper充当产品能力 |
| GPU生命周期 | `engine/rendering/gpu_runtime/gpu_runtime.h:567–575`的readback ticket/lease/retirement；现有RenderResidency负责驻留 | GPU线程录制/提交/上传，后台只做CPU预滤波；完成token后读回。取消仍等待已提交工作退休再归还ticket/texture，不销毁在飞资源，不增加私有GPU缓存 |
| CPU滤波 | `tools/generate_ductenv_from_hdr.py:277–389`现有算法输入是HDR全景，**不是现成cube预滤波API**；`engine/rendering/render_assets/CMakeLists.txt:1–19`已有duct_render_assets | 在`engine/rendering/render_assets/`补共用的方向/GGX/cube渐进预滤波，工具与产品bake消费同一语义；C++产品不启动Python脚本，不反向依赖tools，不引入Embree或compute |
| 资产发布 | `tools/asset_database/project_asset_write_session.h`的WriteSession::Begin/Commit；`editor-app/app/product/editor_project_assets.cpp:467–478,897,991–1017`负责job/Poll/目录快照 | 新reflection资产类型/版本（capture位置、米制盒、优先级、边缘宽度、cube/mips、源依赖）；稳定SceneEntityId/AssetId。最终包原子提交/目录发布与GPU预览发布分开，不把目录revision误当场景revision |
| 已有UI菜单 | `editor-app/app/product/composition/editor_command_menus.cpp:229–230`只有Bake/Clear Baked条目，不能证明handler已实现 | §7.2的UI方案获批后，经现有CommandRouter注册真实handler、状态投影与取消。本文只定义状态语义，不预定新按钮位置/样式/图标 |

### 6.2 按依赖执行的切片

#### 第3–4片实施合同（2026-10-19，起点59b347ea）

- 基础为第1–2片的 `QueryIndirectLighting`、`IndirectLightingView` 及已有诊断 shader；
  无已烘焙局部探针时继续使用原 global-only shader/layout，不提高原路径的设备准入要求。
- 新资源 `duct.resource.ReflectionProbeResource`，文件扩展名 `.ductreflection`，二进制
  little-endian、magic `DRFL`、格式版本2，不与 `.ductenv` 共用文件格式。blob 显式记录格式；
  渐进预览线性 RGBA16F，最终发布 GPURealTimeBC6H Quality 编码为 BC6H UF16。旧版明确要求重新生成。
  cube 面序 `+X,-X,+Y,-Y,+Z,-Z`，face-major完整mip链（一直到1×1），roughness线性映射
  到 `[0,mipCount-1]`。元数据保存原capture的世界位置、世界盒min/max（米）、priority、
  边缘过渡宽度，以及原探针 `SceneEntityId`；资产本身的稳定身份由现有 `AssetId`/目录登记持有，
  不由路径、内容hash或GPU handle生成。源依赖字段为源Scene的 `AssetId`、既有
  `SourceRevision` 字符串及依赖资产 `AssetId` 列表；本片保持空，第5片冻结输入后填写。
- 纯数据 `ReflectionProbe`：`captureOffset={0,0,0}`（米制世界轴偏移）、`priority=0`、
  `blendDistance=0.5`米、`reflection`为空资产引用。中心为实体世界位置，世界盒各轴边长取
  LocalToWorld 对应列长度；默认组件不定义独立盒字段，Create 默认 Transform Scale=(10,10,10)。
  capture=中心+offset；盒有限正长、capture在盒内、blend非负。无效编辑状态跳过该探针，坏资产仍传播错误。
  reflection 保持普通属性，序列化/引用扫描/clone保留；Inspector projector 排除资产行，仅 Bake Lighting 命令关联。
- 每view按B02截取8槽；槽内元数据按D02的priority、小体积、稳定Scene身份排序，像素只取
  最高priority覆盖集的前2个。每个局部原始权重为到最近盒面的距离除过渡宽度并clamp，
  局部总覆盖为两者最大权重，按两者原始权重比例分配该覆盖，global取得剩余权重；
  这样单盒内部完全替换，边缘平滑回global，重叠不增能，总权重恒为1。
  capture元数据记录烘焙时输入；当前覆盖/选择以Scene组件的冻结值为准。

1. **预检与阻塞切分。** 复核§7决定、当前global-only图与双后端基线，列出实际资源槽限额，完成B02
   的首版资源profile和B01的UI方案展示。未获UI批准前可以先完成纯数据、采样及出图闭环；不能宣布R3a完成。
   Embree审批不阻塞R3a。实现前先核对模块依赖，不能让engine依赖tools/editor-app。
2. **公共语义接现有global。** 共享GLSL/HLSL间接查询，返回E/specular radiance/coverage/来源；normal
   模式保持原公式和AO行为。调试选择通过ViewRequest进入真实shader，direct/emissive分离；AO-only直接
   显示实际AO（该Sponza为1），不把结果除亮度推算。没有局部producer时global-only对照不变。
3. **Scene/资产与提取。** 新增局部反射纯数据组件及注册/序列化/既有自动Inspector属性投影，在scene
   renderer提取不可变capture位置/世界AABB/priority/blend宽度/资产状态。默认priority=0；每view先按B02
   的priority→capture离相机距离→稳定身份截取K=8，再在这些槽内按priority降序、
   同级体积小者优先、再按稳定SceneEntityId定序，不能受ECS遍历顺序或runtime handle影响。
   未烘焙且未指定资产是正常NotBaked，暂不参与局部选择；指定坏资产须报错，不能伪装NotBaked。
4. **首版不用非一致动态索引。** 在现有Environment bind group内添加编译期固定的、**分别命名**的
   cube槽及metadata；CPU以draw世界bounds粗筛，像素按世界位置求覆盖，选top-2局部probe并盒形校正。
   每个sample通过静态展开的`switch`分支访问确定binding，使用`textureLod`/`SampleLevel`；不写
   `textures[pixelIndex]`、`NonUniformResourceIndex`或要求NonUniform装饰的descriptor访问。
   最高优先级覆盖集内的权重与全局剩余项归一，总权重=1；边缘过渡不额外叠一份全局光。
   **最多2个局部cube采样，不等于全场景只准2个体积**；Sponza单MeshRenderer的像素仍能落进不同盒。
   槽容量按B02已裁定K=8，超限确定性选择并报告实际候选数/上限；不新增第五个bind group。
   存在全局剩余权重时还需一次global采样，成本按最坏2次local+1次global核算，不能宣称总计只有2次。
   以后仅在公共FeatureProfile准确暴露、且双后端实际支持所需索引/limits时升级动态路径；
   `rhi_device.h:58–77`目前没有独立nonuniform sampled-image索引能力，R2 descriptor array支持不代替它。
5. **capture→预滤波→预览闭环。** 将6面完整线性HDR输入冻结，CPU先低样本处理**所有面与所需mip**，
   完成后发布第一个完整快照；随后提高有效采样数，只在整套内容完成后换代。不逐面替换、不每次编辑
   重烘焙全局环境。沿§6.3接好取消/过期/资源退休，再接最终资产事务；缺共用预滤波能力在其责任模块补齐。
6. **真实产品接线。** UI获批后连接创建/范围编辑/自动排队/取消/状态及D13调试视图；Play接收已发布
   作者数据，不因切页/Play world更换误发布旧任务。最后完成局部specular与global diffuse组合；不提前接
   R3b的E网格、R3c的UV或R7更新机制。整个闭环成功、失败、取消都从编辑器入口和自动出图分别验证。

### 6.3 D12：渐进烘焙、失效、取消与整快照发布

**责任和关键状态。** 新editor bake协调者是唯一排队/取消owner；持有文档身份与DocumentGeneration、
编辑序号、实际捕获的SourceRevision、相关资产版本、请求代次、取消标记、当前/目标采样数，
以及最后完整CPU/GPU快照。请求代次是任务身份，不代替Scene/Asset稳定身份。
现有DocumentGeneration不能检测Inspector拖动；CommandStack新增编辑序号的依据就是本次
“场景改动自动失效、旧结果不得发布”合同，不建立通用事件总线/另一个Scene摘要系统。

- **队列**：作者几何/变换/材质/灯/环境/capture覆盖变化（含Undo/Redo/拖动中实际变化）立即将结果
  标Stale，取消旧请求，并让最新输入自动排队；一个文档只保留一个活动请求和一个最新待办，
  不积累每次鼠标移动的bake。新请求等当前编辑手势结束再冻结输入，拖动期间只标过期；松手后才冻结输入/排队。
  资产热重载由ProjectAssets发布的相关依赖变化触发同样失效；只移动相机、选择对象不重排队。
- **依赖闭环**：目标身份与发布引用分开。Bake 是唯一首次关联入口；设置保存意图，最终最新档完成后
  创建目标并一次发布，等 ProjectAssets 采用且手势结束，以一步 `Bake Lighting` 写入新关联。
  已关联探针的最终最新档自动发布，引用不变；未关联探针的自动烘焙只有内存预览。
  关联及其 Undo/Redo 不计源输入序号，不触发过期/排队/取消；完整编辑序号和 Scene dirty 语义不变。
  SourceRevision 记录冻结时的源内容出处；后续以源输入编辑序号、文档代次/源身份、相关资产locator核对新鲜度，
  不把派生关联后的完整 Scene 字节误判为烘焙输入变化。
  本次 reflection 输出、预览进度、无关目录 revision 不作自身输入。已发布 diffuse 可触发反射重捕获，反向不成立。
- **细化**：固定输入下先低采样，再提高有效采样数至目标；低采样起点/增长档位/目标作为质量profile，
  由首个fixture测收敛/首次预览延迟后给出数值，不捏造本机秒数。每个阶段必须涵盖此请求全部probe、
  六面、mip和metadata；R3b/c扩展为全部受影响probe/lightmap块的完整一致快照。
  可以重算完整阶段，或用经过验证的前缀采样累计；不能把依赖N的Hammersley序列直接当作更大N的
  不变前缀。CPU服从共享jobs/机器预算，GPU捕获分帧安排，不另起满核线程池、不能抢占正常编辑渲染。
- **发布**：后台只递交不可变完整结果；owner线程核对文档/输入/依赖代次，过期则丢弃。
  新GPU资源上传完成后，在frame边界一次切换整快照；旧快照等最后引用它的GPU token退休才释放。
  新场景变更发生在上传/提交期间也必须拦截旧结果。没有完成第一次低采样前不展示半张cube。
- **失效期间**：可继续显示最后完整预览，但明确标为Stale，绝不声称与当前场景匹配；没有旧快照时
  仍是NotBaked、不参与局部选择。取消/错误/旧结果丢弃均保留最后完整快照，不写黑图或半成品。
- **取消**：用户Cancel停止当前请求及其待办，不继续下一档；已提交GPU工作按正常退休释放。
  取消本身不自动重试；之后**新的作者改动**仍会按合同自动排队，用户也可手动重新启动。
  文档关闭/切项目取消其请求，销毁owner前回收CPU任务和GPU引用；切页不取消，Play不修改作者world。
- **失败**：冻结/克隆失败、资产损坏、读回/滤波/上传/事务失败均终止本请求，保留根因和最后完整结果，
  状态Failed；不abort编辑器，不无限自动重试。新的改动/用户重试才产生新请求；本来就不可用的设备
  按现有device-loss合同处理，不能靠重试循环掩盖。
- **持久化**：阶段预览只在内存发布；最高目标采样完成且输入仍匹配后，才用现有WriteSession与
  ProjectAssets一次发布最终资产。取消或失败不改最后已提交包；不逐阶段写大文件、不自动保存Scene。
  项目读写准入不足时可保留未保存预览并报告发布失败，不能假报最终资产已Ready。

**B01 已定稿（2026-10-20 维护者完整规格与补充裁定）**：见
[Scene 反射探针编辑](../reference/editor-ui/scene-tool-panels.md#scene-反射探针编辑)。
phase 与预览有效性仍分开；Cancelled 只来自用户取消。组件 captureOffset/priority/blendDistance/reflection，
世界轴盒取 LocalToWorld 列长；reflection 不使用 Hidden，保持普通持久属性，仅由 Inspector projector 排除资产行。
正式界面不加 HTML 原型、按钮或未规定提示；状态/菜单/线框/图标按已定稿文案与规则实现。

**B11 预览球（维护者补充裁定，2026-10-20）**：编辑器的 ViewRequest 仅列出本视图请求的
SceneEntityId；SceneSource 为请求的标记保留 NotBaked / Invalid 项，其余提取与 K=8 选择合同不变。
Forward 从本帧完整探针列表解析（reflectionPreview 优先），Ready cube 走 residency 的正式
GetOrUploadReflectionProbe 路径，不受 K=8 槽位限制。不存在实体静默跳过；无数据/无效项按球标志
在同一 pass/shader 画金属占位球，已确认效果按维护者提供的光滑深灰金属参考：
三个相机相对的各向同性柔光瓣及弱边缘反光，上方柔亮斑、暗部、下方弱反光，不画条纹。
不读场景灯光/阴影/环境贴图，不新建材质资产、MatCap 贴图或控件；参数归 control-catalog 的反射探针条目。
占位球描述符复用 residency 的 inert cube，不绕过管理者。显式坏资产、上传和绑定失败仍返回 Result。
所有探针在视口只用固定世界半径 0.25 m 解析球标记：有数据时理想镜面采样自身 LOD 0，无数据时用占位材质。
写 tonemap 前 HDR 与深度，不进 object mask。球内相机、Play/Simulate、反射捕获、Wireframe、AO Only 不画球，
不回退图标；非有限捕获位置无法投影。其余三种 Lit 诊断模式照常显示。
独立命令 `Reflection Probes` / `duct.command.view.show.reflection_probes` 默认开，作用域与 Icons 相同，
无旧 id 别名；Icons 不影响探针。关闭后不可视口拾取，选中盒线仍显示。拾取仅取投影半径，无图标最小范围。
`EditorReflectionProbe` 仅保留 Hierarchy/Inspector 身份用途。
悬停显示球的 TextPrimary 细轮廓与方向光同款半透明名称 tooltip，不画范围框；
选中时显示 Accent 球轮廓和当前实体名，Body/TextPrimary 轻暗描边、不重复弹同名 tooltip，
无底板，上方居中间距 8 logical px，顶部不足移到下方，限制在本视口并单行省略。
选中外框和有效内框沿用原画法、独立于 Show 开关；球内材质不因选中/悬停变化。
Profiler 页请求 slot 0，Reflection Probes 可在该页切换，Icons 禁用原因为 `Not available in Profiler`；
球不可拾取，不显示名称、图标或盒线，Gizmo 不变。Forward 的 `Reflection probe previews` 独立 GPU pass
在 GPU Hotspots 单独成行。Release editor 在 Profiler 页测 8 个已烘焙可见球，Icons 固定关，
该 pass GPU 耗时 ≤0.5 ms，同时报告 Reflection Probes 开/关帧时间。所有最终证据使用本合同版本。
产品与拾取细则以 Scene 反射探针编辑一节为准。

### 6.4 测试、GPU门禁和人工验收

| 合同 / 错误实现应怎样失败 | 测试归属与现有接线（新增用例，不机械新增target） |
|---|---|
| global-only能量/缺失与现有公式不变；AO不压direct/emissive；有效黑色不当缺失 | `tests/unit/rendering/CMakeLists.txt:230–254,415–422,444–452`的Forward/环境单元；`tests/unit/resource/test_environment_resource.cpp`保持已有规格 |
| 一draw跨两房间、体积外回全局；优先级/同级定序、权重和=1、仅top-2；static binding两后端编译通过 | 选择数学/提取放`tests/unit/rendering/`；真实样本取`tests/integration/rendering/test_forward_transparency.cpp`现有Vulkan/D3D12 Forward target；断言颜色/覆盖，不用自己的选择函数生成expected |
| 六面方向/盒形视差、粗糙度mip、预览全快照和最后上传退休 | 合成有方向标记/墙体/金属与粗糙球fixture，真实Forward HDR capture/readback；`duct_test_gpu_runtime`覆盖取消/退休，新增请求级故障回归，不mock被测producer |
| 拖动合并、取消回滚、Undo/Redo/资产热重载触发Stale/最新排队；旧CPU完成/旧GPU上传不能发布 | CommandStack与editor-app协调者实际集成；`tests/unit/editor_app/`、`tests/unit/editor_framework/`；切文档/Play/关闭、选择/相机不失效均覆盖 |
| 低采样也必须完整；阶段失败/用户取消保留上一完整结果；最终事务失败不覆盖已发布包 | 现有`tests/unit/tools/test_project_asset_write_session.cpp`及`tests/integration/editor/`的ProjectAssets真实事务路径；不放宽已有取消/恢复断言 |
| 关闭indirect/indirect-only/AO-only与真实来源诊断，两view/Play互不污染 | 两后端同fixture对照，天空与表面分别判读；检查SPIR-V/DXIL静态资源访问，没有像素非一致descriptor索引依赖 |

**实施时命令与门禁**（执行结果另见§6.5）：

1. 日常构建仍`tools/run_with_watchdog.ps1 -- tools/with_msvc_env.ps1 cmake --build --preset
   debug-msvc-vcpkg-ninja --target <实际受影响目标>`；只用既有树，不重叠Ninja，按机器负载限制并行。
   CTest `ctest --preset debug-msvc-ninja-no-benchmark --output-on-failure`；已有测试保持通过。
2. 真实GPU用`debug-msvc-vcpkg-ninja-gpu`，Vulkan/D3D12 Forward现有目标分别
   `duct_test_forward_transparency` / `duct_test_d3d12_forward_pipeline`；最终Sponza静态三图沿
   `duct_bench_real_model_comparison_vulkan/d3d12`真实入口。GPU缺基线必须明确缺口，不自行把实际图升golden。
3. 性能沿现有`duct_bench_gpu_frame_timing --backend <vulkan|d3d12> --width <w> --height <h>
   --warmup-frames 120 --frames 600 --out <csv>`，1080p/1440p/4K成对global-only/local-specular；
   固定资源、sun/CSM、路线、shader/EXE版本与present，整帧及scene_color逐次avg/P99，不相加pass P99。
   沿现有R2 run-budgets口径增加本批配对与D11新增成本检查；R3a不能花完R3总预算又不留R3b/c余量，
   子项分配在首次实测后记录。超过上限调查/报告，不自动削探针或改filter。R3a无bake时运行不产生捕获工作。
4. 记录首个完整低采样预览/最终细化的时间、峰值CPU/VRAM、磁盘、取消延迟及编辑viewport帧时，
   分开统计bake与稳态渲染。运行shader校验、clang-format、error policy、check_test_edits（逐项解释已有
   测试修改）、diff检查；涉及architecture声明/可见target再按AGENTS跑archmap，Linux对应可移植性门禁。
5. **人工机位**：固定`interior`看背阴金属/粗糙材质与墙体泄漏；`courtyard`看室内外体积边界/盒校正，
   不将当前阴影地面冒称太阳照地；`atrium`受光墙面对照direct不受AO/indirect关闭误伤。另用双房间/门洞
   fixture及跨体积移动receiver验证优先级与过渡；所有图固定曝光/near/far/CSM并保留三种隔离图。
   UI还要人工验收拖动范围、自动低采样→细化、场景改动失效、取消、出错与重启；预览手感不能由自查代替。

### 6.5 第1–2片实施与验收记录（2026-10-19）

本轮只接当前global环境与D13，不实施局部反射或bake。完整证据在
`build/verification/r3-indirect-lighting/r3a-query/verification.md`；改动前双后端图在该目录
`before/{interior,atrium}/{vulkan,d3d12}/Sponza.png`，首轮四模式图在`views/`；该轮AO图仍为205的旧显示变换。B01裁定后的AO图及菜单截图
在`build/verification/r3-indirect-lighting/b01-b02/`，AO=1改为255。

- `shaders/common/indirect_lighting.inc`为GLSL/HLSL共享查询与合成来源，返回E、预BRDF的
  specular radiance、coverage与来源。global覆盖由可用状态决定，黑色不触发fallback；
  无环境时保留既有显式常数ambient。材质的`kD * E * albedo / π`、split-sum镜面与同标量AO
  保持；direct/CSM与emissive不乘AO。逐项源码对应见验证记录。
- `render::IndirectLightingView`经`ViewRequest`、runtime中性settings、Forward provider进入
  `FrameUniforms.environmentFlags.y`；`.x`仍为环境可用，192 B布局不变。四值为
  Normal / IndirectOff / IndirectOnly / AOOnly，未在Scene或工作区codec增加字段。
- Normal编译为静态路径；诊断使用`indirect_debug` / `shadowed_indirect_debug`片元变体，
  复用vertex/layout，GeometryPass按诊断位缓存PSO、按需创建module、保留package至销毁。
  缺失诊断package不阻断Normal，只在选择诊断时返回原始查询错误；不替换为Normal。
  由此消除normal常驻诊断分支，没有新增provider或sampler。
- 出图沿`RealModelComparison.RendersForwardPng/Sponza`，参数
  `DUCT_REAL_MODEL_INDIRECT_VIEW=normal|indirect-off|indirect-only|ao-only`只影响该次主view；
  非法参数使该出图测试失败。编辑器沿现有ViewportText菜单接入每槽位、Editor/Play各自的内存状态。
  AO-only按B01裁定跳过曝光与ACES，直接输出线性AO，AO=1为白色；Direct/Indirect仍走tonemap。

**用户裁定的normal图像门禁**：Vulkan继续逐像素0差异；D3D12每通道最多差1/255、
受影响像素最多0.01%（1600×900为144个），超限必须调查，不能继续放宽。
每个机位记录数量、最大值、坐标，并以旧shader重拍自身0差异排除不稳定取样。
DXC内联后允许重排等价浮点运算，不加`precise`或手工固定运算顺序来凑0差异。

最终normal对照：Vulkan两机位0差异；D3D12柱廊6像素、天井4像素，最大1/255；
旧shader重拍自身均0差异。Vulkan正式三图×两机位与§1.3临时实验逐像素一致。
相关单元137项、双后端完整Forward GPU各20项及门禁通过；包括缺失诊断package时Normal
仍可渲染、请求诊断明确失败、再切回Normal不受影响。1080p最终配对统计见验证记录。
逐点坐标、源码逐项核对、ROI和逐次性能见验证记录。B01菜单与B02限额/容量决定见§7.2；
B01菜单与B02容量/超限行为已裁定；本轮只实施菜单与AO显示，不进入局部反射。

### 6.6 B01/B02后续实施与验证（2026-10-19）

已接入§7.2裁定的五选一ViewportText菜单；每槽/Editor与Play诊断状态独立且不持久化。
AO输出跳过曝光与ACES，无遮挡为255；Direct/Indirect仍走tonemap。
控件目录、Forward合同与shader包同步。B02只更新合同，没有实施局部反射。

相关单元407项、双后端Forward GPU各21项、8次固定机位出图及shader/格式/error policy/
check_test_edits/diff门禁完成；新Normal对本轮修改前两机位两后端均0像素差异。
验证记录与已有测试修改理由：`build/verification/r3-indirect-lighting/b01-b02/verification.md`。
用户操作后的1600宽编辑器四图在该目录`editor/`：展开菜单、Direct Lighting、Indirect Lighting、
Ambient Occlusion。AO白底下既有工具栏文字对比度偏低，按本轮样式约束保留；截图核对不代替用户观感验收。

B01菜单后续按用户验图意见修订：只补SHADING/LIGHTING分组和Show视口区域样式，按钮状态保持现状。
分组标题不可交互；Show继续提交Icons复选动作，两种菜单共用editor_widgets内部的视口外壳样式。
最新验证记录为`build/verification/r3-indirect-lighting/viewport-menus/verification.md`；
上方b01-b02目录保留修订前证据。
2026-10-19用户人工确认此次菜单修订通过，并明确取消补拍截图；相关532项测试和门禁通过。

### 6.7 第3–4片：局部反射数据与采样（2026-10-19）

起点`59b347ea`；资产格式和组件默认值先按§6.2写定，再实现。组件沿现有自动属性、Scene持久化、
引用扫描和clone路径；提取/每view八槽/每draw bounds粗筛进入真实Forward路径。
两后端使用静态命名cube槽、盒校正、最高priority集内top-2和global剩余权重；仅替换specular。
未指定引用为NotBaked；显式坏引用报错。没有新增来源菜单、capture、预滤波、烘焙任务或烘焙UI。

相关单元/CPU集成418项通过；两个既有Forward GPU目标原21项回归通过，最终新增10项各通过。
shader校验、静态访问、固定clang-format、error policy、check_test_edits、archmap和diff门禁通过。
无探针与NotBaked两后端均逐像素0差异；既有8份global/diagnostic字节码保持不变。
1080p两盒ABBA配对新增GPU均值为Vulkan 0.004397 ms、D3D12 0.004210 ms；本片暂计D11
预算0.005 ms，不代表完整R3或最坏全屏覆盖成本。CPU wall帧时包含等待，原始上升与计时波动一并记录。
第3–4片当时未实施事务/目录发布；第5片现状见§6.10。其OVR-009资产种类前置由用户批准的XB注册表批次解除（§6.8），
不扩枚举、不借用EnvironmentMap别名；发布链仍留给第5片。验证记录及逐项测试修改理由：
[第3–4片验证记录](../reference/rendering/r3a-local-reflections-verification.md)。

### 6.8 XB 注册表批次（起点09cece28）

第3–4片及其[精简验证记录](../reference/rendering/r3a-local-reflections-verification.md)已提交为
`09cece28`。XB只替换资产种类扩展边界和补CPU测量，不做第5片发布。

**持久身份核对。** manifest v3的`kind`由`asset_manifest_json.cpp`读写JSON字符串，数据库v3的
`kind`也为JSON字符串；没有持久化枚举数值。原9个有效身份逐字保持：`mesh`、`material`、
`albedo_texture`、`normal_texture`、`metallic_roughness_texture`、`emissive_texture`、
`builtin_texture`、`environment_map`、`occlusion_texture`。Unknown是无效哨兵，不是第10种资产。
字段顺序、版本、AssetId、ArtifactId和子资产键不迁移。

**当前全部使用点。** 下列是09cece28源码盘点；不存在的直接依赖不伪造为枚举分支。

| 归属 | 使用点与职责 |
|---|---|
| resource | `asset_manifest.h`的ManifestEntry/MountedAsset；`asset_manifest_kinds.cpp`的ParseManifestAssetKind/ManifestAssetKindName/类型匹配；`asset_manifest.cpp`的kind-slot唯一性、root mesh和材质纹理依赖；`asset_manifest_mount.cpp`的预检/挂载；`load_plan.h`的冻结请求 |
| manifest编解码 | `tools/asset_manifest_io/asset_manifest_json.cpp`读/写kind；load/mount入口沿用同一校验来源 |
| AssetDatabase | `tools/asset_database/asset_database.h/.cpp`的持久记录、解析/写出、PrepareAsset与子资产身份前缀；旧kind名称表和枚举switch在此收敛 |
| WriteSession | `tools/asset_database/project_asset_write_session.h/.cpp`不直接分支枚举，消费AssetDatabase/manifest的验证、序列化与原子事务结果 |
| ProjectAssets | `editor-app/app/product/editor_project_assets.cpp`恢复/导入事务与mesh根选择；`tools/asset_database/project_asset_catalog.*`投影数据库/manifest记录；`editor_asset_placement.cpp`按mesh/material职责放置；`editor_asset_references.cpp`按resource类型与Scene引用检查，不直接分支kind |
| importer | `tools/asset_importer/material_asset_output.h/.cpp`的ProducedAssetInfo、纹理角色、artifact格式和manifest组装；`project_asset_import.cpp`的真实导入/提交；`main.cpp`的诊断kind文本 |
| Asset Browser | `editor-app/app/product/projection/editor_asset_browser_projector.cpp`的类型、图标、预览、过滤和mesh导出资格；`editor-app/app/render/editor_asset_thumbnails.cpp`与`editor_thumbnail_preview.cpp`的mesh/material缩略图资格 |
| 测试及基准 | 下列全部直接使用文件；其余WriteSession/引用检查测试经上述实际路径覆盖 |

- `tests/benchmark/rendering/bench_gpu_frame_timing.cpp`
- `tests/benchmark/rendering/gpu_benchmark_content.h`
- `tests/integration/asset_to_frame/test_asset_to_frame_e2e.cpp`
- `tests/integration/rendering/test_gpu_real_model_e2e.cpp`
- `tests/integration/tools/test_asset_importer_cli.cpp`
- `tests/integration/tools/test_importer_manifest.cpp`
- `tests/integration/tools/test_importer_textured_material.cpp`
- `tests/integration/tools/test_manifest_e2e_load.cpp`
- `tests/unit/editor_app/test_editor_asset_browser_operations.cpp`
- `tests/unit/editor_app/test_editor_asset_browser_projector.cpp`
- `tests/unit/editor_app/test_editor_asset_thumbnails.cpp`
- `tests/unit/editor_app/test_editor_project_assets.cpp`
- `tests/unit/editor_app/test_editor_utility_pane_integration.cpp`
- `tests/unit/rendering/test_gpu_frame_timing.cpp`
- `tests/unit/resource/test_asset_manifest.cpp`
- `tests/unit/resource/test_asset_manifest_mount.cpp`
- `tests/unit/resource/test_load_plan.cpp`
- `tests/unit/resource/test_resource_load_request.cpp`
- `tests/unit/tools/test_asset_database.cpp`
- `tests/unit/tools/test_asset_manifest_json.cpp`
- `tests/unit/tools/test_import_manifest_build.cpp`
- `tests/unit/tools/test_manifest_load_and_mount.cpp`
- `tests/unit/tools/test_project_asset_catalog.cpp`
- `tests/unit/tools/test_project_asset_import.cpp`

**第二个真实消费者。** 已存在的ReflectionProbeResource需要独立资产种类
`reflection_probe`（`.ductreflection`）；第5片的事务/目录发布消费它。本批仅注册该种类，
不接publisher、capture、bake任务或UI。

**注册表形状与生命周期。** 采用`AssetKindId`强类型稳定文本身份与`AssetKindDescriptor`值，
描述符包含稳定ID、显示名、资源文件扩展名、resource typeName/typeHash及现有子资产身份前缀。
`AssetKindRegistry`拥有描述符，提供Register/Find/Parse/ResolveTypeHash；注册时拒绝重复ID及无效描述，
未知ID仍返回InvalidData，不转为Unknown。对照RenderRuntimePipelineRegistry的具名注册/查找与值所有权，
不引入ServiceLocator。resource模块注册原9种；ReflectionProbe资源注册自己的描述符。
默认组合在首次使用前完成这些注册并Freeze，随后只暴露const注册表；显式组合可持有独立注册表，
传入manifest编解码/验证/挂载。旧入口默认使用已冻结的资源种类表，不给现有调用者增加启动前提。
导入槽前缀只为现有Mesh/Material/纹理导入身份提供；ReflectionProbe不注册槽身份策略，不能借slot为第5片预造AssetId。
Asset Browser从注册描述符获取显示名/扩展名，保持已有Static Mesh/Material/Texture文本和过滤语义；
importer保留实际纹理角色与支持writer职责，不再以封闭枚举维护通用名称映射。

**ManifestDependencyUsage不扩展。** 第5片需要的是DRFL内已有的源Scene AssetId、
SourceRevision和sourceAssets（§6.2），它们记录烘焙来源/失效，不是manifest内材质→纹理的采样usage。
现有ManifestDependency要求from/to都在同一manifest，且只允许材质纹理形状；源Scene并不是本批
要加入的manifest资产种类。保留这条现有合同，不把provenance伪装成采样边，也不新增usage/注册表。

**验证口径。** 读取旧manifest/数据库不触发格式迁移；逐字节比较旧manifest及旧/新writer输出；
真实force事务允许按既有合同改变mutable latestOutputPath，不改变稳定身份、kind或schema；
跑真实AssetDatabase/WriteSession/ProjectAssets事务、Asset Browser类型/过滤、资源与编辑器资产测试。
已有测试仅迁移类型/常量访问，不放宽断言。CPU补测使用同一EXE、同一场景的none/two-boxes ABBA，
采用owner线程的OS kernel+user CPU时钟，排除Present/fence等阻塞，同时保留RHI调用内实际CPU工作；若有真实成本只定位不修。
原+0.2 ms来自旧/新版本均无探针的wall差，不由none/two-boxes配对验证；用户另批准隔离构建59b347ea作版本间CPU对照。


**实施/验证状态（2026-10-20）。** 已替换封闭枚举，原9种稳定文本及manifest字节不变；
ReflectionProbe独立种类已注册、未接发布。ManifestDependencyUsage保持冻结；相关构建、447项资源/工具/编辑器资产测试及格式/error/include/archmap check/diff门禁完成。
旧项目真实force事务通过，旧/新writer manifest逐字节一致；已有24个测试文件的修改理由逐项保留。
同EXE同进程ABBA的两盒CPU新增为D3D12 0.110677 ms、Vulkan 0.020833 ms。
另经59b347ea无探针旧CPU基线，两轮反向配对的D3D12主线程增量合计约0.095052 ms；
原+0.2 ms wall量未同幅复现，新增执行工作主要在Capture scene/Render prepare，函数级归因仍缺，本批不修。
验证记录、完整数值及口径位于`build/verification/asset-kind-registry/verification.md`，
不入Git；同目录保留原始日志/CSV/补丁。benchmark测量设施单独提交，不混入XB注册表改造。


### 6.9 无已烘焙探针路径与局部绑定缓存（2026-10-20）

第0步独立提交 `cf1cd387`。Capture在没有组件时跳过提取，NotBaked不组装渲染记录和每view槽；
Environment::Prepare没有Ready候选时不建立局部payload、不上传局部UBO。局部绑定按output、
已退休frame slot和draw mask缓存；纹理/采样器身份不变不重写13项descriptor，400 B元数据
逐字节不变不上传（priority的bit-cast值可为NaN，不能用浮点相等判断）。变化输入仍更新，
生命周期继续由现有GPU token管理。

151项相关单元、Vulkan/D3D12各31项Forward GPU测试通过，两后端无探针对保留基线均0像素差异。
同EXE none/two-boxes ABBA两轮均已记录；同时间段59b347ea→当前→当前→59b347ea无探针对照：
D3D12 2.006510→2.066406 ms（+0.059896 ms，+2.99%），Vulkan 1.855469→1.576823 ms。
D3D12当前均值在该轮旧版样本1.932292–2.080729 ms区间内；跨轮漂移明显，不能从两盒差值的
正负变化声称固定节省量，也不将原+0.095 ms当作稳定剩余成本。CPU指标为主线程实际计费工作，
不是wall帧时间或所有worker总和；完整分组数据与现有测试修改理由见
`build/verification/r3-indirect-lighting/local-reflection-performance/verification.md`。

### 6.10 第5片及其性能前置（2026-10-20）

顺序固定：XB注册表`b4e7b5ee` → benchmark测量设施`df789d24`（均已提交）→ 第0步性能修正 → 第5片。
第0步已独立提交 `cf1cd387`；第5片及后续编辑器接线已实施，维护者于2026-10-20亲测后授权分批提交。
以下按维护者补充合同更新，实施和验证状态见本节末。

- 第0步：没有已烘焙引用时Capture不组装局部列表/每view固定槽；NotBaked不进入冻结渲染列表，显式坏引用仍报错。
  Prepare跳过局部payload与UBO；按view/退休frame slot/draw mask复用绑定，同一输入跨帧不重写13项descriptor。
  纹理/采样器身份或元数据改变必须更新，不能仅按mask命中就继续读旧数据。双后端同EXE CPU-work ABBA及global-only零像素差异验证；与59b347ea工作时长记录比较。
- 第5片：CommandStack真实变更边界补编辑序号（合并拖动、取消回滚、Undo/Redo、失败残留），选择与相机不增加。
  owner克隆作者world，lease不可变的已驻留mesh/material/texture/environment版本，复用GPU驻留；失败不启动。
  rendering正式Forward六面90°、tonemap前线性HDR capture/readback；GPU runtime ticket/token负责完成与取消退休，不调用测试helper。
  render_assets共用CPU GGX渐进预滤波，低样本先完成全部probe/六面/mip，再整快照细化；不把依赖N的Hammersley误作前缀，使用共享jobs预算。
  editor-app产品协调者管理§6.3独立phase/有效性、取消/过期/失败保留完整快照、帧边界换代及GPU退休；通过WriteSession/ProjectAssets最终一次发布reflection_probe，补稳定发布身份及源依赖。
  编辑器补充批次已接DomainSession自动排队/菜单，测试和出图入口继续驱动同一真实产品服务。
  首次烘焙按2026-10-20用户裁定：烘焙目标身份与已发布reflection引用分开；目标由作者操作建立并与Scene关联，
  产物完成后由明确的作者操作关联结果，协调者发布不回写Scene。原reflection指定缺失/损坏资产仍报错；
  不把已登记但尚未产出的目标伪装成可加载反射或改写该错误合同。
- Sponza出图入口按程序放柱廊/中庭两个盒并烘焙，不保存场景；interior/atrium × Normal/Indirect Lighting × 两后端。
  1080p/1440p/4K测最坏覆盖GPU成本、记D11；另记录首个完整预览/最终细化延迟、峰值CPU/VRAM、取消延迟和viewport影响。
- B01按维护者最终A/B规格实现；真实编辑器截图与维护者手动验收独立于自动门禁。
  第5片测试和门禁沿§6.4第3–5行；已有测试修改逐项解释，验证记录仅进build/verification，不进reference。


**第5片实施和验证。** 正式 HDR capture/readback 位于 rendering；RHI API 10 提供录制期 copy
和退休后非阻塞 read，原 setup read 不变。共享 jobs 每档重算完整 GGX cube；默认 128²，
16→64→256 samples；支持 256²测量。editor-app 的 LightingBake 独立拥有 phase、预览有效性和
最后完整结果是否已保存；显式 pending、取消/失败、旧 CPU/GPU 结果拦截、整代换图和 token 退休
均走真实 Forward。临时资源路径使用进程内请求 scope，多个 owner 不共享版本身份。

发布源为独立 `.ductbake` schema 1 recipe 与 `.ductmeta` root UUID，关联 sourceScene/probeId；
最终用 `duct.reflection-bake.v2.gpu-bc6h-quality` / portable / DRFL:2，通过一次 WriteSession 写入全部 recipe、sidecar、
DRFL 和数据库，再由 ProjectAssets 采用。SourceRevision 取实际作者文档快照；sourceAssets 记录真实依赖，
recipe 记录相应发布 locator。输出自身与无关 catalog revision 不触发失效。Scene.reflection 保持不变，
首次关联结果留给明确作者命令；未发布目标不当作可加载反射。

Sponza interior/atrium × normal/indirect-only × 双后端共8图已出并自查；没有保存场景。
Debug必需验证下128²首个完整预览：Vulkan 2.078–3.381 s，D3D12 7.238–11.288 s；
最终分别12.674–13.983 s、17.548–21.881 s。完整CPU/VRAM、取消和双view帧时记录在
`build/verification/r3-indirect-lighting/reflection-bake/verification.md`。该配置首次上传有秒级卡顿，
D3D12包含GPU-based validation，不作为Release等待时间或正式Editor手感验收。

D11同EXE ABBA使用真实256²/9mip产物、两盒覆盖全部模型几何且每片元采2局部+全局，固定600帧路线，
1080p/1440p/4K两后端成对测量。整帧新增均值：Vulkan 0.030816/0.046504/0.085394 ms，
D3D12 0.003068/0.015728/0.018003 ms；后者被其他pass波动抵消，scene_color新增为
0.033771/0.047949/0.078048 ms。综合整帧和scene_color各自均值/P99，R3a稳态保守计入
**0.06/0.20/0.15 ms**，替代第3–4片简单fixture的暂记0.005 ms，不重复相加；不是100%屏幕填充保证。

第5片原型已由维护者A/B规格替代，不作为当前UI证据。DomainSession现拥有LightingBake，
按ProjectAssets Poll/采用→作者变更Observe→frame offer/capture→提交前有效性检查→
原生token FinishFrame→EndFrame接线；关闭时先退休bake再销毁服务。自动只发布已关联探针，
手动保存意图在完整产物采用后通过一次Bake Lighting命令关联新引用；该命令及Undo/Redo不改变源输入序号。
组件字段、世界盒与captureOffset、标记、Inspector、菜单和状态栏的最终合同见
`docs/reference/editor-ui/scene-tool-panels.md`。当前A/B验证记录在
`build/verification/r3-indirect-lighting/editor-reflection-probes/verification.md`。Linux GCC15.2的Editor/Vulkan构建、454项相关测试与29项shader校验已通过；正式Editor捕获补齐CaptureOutput协商和SceneWithUiComposite帧身份，六面读回/退休保留双后端Forward回归覆盖。维护者已亲测本轮编辑器交互，要求撤掉焦点、自动点击和截图测试并收尾提交；不再补跑窗口验收。实际Editor帧统计未补测；Inspector改版作为后续独立工作，当前样稿尚未实施。
前述Debug数值和D11记录属于第5片原实现，不作为A1/A2修正后的等待时间结论。
构建、单元、双后端Forward及逐项测试修改理由在各自验证目录；不提交一次性日志。

## 7. 决定、剩余阻塞与依赖评估

### 7.1 决定（2026-10-19，均来自用户本次裁定）

| ID | 状态 / 决定 | 代价与执行边界 |
|---|---|---|
| D01 顺序/T1 | **已裁定**：有条件完整R3a→T1→R3b→R3c | 局部RGBA16F仅本地；现有环境不重烘焙；T1后重cook，不迁移 |
| D02 选择粒度 | **已裁定**：draw bounds粗筛、像素求覆盖、最多2局部probe归一/盒校正；priority→小体积→稳定Scene身份 | 首版静态命名binding+静态分支显式LOD，见§6.2；不依赖非一致动态索引，之后按真实能力升级；容量与超限行为按B02 |
| D03 缺失策略 | **已裁定**：保留global/no-environment行为，常数仅显式最低fallback | 有E时不叠加；显式关闭不偷偷补亮 |
| D04 grid空洞 | **已裁定**：体积内无有效邻居为保守黑色+诊断；体积外按覆盖规则fallback | 必须暴露内容空洞，不以天空掩盖 |
| D05 probe表示 | **已裁定**：轴对齐grid、八面体E+方向距离矩、2D atlas、R7复用采样/逻辑布局 | 内区/FP16/Dmax精度通过小fixture定稿；不是RTXGI文件ABI兼容 |
| D06 baker依赖 | **已裁定，仅评估Embree**；没有批准引入、安装或新增依赖 | 许可/平台/体积核查见§7.3；Embree引入B03阻塞R3b，不阻塞R3a |
| D07 AO | **已裁定**：R3不新增SSAO/GTAO；R4后GTAO另批 | 不以AO替代GI，现有材质AO仍消费 |
| D08 资产/Git | **已裁定**：元数据/小fixture进Git，大可重建产物用另批准工件存储；无服务则本地bake | Sponza原图/产物始终不进Git；不擅自部署服务；内置压缩 kiara 与 meta 按 T1 T-D06 例外以普通 Git 替换，HDR 与局部 bake 仍仅本地 |
| D09 lightmap | **已裁定**：沿AHD方向做fixture误差对照；xatlas f700c779 已通过 B04 取证，先纳入导入/cook设计 | 方向编码对照通过才定数值格式；UV依赖B04，非R3a前置 |
| D10 能量/capture | **已裁定**：明确HDRI sun与analytic sun归属，做重复计光负测；真实Forward capture冻结已发布输入并排除自身局部反射/UI | T1 §3.6：解析光与 HDRI 最亮点夹角 65.151°、与曙光窗口加权方向夹角 48.906°；方向上无重复，解析光与 HDRI 方向不一致属艺术组合。不改 HDR、不分离太阳；T1 片 3 重 cook 只改变编码，不改变源 HDR 或卷积 |
| D11 预算 | **已裁定**：新增总上限1/1.5/3ms（1080p/1440p/4K）；第3–5片最坏重叠保守计0.06/0.20/0.15ms，见§6.10 | 不含AO/DDGI更新；后续producer仍须累计计入；最坏探针重叠测量不冒称全屏填充上界，超标先调查 |
| D12 预览/发布 | **已裁定，按用户修改**：后台低采样→逐步细化、完整快照、改动失效自动排队 | §6.3明确取消/过期/发布/资源退出；UI另审，不保留旧的“先只做显式bake”建议 |
| D13 调试视图 | **已裁定**：R3a两入口共语义；off/indirect-only/AO-only，producer随真实实现加入 | UI入口/布局B01；不能以临时shader实验代替实现 |
| D14 R4顺序 | **已裁定**：不挡R3b；确认R3c真实compute消费者才提前到R3c前 | 否则R3c后；不等于已具RT/追踪能力 |
| D15 AO组合 | **已裁定**：合同区分diffuse/specular；第二producer加入时同尺度min，镜面按roughness/方向验证 | R3a先保留global现状；现在不加无消费者的通用combiner |
| D16 lightmap UV | **已裁定**：独立lightmap UV语义，保留作者UV0/UV1；满足条件的作者UV1经验证可复用 | R3c定真实mesh版本与重导入合同，不做未批准兼容/迁移 |

### 7.2 B01/B02决定与剩余阻塞（不是重问D01–D16）

| 项 | 还需要什么 / 谁决定 | 阻塞的工作 |
|---|---|---|
| **B01 UI** | **诊断菜单已裁定**：沿ViewportText；SHADING（Lit / Wireframe）、LIGHTING（Direct Lighting / Indirect Lighting / Ambient Occlusion）。标题不可交互；按钮状态保持现状。反射体积创建/范围、渐进进度/失效/取消/错误及结果关联已于2026-10-20定稿，见§6.3与Scene反射探针编辑；正式实现/门禁进行中 | 第6片局部反射/bake UI实现；已实现的诊断菜单保持不变 |
| **B02 静态资源profile** | **已裁定**：K=8个每view候选槽；超限按优先级→离相机距离→稳定SceneEntityId确定性选前K个，诊断实际候选数和上限；作者编辑只警告、不拒绝，其他view不受影响 | 第3–4片执行此合同，设备profile仍按下表准入；验收状态见§6.7 |
| **B03 Embree引入** | 用户另批准版本、features/tasking、动态/静态部署及可接受体积；评估结果见§7.3 | R3b/共用CPU baker的库接入；不挡R3a的raster/CPU预滤波 |
| **B04 UV依赖** | 取证及离线表面小闭环已验收；xatlas 固定 f700c779，隔离夹具复用本地输出，不添加正式依赖 | 真实网格/绑定持久格式、padding、AHD 编码均待裁定；不挡预填图集双后端取证 |

D10 已按 [T1 调研 §3.6](batch-t1-texture-compression-spec.md#36-d10hdri-太阳能量与解析太阳归属) 与用户裁定收口：
**方向上无重复，解析光与 HDRI 方向不一致属艺术组合**；不改 HDR、不分离太阳。候选区域积分不代表物理太阳的独立能量占比。其余质量profile数值由fixture测量，
是正常实施工作，不代表可改已裁定混合政策、轴对齐布局或重新引入旧迁移设计。

#### B02决定：固定槽数K=8与确定性超限选择（用户已裁定，第3–4片执行）

2026-10-19，RTX5060Ti，Vulkan驱动616.56；原始查询在
`build/verification/r3-indirect-lighting/r3a-query/vulkan-limits.txt`与`d3d12-limits.txt`。
后者用本地Windows SDK的D3D12_OPTIONS查询ResourceBindingTier=3，不用显卡型号猜能力。

| 上限 / 范围 | Vulkan本机查询 | D3D12本机Tier3及API合同 |
|---|---:|---:|
| 每stage sampler，VS/FS/CS分别适用 | 1,048,576 | 2,048 |
| 每stage sampled image / SRV | 1,048,576 | 整个shader-visible CBV/SRV/UAV heap |
| 每stage uniform / CBV | 1,048,576 | 同上 |
| 每stage storage buffer/image / UAV | 各1,048,576 | 同上；硬件值不代表Duct已有compute/storage consumer |
| 每stage总resource | 4,294,967,295 | 受各类heap及root signature约束，没有套用Vulkan的同名总数 |
| 全部set的sampler / sampled image | 各1,048,576 | shader-visible sampler heap≤2048，view heap保证支持1,000,000（非实测最大值） |
| 其他约束 | maxBoundDescriptorSets=32；sampler对象分配数4000 | 当前Duct maxBindGroups=8；root signature≤64 DWORD |

D3D12 tier对应限额来源：[Microsoft Hardware Tiers](https://learn.microsoft.com/en-us/windows/win32/direct3d12/hardware-support)。
Duct自己的heap默认仅4096 view / 1024 sampler（`rhi_config.h:27–32`），不能把硬件百万容量当可分配预算。
当前带阴影Forward的FS布局为13个combined image sampler、4个UBO，VS只有Frame UBO及model push；
root signature按binding计descriptor table，shadow array的4元素仍只占SRV/Sampler两表。
当前成本`20个SRV/sampler表 + 4个CBV表 + 16 DWORD model push = 40 DWORD`，
见`shaders/shader_packages.ductshader`及`d3d12_root_signature.cpp:264–315`。

**已裁定K=8个每view候选槽**，在Environment原组追加8个命名cube绑定、metadata扩已有UBO；
FS合计21个sampler/SRV、root成本56 DWORD，留8 DWORD。最多采样2个局部probe及全局剩余项，
K不是实际sample次数，也不是全场景probe总数；不依赖非一致动态索引，不新增bind group。
不采用理论极限K=12（64 DWORD），以免下一项真实数据耗尽root空间。Tier1只有16 samplers/stage，
不满足此新增局部profile；**该前置只约束以后启用局部反射，不能阻断现有global-only和本轮调试视图**。

**已裁定超限行为**：每view独立收集候选；按优先级从高到低、离相机距离从近到远、稳定
SceneEntityId升序排序后选前K个。诊断包含实际候选数与上限8；作者编辑时只警告，不拒绝配置，
不回退整个view到global-only。其他view各自收集/选择，不受影响。局部体积内最多2个probe的
覆盖与混合仍按D02；候选容量选择与最终像素混合是两个步骤。设备不满足新增局部profile的情况
仍须明确报告，不能阻断现有global-only/诊断视图；第3–4片按此准入局部功能。

**B01已裁定菜单**：沿现有ViewportText外壳、行高、尺寸规则与透明度，SHADING组下为Lit、Wireframe，
LIGHTING组下Direct Lighting（IndirectOff）、Indirect Lighting（IndirectOnly）、Ambient Occlusion（AOOnly）；
标题使用Annotation/TextSecondary且不可交互。
按钮显示当前名称，单选互斥，按钮状态保持现状；既有线框能力规则不变。
诊断选择强制有效Lit着色，选择Lit/Wireframe清除当前世界的诊断模式；Editor/Play各槽位独立，
只保存在内存。AO跳过曝光/ACES，直接输出线性AO（1=白）；Direct/Indirect照常tonemap。
Show保留CommandMenu的Icons复选动作，使用与ViewportText共源的视口区域样式。
来源诊断项在相应生产者实现后才加入。控件目录记录上述规则。

#### R3c · 导入/cook 设计

保留作者 UV0/UV1；显式选择且通过校验时，可将作者 UV1 用于独立的 lightmap UV，否则只在导入/cook 侧使用 xatlas f700c779 展开。Runtime 不运行展开器。同 mesh 可复用展开结果，但图集分配归实例；重导入产生不同活动产物时旧分配失效。这里不决定网格或绑定的持久格式，也不引入正式依赖。

#### R3c · D3D12 Frame 像素 SRV 准入

B04 真机证明原完整组合为 64 DWORD；逐项追加图集 SRV/采样器为 66 DWORD，创建失败。D3D12 后端内部将 Frame 的连续像素 SRV 合表：现有 t2–t5（GI 三项与灯表），含图集的验收布局扩到 t6，保留每项逻辑绑定、采样器和 shader register，完整验收布局为 62 DWORD。Vulkan、公共 RHI、正式图集着色及导入产物格式不改。

使用现有 D3D12 GPU 测试路径，以 CSM、局部反射、R3b GI、R5 分簇的完整组合，读回同 mesh 两实例和独立表版本的 t2–t6；覆盖未提交取消、已提交帧的描述符保留及完成后回收。不做整场 Bake，不决定 padding、持久格式或 AHD。

技术验证已完成：`D3D12FramePixelSrv.FullForwardLayoutIsolatesInstancesAndRetiresTableVersions` 创建了 62 DWORD 根签名和 PSO，两帧逐像素读回匹配，取消立即回收，提交后的描述符到帧完成才回收。图集 t6 仍只有验收夹具使用。

#### R3c · 离线可烘焙表面小闭环（已验收）

- 从正式导入的活动网格产物读取几何和作者 UV0/UV1，原数据不改。显式选用且校验合格的作者 UV1 可用于独立 lightmap UV；生成路径复用 f700c779 的本地输出，核对逐角 remap 和拓扑。重叠或退化的作者 UV1 不得准入。
- 只在隔离夹具内生成表面样本，分别报告入图、实际采样及入图后漏采样。以已知几何核对三角形归属、重心坐标和世界位置；覆盖共边、chart 边缘、无像素中心但有正面积 texel 交叠的小三角形，以及零面积三角形。小三角形须有样本；零面积不产样本。
- 场景内以 SceneEntityId 区分图块，共用网格的两个实例反序处理也不串图。同输入重导入保留原绑定；仅在活动 ArtifactId 改变时使受影响实例的旧绑定失效，无关网格不失效。
- 只做离线证据，不加正式依赖，不定持久格式、padding 或 AHD，不做光传输、整场 Bake 或 Forward / Editor 接线。交证据停下等裁定，不提交、不推送。

**离线技术验证通过，用户已验收。** 正式导入的 DMSH v3 保留作者 UV0/UV1，
重叠和退化 UV1 被取证校验器拒绝。f700c779 折面以 4→6 个顶点保留两个源三角形的逐角映射。
按实例计 8 个三角形有图集坐标；7 个有正世界面积的三角形共生成 1,303 个样本，无漏采样。
另一个零世界面积三角形有图集坐标但正确排除；没有像素中心的小三角形按 `1/32 texel²`
的正面积交叠得到一个样本，命中解析重心和世界坐标。两实例反序生成相同记录；
同输入重导入不失效，UV1 和拓扑各触发活动 ArtifactId 改变，只有受影响的旧绑定停止产样本。
原始证据在 `build/verification/r3c-surface/`；这不是整场覆盖、图集过滤或 Bake 验收。

#### R3c · 预填图集双后端取证（已验收）

- 仅以隔离夹具把真实导入网格、场景内 `SceneEntityId` 与活动 `ArtifactId` 的实例绑定接入 Forward 取证包；图集为预填线性入射辐照度。网格相同的两个实例使用独立图块，不按绘制顺序或屏幕位置选图块。
- Vulkan / D3D12 使用同场景同机位，读取色调映射前的线性 HDR。有效静态 lightmap **替代** probe 漫反射，不叠加；动态接收体、无绑定或活动 `ArtifactId` 不匹配使用 probe。利用图集和 probe 的独立变值及原有控制画面区分替代、叠加和错误回退。
- 保留 Frame `t2–t5` 的 GI / R5 灯表、`t6/s6` 的图集取证布局；在 CSM、局部反射、R3b GI 与 R5 分簇的完整 Forward 组合实际创建 PSO 和绘制，记录 D3D12 根签名 DWORD、两端绑定、验证层及 HDR 对照。
- 交证据后停。取证代码与产物留在隔离目录；不改产品代码、不接 Editor、不加依赖，不定持久格式、padding 或 AHD，不做整场 Bake，不提交、不推送。

**双后端技术取证通过，用户已验收。** Vulkan / D3D12 各 13 组线性 RGBA16F HDR 通过；同一导入网格的两个实例按 `SceneEntityId` 与活动 `ArtifactId` 选择独立图块，交换绘制顺序后整图不变。静态有效绑定不响应 probe 变值；改变 A 图块只改变 A，黑图块仍替代 probe。动态、无绑定及重导入后的旧绑定整图与对应 probe 控制一致；失效时原图集仍绑定，给 B 单独重绑新代际后只有 B 恢复采图集。

每实例 180 个内部像素与 `0.96 E / π` 参考逐通道比较，最大绝对误差 0.000402（门 0.003）；两后端内部 RGB 逐像素一致，整幅最大差 0.000244141。完整 CSM、局部反射、R3b GI 与 R5 Point/Spot 分簇实际绘制，D3D12 根签名实测 62 DWORD；两端验证层无警告、错误或丢弃。取证留在 `build/verification/r3c-lightmap-gpu/`，不作为持久格式、padding、AHD 或产品接线的裁定。

#### R3c · 正式渲染接线（已放行）

只放行内存数据的正式 Scene → RenderRuntime → Forward 接线。实例匹配、静态接收资格、
重导入失效和 probe 回退由产品处理；测试只供数据。沿用 Frame `t2–t6` 和 D3D12 62 DWORD
方案，不改公共 RHI。两端须以正式包出同机位画面和 HDR，同屏区分实例，验证替代漫反射、
动态/无绑定/重导入回退，并与改动前的无图集场景对照。已验收的隔离夹具不重跑，不能代替产品证据。

**接线前缺口。** [MeshRenderer](../../engine/scene/components/mesh_renderer.h) 原有网格、
材质和可见性；[SceneRenderer](../../engine/rendering/scene_renderer/scene_renderer.cpp) 对该路径所有
网格都标记 `RenderItemKind::StaticMesh`，且把当前矩阵填到 previous、将 `hasPreviousTransform`
置为 false。该类别描述几何类型，不能区分两个同材质同网格实例的静态接收资格。
另一个接线缺口是 [manifest 挂载](../../engine/resource/asset_manifest_mount.cpp) 把已有 `ArtifactId`
丢在注册边界上；当前登记只保留路径/类型，已缓存的有效网格句柄还会短路查找。

**最小方案，已裁定：** 给 Scene 的网格实例一个正式移动性声明（`Movable` / `Static`，未声明为
`Movable`），本片仅内存，不注册场景序列化。光照图快照只供实例身份、烘焙输入的 mesh 代际、
接收面 UV 映射和图集数据，不提供测试自判的静态资格或有效性。沿现有 manifest 挂载保留活动
`ArtifactId`，让 mesh 解析返回与实际网格同代际的结果，不给旧缓存句柄贴新代际；冻结提取时统一检查资格与绑定，再由
Forward 在有效时替代 probe 漫反射。旧场景没有图集或资格时沿用现有路径。不定场景/资产持久
格式、padding、AHD，不接 Editor/Bake、不加依赖、不提交或推送。重导入验证保留旧图集和旧缓存，
换新网格并重绑后只有该实例恢复采图。不扩大通用缓存改造。

**正式接线技术验证通过。** 两端使用正式包与 Scene 内存输入，各 15 组
线性 RGBA16F 结果通过：同网格的两个静态实例独立取图、图集替代 probe 漫反射、动态和
无绑定回退；相同 VFS locator 重导入后保留旧缓存和图集，先到的新绑定不能误用旧网格，
加载新网格后仅重绑的 B 恢复取图。旧场景无图集的改前/改后显示读回每端三幅逐字节一致。
每实例 180 个内部像素对照 `0.96 E / π`，最大绝对误差 0.000402（门 0.003）；两端
验证层零警告/错误，D3D12 正式 shadowed lightmapped layout 实测 62 DWORD。证据位于
`build/verification/r3c-product/`。本片只支持内存里的单页线性辐照度图集和已验证作者 UV1，
未确定生成 UV 承载、持久格式、padding 或 AHD。

#### R3c · Editor 小房间真实烘焙（双后端技术验证完成）

取消独立 diff 收口和预填图预览验收。打开验收工程后，从现有 **Bake Lighting** 发起任务，
用合格 UV1 和明确声明的静态接收体，把共用光传输求解的间接辐照度写入内存图集，并走正式
Scene → RenderRuntime → Forward。预填图只用于诊断。修改一盏灯再烘，在没有直射的区域观察
间接光变化；动态物体保持探针路径。交付可启动的 Editor、场景与最短操作；本片不保存烘焙资产，
不做全场 Sponza、不加正式依赖、不做方向编码，不修改两份图标文件、不提交、不推送。

本地启动器 `build/verification/r3c-editor-room/Open Bake Room.cmd` 仅为 Debug Editor 按
SceneEntityId 提供会话内 Static 声明；不改变场景格式。Bake 用 R3b Final GI 的辐照度和距离矩
采样静态接收面的作者 UV1，不引入逐纹素独立光传输。Vulkan / D3D12 各烘焙两次，均生成
一张 128×128 RGBA16F 图集和一个静态实例绑定。后墙对照区域两次直射均为零，间接光随
方向光强度 4→16 增加；固定探针结果、撤下图集后，动态方块的对照区域逐像素不变而静态
后墙发生变化。原始视口读回与取样结果同目录；留待用户在可启动的小房间亲自操作验收。

### 7.3 D06：Embree评估，未引入

| 核对项 | 结果 / 依据 |
|---|---|
| 作用边界 | CPU ray/geometry求交候选，**不是现成GI baker**；材质/MASK纹理求值、光传输/反弹、采样/降噪与发布仍由Duct负责。不成为R3a或运行时Forward依赖。[S14] |
| 许可 | Embree 4.4.0为Apache-2.0；分发需带许可证/适用NOTICE，修改源有相应标注，第三方部分另核对。vcpkg元数据license=null不代表无许可证。[S15]、本地portfile末尾third-party提示 |
| vcpkg可用性 | 本仓`vcpkg.json`固定baseline `8cc2c328d01d27914329cfc097abace97310bf39`；其`embree` port为**4.4.0**（不是embree3/embree4），默认feature含tasking-tbb；supports条件等价为`linux ∨ osx ∨ (windows ∧ !uwp ∧ !arm)`，本任务评估Windows/Linux x64。shared安装目录目前无Embree。[S16]；`extern/vcpkg/ports/embree/{vcpkg.json,portfile.cmake,usage}` |
| 候选最小配置（待批准） | CPU-only、triangle/instance/filter-function用于MASK；不需要SYCL/教程/ISPC。评估禁用default features，比较INTERNAL与TBB的线程占用/可控性；INTERNAL也不等于无内部并行，不能据此声称不会挤占Duct jobs。选TBB须另列依赖/部署/内存；没有实测吞吐/取消能力 |
| Windows部署（待引入后验证） | 沿唯一`build/debug/vcpkg_installed`和项目x64-windows triplet，`find_package(embree CONFIG REQUIRED)`/链接`embree`；动态库与实际依赖随bake工具/编辑器发布，Debug/Release分开并带许可；不装第二份root vcpkg，不用系统全局PATH遮掩缺DLL |
| Linux部署（待引入后验证） | 同baseline、Linux对应triplet构建；动态`.so`及其实际依赖随工具分发并设置正确安装路径/RPATH，或选获批静态链接；核对目标CPU ISA/发行环境与符号依赖。不能拿Windows DLL作为Linux成本依据 |
| **可查二进制包大小** | 官方4.4.0 **CPU完整SDK压缩包**：Windows x64 `77,393,627 B = 73.808 MiB`；Linux x86_64 `75,535,331 B = 72.036 MiB`。来自官方release asset元数据，是发布物实数，不是本机构建实测，也不是Duct最小DLL/so增量。[S17] |
| **仍未知的体积** | 最小features的Release/Debug `.dll/.so/.lib`、符号文件、依赖总和及静态链接增量**未测**；不能把完整SDK压缩包大小冒称运行时大小。引入批准后分别记录文件列表/字节/峰值构建空间，才能给出Duct部署数字 |

本轮只读本地port及官方许可/release元数据，**没有下载SDK包、安装、修改vcpkg/CMake或构建Embree**。
元数据保留`build/verification/r3-indirect-lighting/followup/embree-release-metadata.json`；
未执行的功能/体积评估不填“通过”。用户批准引入前，R3b不能把Embree写为已满足前置。

## 8. 可查来源与使用范围

以下均为论文作者、厂商文档或实现作者仓库；访问于2026-10-19。链接支持算法/格式事实，
只有明确注明测量设备的数据才支持相应性能数字，不能外推成本机实测。

- [S1：Epic Reflection Captures][S1]：局部镜面、盒/球近似、混合、静态capture与隔墙泄漏。
- [S2：Filament，Occlusion][S2]：AO尺度、diffuse/specular分工及避免重叠过暗的组合参考。
- [S3：Ramamoorthi / Hanrahan，Irradiance Environment Maps][S3]：低阶球谐表示；不据其远场误差数字保证室内grid无漏光。
- [S4：RTXGI DDGIVolume Reference][S4]：规则体积、octahedral E/distance、边框、metadata与更新职责。
- [S5：Intel XeGTAO README / 实现][S5]：实测硬件/分辨率、pass、薄片/屏幕限制、compute与TAA可选关系；仓库已注明停止维护，不把它当受维护SDK承诺。
- [S6：Unity Directional Lightmapping][S6]：额外方向纹理、法线响应与存储/解码代价；不是Duct的AHD编码定义。
- [S7：Activision，Precomputed Lighting in CoD IW][S7]：原课程/讲稿入口，AHD与静态/动态预计算设计参考；PDF在本次抓取超时，未引用其中无法核对的性能/容量数字。
- [S8：xatlas 作者仓库][S8]：UV parameterization/atlas 设计选型来源；固定版本及依赖边界见 §7.2。
- [S9：RTXGI Integration Guide][S9]：RT/compute前置、应用拥有AS/shader table、irradiance查询职责；[生产扩展论文][S12]补充动态体积的工程问题。
- [S10：PBRT 4，Path Tracing][S10]：采样、光传输与方差；不为本规格示例吞吐背书。
- [S11：Khronos Data Format，BC6H/BC7][S11]：块尺寸与字节数，供容量公式使用。
- [S13：Unity APV leak troubleshooting][S13]：有效性、偏移/分区等泄漏缓解参考，不是“启用后绝不漏光”的保证。
- [S14：Embree 官方入口][S14]：CPU求交候选；不引用厂商倍率作本机吞吐。
- [S15：Embree 4.4.0许可证][S15]：Apache-2.0原文及再分发条件。
- [S16：本仓baseline的vcpkg port][S16]：固定4.4.0、平台与features，区别于随时间变化的master。
- [S17：Embree 4.4.0发布物][S17]：CPU/SYCL完整SDK；大小另由release API的asset.size核对并保存本地元数据。

摩擦/缺口：局部反射与bake UI仍待原型审批；Embree/UV依赖阻塞见§7.2，本轮不引入。

[S1]: https://dev.epicgames.com/documentation/unreal-engine/reflections-captures-in-unreal-engine?lang=en-US
[S2]: https://google.github.io/filament/main/filament.html
[S3]: https://graphics.stanford.edu/papers/envmap/
[S4]: https://github.com/NVIDIAGameWorks/RTXGI-DDGI/blob/main/docs/DDGIVolume.md
[S5]: https://github.com/GameTechDev/XeGTAO
[S6]: https://docs.unity3d.com/6000.0/Documentation/Manual/LightmappingDirectional.html
[S7]: https://advances.realtimerendering.com/s2017/
[S8]: https://github.com/jpcy/xatlas
[S9]: https://github.com/NVIDIAGameWorks/RTXGI-DDGI/blob/main/docs/Integration.md
[S10]: https://www.pbr-book.org/4ed/Light_Transport_I_Surface_Reflection/Path_Tracing
[S11]: https://registry.khronos.org/DataFormat/specs/1.3/dataformat.1.3.html
[S12]: https://arxiv.org/abs/2009.10796
[S13]: https://docs.unity3d.com/6000.0/Documentation/Manual/urp/probevolumes-troubleshoot-light-leaks.html
[S14]: https://www.embree.org/

[S15]: https://raw.githubusercontent.com/RenderKit/embree/v4.4.0/LICENSE.txt
[S16]: https://github.com/microsoft/vcpkg/blob/8cc2c328d01d27914329cfc097abace97310bf39/ports/embree/vcpkg.json
[S17]: https://github.com/RenderKit/embree/releases/tag/v4.4.0
