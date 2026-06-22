# Batch SP-B + SP-C: 环境光照子系统（Environment Lighting）

> 类型：可执行 spec（`plans/`，完成后移入 `archive/`）。
> 立档日期：2026-06-21。
> 上位文档：`plans/rendering-evolution-macro-plan.md`（长线方向与拆解依据，§2/§4/§6）。
> 前置切片：`plans/batch-sp-a-importer-material-chain-spec.md`（已完成；四贴图 + 全因子 PBR 已进管线）。
> 当前真实实现基线：`architecture/CODEBASE_REALITY.md`。

---

## 1. 目标（一句话）

让一个真实 glTF 模型（DamagedHelmet）在**真实环境光照**下可见——天空盒作为可见背景、IBL（irradiance + GGX 预过滤 + BRDF LUT）替代常数环境项让金属真正反射环境——端到端验证通过。

**非目标**：阴影、CSM、forward+/deferred、后处理扩展（bloom/SSAO/TAA）、反射探针（多环境混合）、GPU-driven、RT/PT/Nanite。这些是中期或 future-line，本批冻结（见宏观路线图 §8）。

---

## 2. 现状基线（基于代码，不基于散文）

| 维度 | 代码事实 | 证据 |
|------|----------|------|
| 环境光照输入 | 常数环境项，打包进 `SceneFrameUniforms.lightColorAmbient`（`xyz=color, w=ambientStrength`） | `scene_frame_uniforms.h:21`、`scene_frame_uniforms.cpp:17` |
| 光照发现机制 | ECS：`RenderLightingSystem` 用 `ForEachEntityWith<DirectionalLight>` 选第一个、多则告警，写入 `RenderLightingData` singleton | `render_lighting_system.cpp:31-60` |
| 着色器 bind group 布局 | `set=0` frame（1 UBO）、`set=1` material（1 UBO + 4 sampler）；`set=2` 空闲 | `scene.frag.glsl:3-19`、`scene_preview_render_path.cpp:744-785` |
| Pipeline layout | 2 个 bind group layout（frame + material）+ 1 push constant（model mat4） | `scene_preview_render_path.cpp:826-840` |
| `TextureDimension::TextureCube` | 枚举存在，但 `rhi::Validate` 返回 `"TextureCube not yet implemented"` | `rhi_resource_desc.h:263-268` |
| Vulkan 后端纹理创建 | 硬拒绝 `dimension != Texture2D`、`mipLevels != 1`、`arrayLayers != 1`；image view 写死 `VK_IMAGE_VIEW_TYPE_2D`、`layerCount=1` | `vk_texture.cpp:95-107,144-145,189,194-196` |
| HDR RHI 格式 | `R16G16B16A16_SFloat` 已在 `rhi::Format` 枚举（但无 `R16G16_SFloat`） | `rhi_types.h:22` |
| 资源侧 `TextureFormat` | 仅 `R8G8B8A8_UNorm` / `R8G8B8A8_SRGB`；无 HDR、无 cube、无 mip 链 | `texture_resource.h:14-18` |
| gpu-texture-cache 格式映射 | 仅映射两个 LDR 格式，`Unknown` 报错 | `gpu_texture_cache.cpp:56-68` |
| 上传路径 | `UploadTexture2D` 单 mip/单 layer；`rowPitch` 校验写死 `width*4 for RGBA8` | `gpu_resource_bridge.cpp:119-196`、`gpu_resource_bridge.h:32-43` |
| RHI copy 校验 | `Validate(BufferTextureCopyRegion)` **硬拒绝** `mipLevel != 0`/`arrayLayer != 0`/`bufferRowLength != 0`/`bufferImageHeight != 0`；Vulkan `CopyBufferToTexture` 仅 RGBA8、`mipLevel/baseArrayLayer/layerCount` 写死 0/0/1 | `rhi_resource_desc.h:304`、`vk_device.cpp:1962,2057` |
| FrameGraph pass 序列 | `ScenePreviewRenderPath` 建 pass 1 `scene_color`（SceneColor HDR + SceneDepth，depth `LoadOp::Clear`）→ pass 2 tonemap → ViewportColor LDR；`EditorRenderPath` 追加 pass 3 swapchain | `scene_preview_render_path.cpp:1196-1231`、`editor_render_path.cpp:502,519` |
| 资源体系 | `MeshResource` / `MaterialResource` / `TextureResource` 三类，各有 `ResourceTraits` + loader；`ResourceRef<T>` typed 引用 | `resource_types/`、`resource_load_queue.cpp:46-47` |
| manifest kind | SP-A 后含 4 纹理角色 + Mesh + Material | `asset_manifest.h:15-25` |
| 单一 BRDF | Cook-Torrance metallic-roughness 完整实现 | `scene.frag.glsl` |

**结论**：渲染器侧 BRDF 与材质数据流已稳定（SP-A 成果），本批只扩展**环境侧**——新增环境资源类型、cube+mip RHI 能力、环境 bind group、天空盒 pass、IBL 着色。**不动 set 0/1、不动核心 BRDF、不引入第二套着色模型**（守宏观路线图 §2.2、§4 接缝契约）。

---

## 3. 子系统分解（六个单元，三个 batch）

```
ASSET (offline)                      RUNTIME (load + bind only)
─────────────                        ──────────────────────────
[HDR source]                         EnvironmentResource (.ductenv)
equirect .hdr/.exr  ── bake tool ──▶  · env cubemap   (RGBA16F)
or cubemap .dds/.ktx2                  · irradiance    (RGBA16F)
                                       · prefilter mips(RGBA16F)
                                      + params (mip count, etc.)
                                       + shared BRDF LUT (engine asset, .ducttexture R16G16)
                                              │
                                       manifest (ManifestAssetKind::EnvironmentMap)
                                              │  ResourceRef<EnvironmentResource> / GUID
                                              ▼
                              EnvironmentComponent on a scene entity
                                              │  (active-env policy, mirrors light discovery)
                                              ▼
                        scene-renderer ── LightingEnvironment seam (bind group set=2)
                          ├─ Skybox pass  (draw cubemap as background)        [SP-B]
                          └─ scene.frag   (IBL ambient replaces constant; one Cook-Torrance BRDF) [SP-C]
```

### 六个单元

| # | 单元 | 职责 | 依赖 |
|---|------|------|------|
| U1 | HDR 像素格式 | `resource::TextureFormat` 增 `R16G16B16A16_SFloat`（+ `R16G16_SFloat` 供 BRDF LUT）；`.ducttexture` 序列化扩展；`gpu_texture_cache` 格式映射扩展 | 无 |
| U2a | Vulkan cube+mip 创建路径 | 解除 `vk_texture.cpp` 的 `dimension/mipLevels/arrayLayers` 限制；cube view 类型；subresource layout transition | U1 |
| U2b | 上传路径多 face/多 mip | `UploadTexture2D` 扩展到 6 face × N mip；放宽 `rowPitch` 校验到 RGBA16F | U2a |
| U3 | `EnvironmentResource` + loader | 复合资源（env cubemap + irradiance + prefilter + params）；`ResourceTraits` + 默认 loader；manifest kind `EnvironmentMap` | U1 |
| U4 | 离线 bake 工具 | equirect→cubemap 投影（B）；irradiance + GGX prefilter 卷积（C）；emit `.ductenv` + manifest；BRDF LUT 烘焙（环境无关，共享） | U1, U2a |
| U5 | `EnvironmentComponent` + active-env 发现 | 纯数据组件；renderer 选择策略 | U3 |
| U6 | `LightingEnvironment` 接缝（bind group set=2） | 新 bind group layout + bind group；irradiance + prefilter + BRDF LUT + params；shader 输入 | U2a, U3 |
| U7 | 天空盒 pass | FrameGraph 新 pass，画 cube 作为背景 | U2a, U5, U6 |

### 三个 batch

| Batch | 单元 | 独立验证 |
|-------|------|----------|
| **F — Foundation** | U1, U2a, U2b | HDR `.ducttexture` round-trip；cube+mip 创建 + 6 face × N mip 上传命令路径成功 + 零 validation 报错（honest gate；无 readback API，不做 sample-back/像素比对） |
| **B — Skybox (SP-B)** | U3, U4(投影), U5, U7 | e2e：bake 已知 HDRI → registry 加载 → skybox pass 命令路径成功提交 + 零 validation 报错（honest gate；镜像 `test_gpu_real_model_e2e` 模式）。**“天空盒可见”只能是手动 smoke 或 future readback batch** |
| **C — IBL (SP-C)** | U4(卷积 + BRDF LUT), U6 | e2e：DamagedHelmet 在烘焙环境下渲染；断言 IBL set=2 绑定非空 + `frame.hasIBL==1` + 命令路径成功 + 零 validation 报错（honest gate；像素亮度 delta 需 readback 地基，future-line） |

bake 工具跨 B/C 干净切分：**投影**（equirect→cube）落 B（天空盒需要）；**卷积**（irradiance/prefilter）落 C（只有 IBL 着色需要）。BRDF LUT 环境无关，是单一共享引擎资产，不 per-environment。

### B/C backend scope matrix

> **P1-1 续（B/C 层）**：B/C 引入 skybox shader、scene.frag IBL 分支、环境 bind group。这些只在 **Vulkan scene path** 交付；D3D12 public draw path 本批**不承诺**。

| 面 | 本批交付 | D3D12 状态 |
|------|----------|----------|
| skybox shader (SPIR-V) | Vulkan scene_renderer pass | 不交付；HLSL/DXIL 变体 = future-line |
| scene.frag IBL 分支 | Vulkan SPIR-V | 不交付 |
| 环境 bind group (set=2) | Vulkan descriptor set | 不交付；root signature parity = future-line |
| cube/mip/HDR 资源创建+上传 | Vulkan（foundation F） | 显式 unsupported gate（foundation Task 6c） |
| D3D12 public draw path | 不动（仅 clear-present） | 不回归；draw/resource path 仍返回 unsupported |

本批不为 D3D12 实现 skybox/IBL/root signature。D3D12 environment-lighting parity 是**独立后续 batch**，依赖 foundation 的 D3D12 texture/copy parity batch 先落地。本批交付的公共 RHI contract（Format/Validate/copy region）仍 backend-neutral，不泄露 Vulkan 私有概念。

---

## 4. 决策项（spec 阶段钉死，不可留白）

### D1. 无 `EnvironmentComponent` 时的着色策略 —— 选 (A) 显式默认

`scene.frag` 当前消费 `frame.lightColorAmbient` 作常数环境项。SP-C 后着色器有两个环境来源：常数项（set 0）和 IBL（set 2）。无 `EnvironmentComponent` 时：

- **(A) 显式保留常数项作为"无环境"档的文档化默认** ← **采用**
  - 有 `EnvironmentComponent` → IBL 替代常数项；无 → 用 `lightColorAmbient`（现有行为不变）
  - **分支信号搽载位置（P1-4 修正）**：`hasIBL` flag **放入 set=0 frame UBO（或 push constant）**，**不**放 set=2。理由：shader 静态引用 set=2 的 sampler/UBO，则 draw 侧必须始终绑定一个合法 bind group；用"set=2 是否绑定"表达状态会导致未绑定 descriptor 的 UB。
  - **set=2 始终绑定**：无环境时绑定一个 **inert environment bind group**（1×1×6 黑色 placeholder cube + 零 BRDF LUT），`hasIBL=0` 让 shader 走常数项分支不采样环境。这保证 descriptor 始终合法，状态由显式 flag 表达。
  - （替代方案：拆两个 shader variant——IBL / 无 IBL。本批不采，避免 pipeline 倍增；inert bind group 更轻。）
- (B) 无环境 = 显式零环境光（强制挂 EnvironmentComponent）—— 拒绝，破坏 SP-A 后现有无环境场景观感

**理由**：守 owner pref"不用 fallback 兜底，显式暴露问题"——(A) 的分支是显式的、有文档的、有 flag 的，不是"碰巧工作"。`hasIBL` 放 frame UBO + set=2 始终绑定 inert group，避开"靠未绑定 descriptor 表达状态"的不可靠设计（U6 同步修正）。SP-A 完成后的观感基线（方向光 + 常数环境）作为合法档保留。

### D2. BRDF LUT 存储位置 —— 选 (A) 引擎资产（身份铉死，P2-6 修正）

- **(A) 离线 bake 一次，作为 `.ducttexture`（`R16G16_SFloat`，256×256）提交到 `resources/`，用 well-known stable GUID 加载** ← **采用**
- (B) 首次启动 GPU/CPU 生成 + 缓存用户目录 —— 拒绝，增加启动复杂度
- (C) bake 工具产物随项目走 —— 拒绝，LUT 引擎级无关项目

**理由**：与引擎资产体系一致；体积小（256×256 R16G16 ≈ 256KB）；well-known GUID 是稳定身份（符合 AGENTS.md #4）。

**身份与装载链（本 spec 钉死，不留"实现时再定"）**：
- **现状缺口**：`Application::Create` 当前只 mount `/project`（`application.cpp:241`），**没有 engine asset 装载链**。BRDF LUT 作为引擎级资产需要一条独立的 engine-content mount + manifest/registry 注册。这是本批的**真实前置地基**，不能靠路径哈希/临时约定凑（AGENTS.md #4）。
- **装载入口**：新增 `/engine` VFS mount（`virtualRoot="/engine"`，`physicalRoot=DUCT_ENGINE_RESOURCE_DIR`，priority 高于 /project 以保证引擎资产不被项目覆盖），在 `Application::Create` 里无条件挂载（不依赖 project）。
  - **`DUCT_ENGINE_RESOURCE_DIR` 钉死为 CMake compile define**（当前不存在，本批新增）：在 `engine/application` target 上 `target_compile_definitions(... PRIVATE DUCT_ENGINE_RESOURCE_DIR="${CMAKE_SOURCE_DIR}/resources/engine")`；install 时由 install-tree 路径覆盖（`${CMAKE_INSTALL_PREFIX}/share/duct/resources/engine`）。不靠运行时 cwd 推测。
- **AssetId（命名统一，不混用 GUID 概念）**：repo 的 runtime API 是 `AssetRegistry::RegisterAsset(AssetId, ...)`（`asset_registry.h:19`），因此 BRDF LUT 的稳定身份用 **`AssetId`** 概念，常量命名 `kBrdfLutAssetId`（不用 `kBrdfLutAssetGuid`，避免"GUID 概念"与 runtime asset id 概念混用）。钉死为 well-known stable 常量 `kBrdfLutAssetId = core::AssetId::FromString("7f3a9c20-4b6e-4d51-9c2a-8e1f0d6b5a40")`（本 spec 钉死，不"实施时再生成"），放引擎级常量头 `engine/rendering/scene_renderer/builtin_assets.h`。artifact 路径：`resources/engine/brdf_lut.ducttexture`（`R16G16_SFloat`，256×256）。
- **runtime 注册方式（P1 修正：不让 runtime 依赖 tool-side manifest JSON loader）**：`Application::Create` 是 runtime 路径，但 `LoadAndMountManifest()` 属于 `duct_asset_manifest_io`——架构文档 `06d:37` 明确它是 **editor/tool/dev 便利函数，不是 shipping runtime 依赖**，`06c:78` 明确 runtime 不链接 `duct_asset_manifest_io`/nlohmann-json。`engine/application/CMakeLists.txt:41` 当前也不依赖它。因此 BRDF LUT 的 runtime 注册**不走 `.ductmanifest` JSON 装载**，而是直接调 `AssetRegistry::RegisterAsset(kBrdfLutAssetId, "/engine/brdf_lut.ducttexture", ResourceTraits<TextureResource>::GetTypeHash())`（`asset_registry.h:19` 已有此 API），在 `Application::Create` 挂完 `/engine` mount 后无条件注册。`/engine` VFS mount 保留；`.ductmanifest` 只作为 tool/dev 侧的等价描述（可选，不进 runtime 链路）。`duct_application` **不新增**对 `duct_asset_manifest_io`/nlohmann-json 的依赖。
- **manifest kind 钉死（不污染材质贴图语义）**：现有 `ManifestAssetKind`（`asset_manifest.h:15`）只有 `Mesh/Material/AlbedoTexture/NormalTexture/MetallicRoughnessTexture/EmissiveTexture`——都是材质贴图角色，**不能拿 `AlbedoTexture` 顶 BRDF LUT**。本批新增 neutral kind `ManifestAssetKind::BuiltinTexture`（语义：引擎内置 baked 纹理，非材质贴图角色），并在 `asset_manifest_kinds.cpp` 的 `ParseManifestAssetKind`/`ManifestAssetKindName`/`ResolveManifestAssetTypeHash` 三处补映射 → `ResourceTraits<TextureResource>::GetTypeHash()`。`ManifestDependencyUsage` 不需要新角色（BRDF LUT 不挂在 material 上）。**注意**：因为 runtime 不走 manifest JSON loader，这个 kind 主要用于 tool/dev 侧 `.ductmanifest` 描述与 asset database；runtime 注册走 `RegisterAsset` 直注册，不经过 kind 解析。
- **缺失报错策略（钉死，不留二选一）**：`/engine` mount 失败或 `kBrdfLutAssetId` 解析不到 BRDF LUT → **显式 `Result` 错误并中止 IBL 子系统初始化**（非静默 fallback、非跳过、不降级到 `hasIBL=0`）。理由：BRDF LUT 是引擎资产，缺失是部署错误而非场景选择，必须显式暴露（owner pref：不用 fallback 兑底）。
- **测试**：装载成功用例（`/engine` mount + `kBrdfLutAssetId` 解析 → `TextureResource` 尺寸/格式断言）；缺失用例（移除/重命名 artifact → 显式错误，IBL 初始化中止）。宏观路线图 §7.1"不引入模型文件进 `engine/`"——BRDF LUT 不是模型，是 baked 引擎资产，类比 PCH/shader，不违反该约束。

### D3. active-env 选择策略 —— 选 designated

- **(A) designated**：`EnvironmentComponent` 加 `bool isActive = true`，renderer 选 active 的；0 个或 >1 个 active 都报错 ← **采用**
- (B) first + 多则告警（镜像光系统）—— 拒绝

**理由**：环境比光更自然"唯一激活"（两个天空盒无意义）。`isActive` 是纯数据 bool，符合 AGENTS.md"components are pure data"。与光系统的分歧（光用 first）在 spec 显式说明：环境唯一性语义更强。多 active 是显式错误，非静默选第一个。

### D4. CPU bake 成本预期 —— 显式记录

irradiance（半球积分/像素）+ GGX prefilter（重要性采样/像素/mip）对 4k equirect HDRI 在 CPU 上是**分钟级**。离线工具可接受。future-line GPU bake 接缝位置：bake 工具的 compute pass 接口预留（本批不实现，只留函数边界）。spec 实现时记录典型耗时（如 2k HDRI ≈ N 秒）。

---

## 5. 工作项详述

### 5.1 Batch F — Foundation（U1, U2a, U2b）

#### 5.1.1 U1 — HDR 像素格式（`engine/resource/`）

- `resource::TextureFormat` 增 `R16G16B16A16_SFloat`；为 BRDF LUT 增 `R16G16_SFloat`。
- `WriteTextureToBytes` / `LoadFromBytes`（`texture_resource.cpp:188`）扩展支持新格式：像素字节率按格式派生（4 字节/像素 LDR、8 字节 RGBA16F、4 字节 R16G16），不硬编码 `width*4`。
- `gpu_texture_cache.cpp:56-68` 格式映射扩展：`R16G16B16A16_SFloat → rhi::Format::R16G16B16A16_SFloat`；`R16G16_SFloat` 需先在 `rhi::Format` 增对应枚举（当前缺失，见 §2）。
- `rhi::Format` 增 `R16G16_SFloat`（`rhi_types.h:16-24`）；Vulkan `ConvertTextureFormat`（`vk_texture.cpp:16`）补 `VK_FORMAT_R16G16_SFLOAT`。
- **色彩空间语义**：HDR 格式恒线性，无 sRGB 变体（物理正确，HDR 不走 sRGB 路径）。

#### 5.1.2 U2a — cube+mip 创建：Vulkan runtime path + backend-neutral contract（P1-1 修正）

> **Backend scope**：本节落地 **Vulkan runtime path**，但其中改动的公共 RHI contract（`rhi::Format` enum、`TextureDesc`/`BufferTextureCopyRegion` 的 `Validate()`）是 **backend-neutral**。按 03a-rendering-rhi.md，D3D12 已是 public backend（clear-present slice）。公共 contract 改动必须：(1) 对 D3D12 同样生效的纯 desc 校验不能泄露 Vulkan 私有语义；(2) D3D12 的 `CreateTexture`/`CopyBufferToTexture` 对 cube/HDR 输入返回**显式 unsupported `Result` 错误**，不静默成功、不回退 clear-present；(3) D3D12 cube/HDR/DXIL shader/root signature set=2 的 parity 是**后续独立 batch**，本批只立 scope。详见 foundation plan §Backend Scope Matrix。

当前 Vulkan 硬限制（`vk_texture.cpp:95-107,144-145,189,194-196`）必须解除：

1. `dimension` 分派：`Texture2D` → `VK_IMAGE_TYPE_2D` + `VK_IMAGE_VIEW_TYPE_2D`；`TextureCube` → `VK_IMAGE_TYPE_2D` + `VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT` flag + `VK_IMAGE_VIEW_TYPE_CUBE` + `arrayLayers=6`。
2. `mipLevels` / `arrayLayers` 从 desc 透传到 `VkImageCreateInfo`（当前写死 1）。
3. cube 校验：`width == height`（`rhi_resource_desc.h:263-268` 已有），`arrayLayers == 6`。
4. image view `subresourceRange.levelCount` / `layerCount` 从 desc 透传（当前写死 1）。
5. **layout transition（定论，不留"实现时确认"）**：Create 后 image layout 由 device tracking 表示为 `UNDEFINED`；**上传路径 `CopyBufferToTexture` 负责全 subresource range transition**（`UNDEFINED→TRANSFER_DST`，copy 后 `TRANSFER_DST→SHADER_READ`），range 显式覆盖 `levelCount=dst.mipLevels`/`layerCount=dst.arrayLayers`（与 foundation plan Task 7b 钉死的 barrier range 一致）。不在 Create 阶段做单独 transition pass，不靠 per-mip barrier 循环——一次性 range 即可。
6. `rhi::Validate`（`rhi_resource_desc.h:268`）移除 `"TextureCube not yet implemented"`，改为真实校验。

#### 5.1.3 U2b — 上传路径多 face/多 mip（`engine/rendering/gpu_bridge/` + RHI copy 层，P1-2 修正）

> **原 spec 的错误前提**：原文称"`TextureUploadRequest` 已有 `mipLevel`/`arrayLayer` 字段，参数槽位齐，缺的只是调用方循环与 rowPitch 放宽"——**不成立**。实际上 RHI 层 `Validate(BufferTextureCopyRegion)`（`rhi_resource_desc.h`）**硬拒绝** `mipLevel != 0`、`arrayLayer != 0`、`bufferRowLength != 0`；`vk_device.cpp` 的 `CopyBufferToTexture`（约 1962/2057 行）只支持 RGBA8、且 `mipLevel/baseArrayLayer/layerCount` 写死 0/0/1。**不改这两处，任何 face/mip/HDR 上传在 RHI 校验层就被拒。**

因此 U2b 实际需要三层真实改动（详见 foundation plan Task 6b / 7b / 8）：
- **RHI copy contract（F0-c）**：`Validate(BufferTextureCopyRegion)` 放开 mip/layer/rowLength 的硬拒绝，改为真实语义校验（`bufferRowLength == 0 || >= width` 等）。backend-neutral，对 D3D12 同样生效。
- **Vulkan copy runtime（F1-a）**：`CopyBufferToTexture` 按 dst `desc.format` 派生 bpp（RGBA8=4、RGBA16F=8、R16G16=4），透传 `region.subresource.mipLevel/arrayLayer` 与 `bufferRowLength` 到 `VkBufferImageCopy`；校验 mip/layer 不超 dst desc；barrier subresource range 覆盖被拷贝 subresource。mock device 同步按 format 派生 bpp。
- **bridge upload（F1）**：`UploadTexture2D` 的 `TextureUploadRequest` 增 `format` 字段；`gpu_resource_bridge.cpp:144` 写死的 `width*4 for RGBA8` 改为按格式派生 bytesPerPixel。**本批只接受紧密打包**（`rowPitch == 0 || rowPitch == width*bpp`），带 padding 的 `rowPitch > width*bpp` 显式拒绝——bridge 的 `BufferTextureCopyRegion` 当前不填 `bufferRowLength`（`gpu_resource_bridge.cpp:180` 只填 extent），接受 padding 会静默错行。padded rowPitch + `bufferRowLength` 透传是 future-line（详见 foundation plan Task 8）。
- cube 上传：调用方（bake 产物加载 / `EnvironmentResource` loader）按 6 face × N mip 循环调 `UploadTexture2D`，每次填 `arrayLayer=face`、`mipLevel=mip`、`width/height` 按 mip 缩放。**不在 bridge 内部硬编码 6 face 语义**——bridge 保持"上传一个 subresource"的单一职责。
- **mip chain 生成策略（定论，不留"决策点"）**：选 **(a) bake 工具离线生成所有 mip，运行时只上传**。理由：bake 已离线，运行时只 load+bind 符合子系统定位，避免运行时 `vkCmdBlitImage` blit 复杂度与额外 command path。运行时**不**做 mip 生成；bake 产物必须含完整 mip chain，loader 缺 mip 时显式报错（不静默补 1×1）。

#### 5.1.4 F 批验证（honest non-readback gate，P1-3 修正）

> **验证口径**：当前 public RHI **无 texture readback API**，因此不写"采样返回预期颜色"作为通过条件——那是假完成。验证 = 创建成功 + 上传/拷贝命令成功 + validation layer 零报错 + 公共 desc/copy 校验正负向全绿。

1. HDR `.ducttexture` round-trip：写 `R16G16B16A16_SFloat` 与 `R16G16_SFloat` → 读回字节一致（非 GPU，CI 友好）。
2. `ToVkFormat` 真实映射单测（非 GPU）：HDR 格式→对应 `VK_FORMAT_*`。
3. `Validate(TextureDesc)` cube/mip + `Validate(BufferTextureCopyRegion)` mip/layer/rowLength 正负向单测（非 GPU）。
4. `gpu_texture_cache` HDR 映射：mock-driven 真实验证映射到非 Undefined RHI format 并成功 upload（非 GPU）。
5. cube+mip 创建 + 6 face×N mip 上传 GPU 测试（honest gate）：创建 cube、**mipLevels≥3**、`RGBA16F`；上传全部 `6 × mipLevels` subresource（含 `mipLevel>0`/`arrayLayer>0`，真正证明 mip/layer copy path）。断言 `CreateTexture` OK、`UploadTexture2D`/copy 全部 OK、validation layer 零报错。**不** sample-back、**不**像素比对（readback foundation 为 future-line 显式 TODO）。

---

### 5.2 Batch B — Skybox / SP-B（U3, U4 投影, U5, U7）

#### 5.2.1 U3 — `EnvironmentResource` + loader（`engine/resource/`）

新资源类型，复合（一个 GUID 引用三张纹理 + 参数）：

```cpp
// engine/resource/resource_types/environment_resource.h
class EnvironmentResource : public ResourceBase {
public:
    // 三张纹理的像素数据（CPU 侧，上传后释放）
    // env cubemap: RGBA16F, 6 face × mip chain
    // irradiance:  RGBA16F, 6 face × 1 mip (低分辨率, 如 32×32)
    // prefilter:   RGBA16F, 6 face × mip chain (如 128×128, mip=5)
    std::uint32_t envCubemapSize = 0;     // per-face, 正方形
    std::uint32_t envCubemapMips = 0;
    std::uint32_t irradianceSize = 0;
    std::uint32_t prefilterSize = 0;
    std::uint32_t prefilterMips = 0;
    std::vector<std::byte> envCubemapPixels;
    std::vector<std::byte> irradiancePixels;
    std::vector<std::byte> prefilterPixels;
    // params
    float maxPrefilterLod = 0.0f;
    // ... ResourceTraits 声明
};
```

- `ResourceTraits<EnvironmentResource>` + `LoadFromBytes`（`resource_load_queue.cpp:46-47` 注册默认 loader）。
- `.ductenv` 二进制格式：magic + version + 上述字段 + 三段像素 blob。序列化走 `serialization` 既有 BinaryWriter/Reader（v2 格式，CRC-32，schema validation）。
- manifest：`ManifestAssetKind::EnvironmentMap`（`asset_manifest.h:15-25` 扩展）；`ManifestDependencyUsage` 不需要新角色（环境不挂在 material 上）。一个 `.ductenv` artifact = 一条 manifest 记录。
- `ResolveManifestAssetTypeHash`（`asset_manifest_kinds.cpp:118-132`）补 `EnvironmentMap` → `ResourceTraits<EnvironmentResource>::GetTypeHash()`。

##### Manifest kind 扩展 blast radius（P2 修正）

本批新增两个 `ManifestAssetKind`：`BuiltinTexture`（BRDF LUT，D2）与 `EnvironmentMap`（U3）。公共 enum 一扩展，以下所有消费点必须同步，不能只改 `asset_manifest.h` + `_kinds.cpp` 两处就当完事：

| 消费点 | 文件 | 本批要求 |
|--------|------|----------|
| enum 定义 | `engine/resource/asset_manifest.h:15` | 加 `BuiltinTexture`、`EnvironmentMap` |
| `IsTextureKind` | `engine/resource/asset_manifest_kinds.cpp:14` | `BuiltinTexture` 归 true（是纹理资源）；`EnvironmentMap` 归 false（非材质贴图，是环境资源）——**显式 case**，不靠 default |
| `ParseManifestAssetKind` / `ManifestAssetKindName` | `asset_manifest_kinds.cpp` | 加 JSON 字符串 ↔ enum 映射（`"builtin_texture"` / `"environment_map"`） |
| `ResolveManifestAssetTypeHash` | `asset_manifest_kinds.cpp:118-132` | `BuiltinTexture` → `ResourceTraits<TextureResource>::GetTypeHash()`；`EnvironmentMap` → `ResourceTraits<EnvironmentResource>::GetTypeHash()` |
| `AssetDatabaseKindName` / kind 解析 | `tools/asset_database/asset_database.cpp:204` 及 `FindTextureKindDescriptor` 表 | tool 侧要么支持（加 descriptor），要么**显式拒绝**（返回 `InvalidData` 含 kind 名），**不得静默落 default** |
| manifest JSON round-trip 测试 | `tests/.../test_asset_manifest*` | 加 `BuiltinTexture`/`EnvironmentMap` 的 parse/name round-trip 用例 |
| load-plan 测试 | `tests/.../test_load_plan*` | 若 load-plan 按 kind 分派，加新 kind 用例或显式拒绝用例 |
| asset importer / cook | `tools/asset_importer`、`tools/asset_database` | importer 不产 `BuiltinTexture`（它是引擎 baked，非导入）；cook 遇 `EnvironmentMap` 走 env bake 路径。两者对新 kind 的支持/拒绝策略显式文档化 |

**原则**：enum 扩展是公共 contract 变更，blast radius 必须在 plan 里列全；任何消费点"碰巧 default 兜底"不算覆盖，必须显式 case 或显式拒绝。

#### 5.2.2 U4（投影部分）— 离线 bake 工具：equirect→cubemap（`tools/`）

- 新工具 target（如 `duct_env_bake`，类比 `duct_asset_importer`）。
- 输入：equirectangular HDR。**本批只支持 `.hdr`**，解码走 `stbi_loadf_from_memory`（复用 SP-A 已建的 stb 包装路径，仅扩展 float 入口，无新 CMake 依赖）。**`.exr` 是 future-line**（需 OpenEXR 依赖，本批不引入，避免 CMake 依赖临场膨胀）；bake 工具遇 `.exr` 输入返回显式 `Result` 错误。
- 投影：对 cube 6 face 每像素，反算 equirect UV，双线性采样。输出 6 face × N mip 的 RGBA16F。
- **B 批只做投影**（天空盒需要 env cubemap）；irradiance/prefilter 卷积落 C。
- 产物：`.ductenv`（env cubemap 像素 + 占位 irradiance/prefilter 空段或零段）+ manifest 记录。
- **mip 生成**：bake 工具离线 box-filter 生成 mip chain（呼应 5.1.3 决策 a）。
- **API 边界**：bake 工具是 tool，不泄漏进 `engine/`；产物 `.ductenv` 是 runtime 资源。

#### 5.2.3 U5 — `EnvironmentComponent` + active-env 发现（`engine/scene/`）

```cpp
// engine/scene/components/environment.h
struct EnvironmentComponent {
    resource::ResourceRef<resource::EnvironmentResource> environment;
    bool isActive = true;   // D3: designated 策略
    DUCT_REFLECT()
};
```

- 纯数据（符合 AGENTS.md"components are pure data"）。
- `DUCT_REFLECT` 注册（类比 `light.cpp:3`），走 `SceneSerializer` 既有路径，无新 scene-level schema。
- 新 ECS 系统 `RenderEnvironmentSystem`（类比 `RenderLightingSystem`）：
  - `ForEachEntityWith<EnvironmentComponent>`，选 `isActive==true` 的
  - 0 个 active → `RenderEnvironmentData{ hasEnvironment=false }`，renderer 走 D1(A) 常数项路径
  - >1 个 active → 显式错误（log Error），不静默选第一个
  - 1 个 active → 解析 `ResourceRef`，写入 `RenderEnvironmentData` singleton
- **发现路径一致性**：与 `RenderLightingSystem` 同一 ECS 路径，无双发现机制（呼应 owner 决策）。

#### 5.2.4 U7 — 天空盒 pass（`engine/application/` 或 `engine/rendering/scene_renderer/`）

新 FrameGraph pass，插在 `scene_color` **之前**：

```
pass 0 — skybox     → SceneColor HDR (写满背景) + SceneDepth (depth=1, z=w 技巧)
pass 1 — scene_color → SceneColor HDR (LoadOp::Load color, LoadOp::Load depth) + SceneDepth
pass 2 — tonemap    → ViewportColor LDR
```

- **depth-clear 所有权转移（关键交互，必须显式声明）**：当前 `scene_color` pass 拥有 SceneDepth 的 `LoadOp::Clear`（`scene_preview_render_path.cpp:1230-1231`）。插入天空盒后：
  - skybox pass：color `LoadOp::Clear`（清成背景色或由 skybox shader 覆盖）、depth `LoadOp::Clear` + 写 depth=1（z=w 或 depthRange 0..1 让天空盒在最远）
  - scene_color pass：color `LoadOp::Load`、depth `LoadOp::Load` + depth test `less-equal`
  - 这是 pass 间资源交接的合法调整，不违反宏观路线图"加 pass 不改 pass 核心逻辑"接缝——depth load op 属于交接语义，非核心逻辑。但 spec 必须显式记录此交互，否则实现时撞。
- 天空盒 shader：vertex 生成 cube 三角形（或全屏三角 + 方向），sample env cubemap，输出 HDR 颜色。**不复用 scene.frag**（不同 bind group 需求）。
- 天空盒 bind group：只需 env cubemap sampler（set 0 或独立 layout）。**不与 IBL bind group（set 2）混用**——天空盒是背景 pass，IBL 是 scene shading，职责分离。
- **无 EnvironmentComponent 时**：render path 不调用 `AddSkyboxPass`（`frame_graph.h:74` 只有 `BeginPass`，**没有 first-class conditional pass**——条件性由 render path 在构建 pass 序列时决定是否调用 `BeginPass` 表达），scene_color 恢复 `LoadOp::Clear`——避免空 pass 开销。

#### 5.2.5 B 批验证

1. bake 已知 HDRI（如 `tests/data/` 抓取的小 HDRI，类比 `fetch_gltf_samples.py`）→ `.ductenv` 产出，env cubemap 6 face × N mip 像素正确（投影数学单元测试：已知 equirect 像素 → cube face 像素断言）。
2. `EnvironmentResource` round-trip：写 `.ductenv` → 读回字段一致（非 GPU）。
3. `EnvironmentComponent` 序列化：scene save/load 后 `ResourceRef` 与 `isActive` 保留。
4. active-env 发现：0/1/>1 个 active 的三种场景，`RenderEnvironmentData` 状态正确（>1 报错）。
5. **e2e（GPU，镜像 `test_gpu_real_model_e2e` 模式，honest gate）**：bake HDRI → registry 加载 → 场景挂 `EnvironmentComponent` → 天空盒 pass 执行。断言：skybox pass 执行了 draw command；渲染帧成功提交、validation layer 零报错。**验收口径**：当前无 readback API，**不**断言"采样 cube 特定 face 返回预期颜色"——证明 = skybox pass draw command 提交 + env cubemap 绑定有效 + 命令路径成功。像素级"天空盒可见"验收需 readback 地基（future-line）。
6. 防伪绿：HDRI 资产缺失时测试显式失败或报告未验证，不 clean skip 当通过（呼应 SP-A spec §5.1 防伪绿原则）。

---

### 5.3 Batch C — IBL / SP-C（U4 卷积 + BRDF LUT, U6）

#### 5.3.1 U4（卷积部分）— bake 工具：irradiance + GGX prefilter + BRDF LUT

- **irradiance 卷积**：对 env cubemap 每像素，半球积分（cosine-weighted），输出低分辨率 cube（如 32×32，单 mip）。CPU 卷积，分钟级（D4）。
- **GGX prefilter 卷积**：对 env cubemap 每 mip，按 roughness 重要性采样 GGX 分布，输出 prefilter cube（如 128×128，mip=5，每 mip 对应一档 roughness）。CPU 卷积，分钟级。
- **BRDF LUT**：环境无关，256×256 `R16G16_SFloat`，x=NdotV、y=roughness，存 (scale, bias) 给 Fresnel-Schlick 用。**bake 一次**，提交 `resources/`（D2(A)），well-known GUID。
- 产物：`.ductenv` 补全 irradiance + prefilter 像素段；BRDF LUT 独立 `.ducttexture`。
- **future-line 接缝**：bake 工具的卷积函数预留 compute-shader 实现边界（本批 CPU，签名隔离）。

#### 5.3.2 U6 — `LightingEnvironment` 接缝（bind group set=2）

新 bind group layout + bind group，**set=2**（不动 set 0/1）。**`hasIBL` flag 放 set=0 frame UBO，不放 set=2**（P1-4 修正：避免靠未绑定 descriptor 表达状态）：

```glsl
// shaders/scene_renderer/scene.frag.glsl 新增（set 0/1 的 binding 不动；frame UBO 增 hasIBL 字段）
// set=0 frame UBO 增一个字段（与现有 SceneFrameUniforms 同一 UBO，扩 schema）：
//   int hasIBL;   // 0=常数项路径, 1=IBL 路径（renderer 写入）
layout(set = 2, binding = 0) uniform samplerCube irradianceMap;
layout(set = 2, binding = 1) uniform samplerCube prefilterMap;
layout(set = 2, binding = 2) uniform sampler2D   brdfLUT;
layout(set = 2, binding = 3) uniform EnvironmentParams {
    float maxPrefilterLod;
} env;
```

- **set=2 始终绑定（关键，P1-4）**：无论有无环境，draw 侧都绑定一个合法 set=2 bind group。有环境 → 真实 irradiance/prefilter/BRDF LUT；无环境 → **inert environment bind group**（1×1×6 黑 placeholder cube + 零 BRDF LUT）。shader 静态引用 set=2 时 descriptor 始终合法，状态由 `frame.hasIBL` 显式表达，不依赖"set=2 是否绑定"。
- `scene_preview_render_path.cpp:826-827` 的 `bindGroupLayouts` 数组从 2 扩到 3（frame, material, environment）。
- 新 `environmentBindGroupLayout`（类比 `frameBindGroupLayout` 创建路径，`:744-760`）+ inert bind group 资源（启动时建一次）。
- **D1(A) 分支实现**：`hasIBL` flag 由 renderer 根据 `RenderEnvironmentData.hasEnvironment` 写入 **set=0 frame UBO**。shader 显式分支：
  ```glsl
  vec3 ambient;
  if (frame.hasIBL == 1) {
      vec3 F = FresnelSchlick(max(dot(N, V), 0.0), f0);
      vec3 irradiance = texture(irradianceMap, N).rgb;
      vec3 kD = (1.0 - F) * (1.0 - metallic);
      vec3 diffuseIBL = irradiance * albedo * kD;
      vec3 prefilterColor = textureLod(prefilterMap, R, env.maxPrefilterLod * roughness).rgb;
      vec2 brdf = texture(brdfLUT, vec2(max(dot(N, V), 0.0), roughness)).rg;
      vec3 specularIBL = prefilterColor * (F * brdf.x + brdf.y);
      ambient = diffuseIBL + specularIBL;
  } else {
      ambient = albedo * frame.lightColorAmbient.xyz * frame.lightColorAmbient.w;
  }
  ```
  > 注：`frame.hasIBL == 0` 时 shader 仍"引用" set=2 的 sampler（GLSL 静态绑定），但因走 else 分支不实际采样；inert bind group 保证 descriptor 合法。这是"绑定但不消费"，非"未绑定"。
- **核心 BRDF 不动**：Cook-Torrance 直接光项（GGX/Smith/Fresnel-Schlick）原样保留，IBL 只替换 ambient 项。守宏观路线图 §2.2 单一 BRDF、§4 LightingEnvironment 接缝"材质侧稳定、环境侧扩展"。
- **无 EnvironmentComponent 时**：`frame.hasIBL=0` + set=2 绑 inert group，走常数项分支（D1(A)），现有观感不变。

#### 5.3.3 C 批验证

1. bake 卷积数学单元测试：已知 env cubemap → irradiance/prefilter 像素断言（如纯色 env → irradiance 等于该色 × π 倍数）。
2. BRDF LUT bake 单元测试：端点值断言（roughness=0 → scale≈1/bias≈0；roughness=1 → 符合 GGX 积分）。
3. `EnvironmentResource` round-trip 含 irradiance/prefilter 段。
4. **e2e（GPU，honest gate，P1-3）**：DamagedHelmet 在烘焙环境下：
   - IBL bind group（set 2）绑定非空，三个 sampler + UBO 全部有效（断言 `SetBindGroup(2, ...)` 返回 OK）
   - `frame.hasIBL==1`（断言 renderer 写入的 frame uniform 值）
   - skybox + scene 渲染帧成功提交，validation layer 零报错
   - **验收口径修正**：当前 public RHI **无 texture readback API**，因此**不**断言"金属区域像素亮度 delta > 阈值"或"采样返回预期颜色"——那需要 readback foundation（future-line 显式 TODO，见 foundation plan §F2）。证明 = IBL 资源绑定 + `hasIBL=1` + 命令路径成功 + 零 validation 报错。若未来要做像素 delta 验收，必须先落 readback/screenshot-capture 地基（独立 batch）。
5. 无 `EnvironmentComponent` 时 `frame.hasIBL==0` + set=2 绑 inert group，命令路径成功（回归保护）。
6. 防伪绿：环境资产 / BRDF LUT 缺失时显式失败，不 skip 当通过。

---

## 6. 职责边界与目录卫生

- 改动落在：`engine/resource/`（新资源类型 + 格式）、`engine/rendering/rhi/` + `vulkan/`（cube+mip+HDR）、`engine/rendering/scene_renderer/`（环境 bind group + 天空盒 pass）、`engine/scene/`（`EnvironmentComponent` + 系统）、`engine/application/`（render path pass 序列）、`tools/`（bake 工具）、`shaders/`（skybox shader + scene.frag IBL 分支）、`resources/`（BRDF LUT 资产）。
- **不碰**：核心 BRDF 公式、set 0/1 bind group、material 数据流、physics/scripting/networking/阴影/deferred/future-line。
- **不引入模型文件进 `engine/`**；BRDF LUT 是 baked 引擎资产进 `resources/engine/`（D2，非模型），通过新增的 `/engine` VFS mount + runtime 直接 `AssetRegistry::RegisterAsset` 注册（D2 身份链，不走 `.ductmanifest` JSON 装载，守 runtime/tool 边界）。测试 HDRI 走 `tests/data/` 既有抓取机制。
- bake 产物（`.ductenv`）写入测试/项目内容目录，不进 `engine/`。

---

## 7. 约束（AGENTS.md #3/#4，零捷径）

- 无路径哈希身份；`EnvironmentResource` 用稳定 GUID，`EnvironmentComponent` 用 typed `ResourceRef`；BRDF LUT 用 well-known stable `AssetId`（`kBrdfLutAssetId`）+ runtime 直接 `AssetRegistry::RegisterAsset` 注册（D2，不靠路径哈希/临时约定，不走 `.ductmanifest` JSON 装载）。
- 无静默 fallback 冒充正式设计：
  - 无 `EnvironmentComponent` → 显式 `frame.hasIBL=0` 常数项路径 + set=2 绑 inert group（D1(A)，文档化默认，非 fallback，非"未绑定 descriptor"）
  - \>1 active `EnvironmentComponent` → 显式错误，不静默选第一个（D3）
  - BRDF LUT / `/engine` mount 缺失 → 显式 `Result` 错误（D2）
  - bake 工具不支持某种 HDR 格式 → 显式 `Result` 错误
- 所有可失败操作返回 `Result<T>`。
- 单一 BRDF：Cook-Torrance 不动，IBL 只替换 ambient 项（守宏观路线图 §2.2）。
- bind group 接缝：set 0/1 不动，环境扩展落 set 2 且**始终绑定**（守宏观路线图 §4；不靠 set2 是否绑定表达状态）。
- **backend-neutral contract**：公共 RHI（Format/Validate/copy region）改动 backend-neutral，D3D12 显式 unsupported gate + 后续 parity batch，不泄露 Vulkan 私有概念（见 foundation plan §Backend Scope Matrix）。
- **验证诚实**：无 readback API 时不写 sample-back / 像素 delta 验收；honest gate = 创建/上传/绑定/命令路径证明 + 零 validation 报错。
- cube/mip 创建路径解除限制是**真实能力扩展**，不是 wrapper（AGENTS.md #8）。
- `EnvironmentComponent` 纯数据，无逻辑（AGENTS.md"components are pure data"）。
- bake 工具不泄漏 assimp/图像库类型进 `engine/`（类比 SP-A §3.6 API 边界）。

---

## 8. 完成后的诚实预期

- **SP-B 完成后**：场景有可见天空盒背景，不再纯色清屏。但 DamagedHelmet 金属仍偏暗偏平（无 IBL，常数环境项不变）——这是预期，不是 bug。
- **SP-C 完成后**：DamagedHelmet 金属显现环境反射、diffuse 有 irradiance 环境光，观感显著提升。但无阴影（方向光无 shadow map）、无 bloom/SSAO，是"广泛 PBR"路标，非现代 3A。
- **SP-B+C 完成后**：宏观路线图"广泛 PBR + 环境光照"路标达成。下一站是中期（阴影/forward+/后处理），future-line（RT/PT/Nanite）仍只占位。

---

## 9. 与宏观路线图接缝契约的对齐（自检）

| 宏观路线图接缝（§4） | 本 spec 如何守 |
|------|------|
| LightingEnvironment：常数项升级为 irradiance + 预过滤源 | U6：set=2 bind group（始终绑定，无环境时 inert group），`hasIBL` flag 放 set=0 frame UBO 显式分支，常数项作为 D1(A) 文档化默认保留 |
| FrameGraph pass 序列：加 pass 不改 pass 核心 | U7：skybox 作新 pass 插入；depth load op 交接是合法 pass 间调整（§5.2.4 显式声明） |
| 单一 BRDF：禁止第二套 | §5.3.2：核心 Cook-Torrance 不动，IBL 只替换 ambient |
| backend-neutral contract（03a） | U2a/U2b：公共 RHI（Format/Validate/copy region）改动 backend-neutral，D3D12 显式 unsupported gate + 后续 parity batch（见 foundation plan §Backend Scope Matrix） |
| RenderFeatureSet：现在不建 | 本批不引入特性开关系统；`hasIBL` 是运行时数据 flag，非集中特性描述 |

---

## 10. 执行命令（参考 SP-A spec §5.1）

构建/测试按 `AGENTS.md`「Build & Test Commands」一节的 watchdog 包裹 nmake/ctest 流程执行。GPU e2e 测试需开 GPU 测试 + 资产抓取 flag（类比 SP-A 的 `DUCT_FETCH_TEST_ASSETS=ON`）。非 GPU 单元测试（格式 round-trip、bake 数学、资源序列化、active-env 发现）必须在默认 `debug-no-benchmark` 流程内全绿。
