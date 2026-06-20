# 渲染演进路线图（Rendering Evolution Macro-Plan）

> 类型：宏观前瞻文档（`plans/`，长期存活的“地图”）。
> 立档日期：2026-06-20。
> 它回答的是“**渲染往哪走、下一步做什么、怎么不返工**”，不是某个模块的接口契约。
> 模块契约见 `architecture/`；当前真实实现见 `architecture/CODEBASE_REALITY.md`。

---

## 0. 为什么有这份文档

owner 的真实诉求不是“加哪个特性”，而是：**给渲染定一个长线方向，让现在做的事不会被以后推翻。** 同时澄清一个长期困扰：“渲染还在三角形、唯一的 3D 模型是白模”。

这份文档做三件事：

1. **纠正现状认知**（三角形/白模到底是什么）。
2. **钉死渲染的长线方向**（单管线 + 特性只增不改；三个画质年代是同一条时间线上的路标，不是三套代码）。
3. **把工作拆成可独立验证的切片**（SP-A/B/C），并把遥远目标（RT/PT/Nanite）标为 future-line，只占位、不动工。

---

## 1. 现状纠正（基于代码，不基于散文）

| 流行认知 | 代码事实 | 证据 |
|----------|----------|------|
| “还在渲染三角形” | 早已不是。存在完整 Cook-Torrance PBR 着色器：GGX 分布、Smith 几何、Fresnel-Schlick、金属-粗糙度工作流、TBN 法线贴图、自发光。 | `shaders/scene_renderer/scene.frag.glsl` |
| “渲染器只能画白模” | 渲染器侧四张贴图槽（albedo/normal/metallic-roughness/emissive）+ 全 PBR 因子已就绪并在消费。 | `engine/rendering/scene_renderer/scene_renderer.cpp:271-293`、`gpu_material_cache.cpp:111-163` |
| “材质系统没做” | `MaterialResource` 四个贴图槽 + 全因子字段齐全。 | `engine/resource/resource_types/material_resource.h` |
| “代码库目录乱” | 仓库本身整洁（shader 按用途分目录、测试资产有抓取脚本）。根目录的 `*.obj` / `*.log` 是 `.gitignore` 掉的本地临时文件，未进仓库。 | `.gitignore`、`tests/data/fetch_gltf_samples.py` |

**白模的真正病根（单点）**：断在**导入器**，不在渲染器。

- assimp 导入器其实已经读出了四张贴图 URI 和金属/粗糙因子（`tools/asset_importer/assimp_mesh_import.cpp:386-435`），但 `BuildSidecarOutputs` **只消费 albedo**，把另外三张 URI 和两个因子白白丢弃，材质构造时写死 `metallic=0 / roughness=0.5 / emissive=0`（`tools/asset_importer/material_asset_output.cpp:261-345`）。
- manifest 的资产分类只有 `AlbedoTexture` 一种（`engine/resource/asset_manifest.h:15`）。
- DamagedHelmet 是 **GLB，贴图内嵌**，assimp 返回 `*0` 这类嵌入式 URI，而 `ResolveTextureUriToFile` 明确拒绝 `*` 前缀（`material_asset_output.cpp:150-153`）。**所以它连 albedo 都没导进去，整模型走白色 fallback** —— 这就是“纯白”的直接原因。

**结论**：渲染器有四条腿，导入器只喂一条、且对内嵌贴图直接拒绝。修内容管线后半截即可，**不需要重写渲染器**。

---

## 2. 长线方向决策（本文件的核心，不可轻易推翻）

### 2.1 单管线 + 可伸缩特性，而不是三套管线

引擎覆盖三个画质年代的方式是**工业标准做法**：**一套渲染管线**，高级特性可逐项开关；关掉高级特性自然退化到旧年代观感。**旧档永远是新档的子集**。

- ✅ **现代关掉一些特性 = 旧画质**（feature-subset 模型，UE5 的 scalability/feature-level 即此思路）。
- ❌ **不维护三套并存的真实管线**（表面积爆炸、返工地狱）。owner 已确认拒绝此路。
- 三个年代（早期直接光 PBR → 广泛 PBR+环境光照 → 现代 RT/PT/Nanite）是**同一条时间线上的三个路标**，帮人和 agent 一眼认出“走到哪了、下一站是什么”，**不是三个运行时档位**。

### 2.2 单一 BRDF

引擎只有一个核心着色模型：**Cook-Torrance metallic-roughness**（已实现）。三个年代共用它。早期年代的观感靠**内容与光照风格**（简单贴图、低环境复杂度）达成，**不引入第二套着色公式**。

### 2.3 现在不建“特性开关系统”（YAGNI）

既然年代只是路标、不是运行时档位，**当下不为任何画质档/特性选择器写代码**。`RenderFeatureSet` 这类集中开关只作为**未来挂点**记录在第 4 节，等真有多特性需要协调时再做。这符合 owner 当前 preserve & harden 的阶段基调。

---

## 3. 演进时间线（地图）

从左到右是图形学行程，也是本引擎打算生长的顺序。括号标注当前状态。

```text
[已实现 v1] 直接光 PBR：单方向光 + 常数环境项 + 四贴图 Cook-Torrance + CPU 视锥剔除 + HDR→tonemap
     │
     ├─ SP-A  导入器材质链收口  ........ 让真实模型四贴图+全因子正确导入（白模→真模）   ← 下一刀
     ├─ SP-B  天空盒 / 环境背景  ....... 可见环境 + 为 IBL 提供环境源
     ├─ SP-C  IBL 环境光照  ........... diffuse irradiance + 预过滤镜面 + BRDF LUT（金属变好看）
     │
[中期·未规划] 阴影（方向光 shadow map → CSM）、forward+ / deferred、可选后处理（bloom/SSAO/TAA）
     │
[future-line·只占位] 路标三：RT/PT、Nanite 式虚拟几何、GPU-driven（Visibility Buffer / Mesh Shader / GPU culling）
```

**路标对应**：早期 PBR ≈ SP-A 完成后的观感；广泛 PBR ≈ SP-A+B+C 完成；现代 3A ≈ future-line。

---

## 4. 必须留开的接缝（防返工的关键）

| 接缝 | 现状 | 职责 / 为什么留 | 何时扩展 |
|------|------|----------------|----------|
| **LightingEnvironment**（着色器的“环境从哪来”输入） | 当前是常数环境项（`SceneFrameUniforms.lightColorAmbient`） | 让 SP-C 的 IBL 落地时，SP-A 写好的着色器**核心 BRDF 与 material 数据流保持不变**，SP-C 只需扩展环境光照输入与绑定布局（新增 frame/environment bind group、cubemap/预过滤纹理、BRDF LUT、对应 shader 输入）。即“材质侧稳定、环境侧扩展”，而非“零改动”——后者会低估 IBL 对绑定布局的真实影响 | 做 SP-C 时把常数项升级为 irradiance + 预过滤源 |
| **FrameGraph pass 序列** | 已存在（`IRenderPath::BuildFrameGraph` + `FrameGraph`） | 天空盒、IBL 预过滤、阴影都是**往序列里加 pass**，不是改现有 pass | 每个切片按需加 pass |
| **单一 BRDF** | 已实现 Cook-Torrance | 声明唯一核心着色模型，禁止第二套 | 不扩展（这是约束，不是挂点） |
| **RenderFeatureSet**（特性开关集合） | **不存在，且现在不建** | 未来协调多特性（IBL/阴影档/tonemap 曲线/RT 开关）的集中描述。三个年代届时 = 三个预设值 | 仅当“需要同时协调≥3个可选特性”信号出现时 |

---

## 5. 与现有架构文档的关系（诚实声明）

`architecture/01-core/03c-rendering-scene.md` 的散文描述了一个**极其完整的 GPU-driven 管线**（Visibility Buffer、Mesh Shader、GPU Culling、CSM、Shadow Atlas、大气散射 LUT、光照探针、METIS meshlet）。**这些当前几乎都未实现**，属于 future-line 目标，**不是当前契约**。

- 该文档应被读作“**路标三的远期愿景**”，不是可依赖的 as-built 接口。
- 任何计划若引用 03c 的 GPU-driven/IBL/CSM 段落作为“已实现”，即为错误信号（参见 `CODEBASE_REALITY.md` 第三/六部分）。
- 本路线图是 03c 散文的**诚实对照物**：03c 说“目标长什么样”，本文件说“现在在哪、下一步走哪、什么时候才碰 03c 描述的东西”。

---

## 6. 工作拆解（三个独立子项目）

| 代号 | 子系统 | 解决什么 | 依赖 | 状态 |
|------|--------|----------|------|------|
| **SP-A** | 导入器材质链收口 | 白模的真正病根：四贴图+全因子+内嵌贴图提取 | 无（渲染器已就绪） | 本轮细化 |
| **SP-B** | 天空盒 / 环境背景 | 可见环境 + 为 IBL 提供环境源 | 环境贴图资源类型 | 后续，独立 spec |
| **SP-C** | IBL 环境光照 | 让金属真正好看（反射环境） | SP-B + LightingEnvironment 接缝 | 后续，独立 spec |

**定序：垂直切片优先。** 先把 SP-A 这条最薄的真实管线打通并 e2e 验证，再依次 SP-B → SP-C。每个子项目走独立 spec → plan → 实现循环。**本轮只细化 SP-A**（符合 owner 既定“只细化第一个 batch”原则）。

---

## 7. SP-A 设计详述（第一刀，唯一会动代码的部分）

### 7.1 职责边界

全部改动落在 `tools/asset_importer/` 和 `engine/resource/`（manifest 类型）。**不碰渲染器、不碰 engine/ 核心、不引入任何模型文件进 `engine/`**。测试资产继续走已有的 `tests/data/fetch_gltf_samples.py` 抓取机制（DamagedHelmet 已在清单内）。

### 7.2 要做的（收口，不发明新解析）

1. **manifest 贴图角色扩展** —— `ManifestAssetKind` 从只有 `AlbedoTexture`，扩到 `NormalTexture / MetallicRoughnessTexture / EmissiveTexture`；`ManifestDependencyUsage` 同步从只有 `Albedo` 扩到对应角色。这是“贴图角色”的稳定身份（符合 AGENTS.md #4：不用路径哈希凑身份）。
2. **导入器解码全部四张图** —— 把 `BuildSidecarOutputs` 中现在只对 albedo 做的“解析 URI → 解码 → 写 `.ducttexture` → 记 manifest”循环，推广到四个角色。导入器已读出的 `normalTextureUri / metallicRoughnessTextureUri / emissiveTextureUri` 不再被丢弃。
3. **色彩空间正确（硬要求）** —— albedo/emissive 用 `R8G8B8A8_SRGB`；normal/metallic-roughness 用线性 `R8G8B8A8_UNORM`。这是 glTF 规范强制、所有商业引擎一致的做法，错了金属和法线全错。
4. **读取真实 PBR 因子** —— 材质构造改用导入器已读出的 `metallicFactor / roughnessFactor`，并补 `emissiveFactor / normalScale`，不再写死 `0.0 / 0.5`。
5. **GLB 内嵌贴图提取（本切片真正的工程量）** —— assimp 通过 `scene->mTextures[]` / `GetEmbeddedTexture()` 暴露内嵌纹理；SP-A 必须支持 `*N` 形式的嵌入式 URI 提取，替换当前“v0 不支持、直接拒绝”的行为。这是 DamagedHelmet 能被导入的前提，不是可选项。

### 7.3 验证方式（“做完了”的客观标准）

扩展已有的 `test_gpu_real_model_e2e`（当前只验证几何），新增验证：

- 四张贴图被正确导入，且色彩空间正确（sRGB vs 线性）；
- 材质的四个 `MaterialTextureSlots` `ResourceRef` 全部非空（不再恒空）；
- `metallicFactor / roughnessFactor / emissiveFactor / normalScale` 从 glTF 正确读出（非写死默认值）；
- DamagedHelmet 端到端走通：importer → `.ductmesh` + 四张 `.ducttexture` + `.ductmaterial` → manifest → ResourceRegistry → GPU → draw command。

**e2e 绿 = “白模变真模”被代码证明，不靠肉眼。**

### 7.4 SP-A 完成后的预期观感（诚实预期）

模型会显现**法线细节、正确的金属/粗糙分布、自发光发亮** —— 相比纯白是巨大提升。但 DamagedHelmet 大面积金属在**没有环境反射**时仍会偏暗、偏平，**这是“方向光 + 无环境”的物理正确输出，不是 bug**，正是 SP-C（IBL）的动机。

---

## 8. 本轮明确冻结（不动工，不自行推进）

D3D12 draw path、physics、scripting、networking N3、blueprint、material editor、runtime UI、animation、阴影、deferred/forward+、后处理扩展、以及一切 future-line（RT/PT/Nanite/GPU-driven）。大型 benchmark 场景（Sponza/Bistro）是 SP-A 通过后的后续事项，不在本轮。

---

## 9. 成功标准

1. 一个真实 glTF 模型（DamagedHelmet）四贴图 + 全 PBR 因子正确导入并在视口可见，e2e 验证通过。
2. 全程零“捷径架构”：无路径哈希身份、无静默 fallback 冒充正式设计、无 demo 资产进 `engine/`（符合 AGENTS.md #3/#4）。
3. 长线方向（单管线 + 特性只增不改 + LightingEnvironment 接缝）落到本文件，后续 SP-B/SP-C 有共同坐标系，不返工。
