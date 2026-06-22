# Batch SP-A: 导入器材质链收口（Importer Material-Chain Closure）

> 类型：可执行 spec（`plans/`，完成后移入 `archive/`）。
> 立档日期：2026-06-20。
> 上位文档：`plans/rendering-evolution-macro-plan.md`（长线方向与拆解依据）。
> 当前真实实现基线：`architecture/CODEBASE_REALITY.md`。

---

## 1. 目标（一句话）

让一个真实 glTF/GLB 模型（DamagedHelmet）的**四张贴图 + 全部 PBR 因子**正确导入并在视口可见，把“白模”变成“真模”，端到端验证通过。

**非目标**：环境光照/IBL（SP-C）、天空盒（SP-B）、阴影、渲染器改动、新着色模型、大型场景。这些是后续切片或被冻结项。

---

## 2. 病根（基于代码，单点）

断点不在渲染器，在**导入器**：

- assimp 已读出四张贴图 URI 和金属/粗糙因子（`tools/asset_importer/assimp_mesh_import.cpp:386-435`），但 `BuildSidecarOutputs` **只消费 albedo**，丢弃其余三张 URI 和两个因子，材质构造写死 `metallic=0 / roughness=0.5 / emissive=0`（`tools/asset_importer/material_asset_output.cpp:261-345`）。
- manifest 资产分类只有 `AlbedoTexture`（`engine/resource/asset_manifest.h:15-25`）。
- DamagedHelmet 是 GLB、贴图内嵌，assimp 返回 `*N` 形式 URI，`ResolveTextureUriToFile` 明确拒绝 `*` 前缀（`material_asset_output.cpp:150-153`）→ **连 albedo 都没导进去 → 整模型走白色 fallback → 纯白**。

渲染器侧已就绪：四贴图槽 + 全因子已在 `scene_renderer.cpp:271-293`、`gpu_material_cache.cpp:111-163` 消费；着色器 `shaders/scene_renderer/scene.frag.glsl` 是完整 Cook-Torrance PBR。**不需要改渲染器。**

---

## 3. 工作项（收口，不发明新解析）

### 3.0 单一“贴图角色描述符表”（组织原则，先于一切具体改动）

GPT review 正确地列出了 ~6 处硬编码了 “albedo” 的站点：manifest `ManifestAssetKind`、`ManifestDependencyUsage`、asset DB 的 kind-name/parse、asset DB 的 subasset key、sidecar 文件名、色彩空间。**本批存在的根本原因，就是这四个贴图角色被零散硬编码。** 如果只是把这 6 处逐一手动扩成四份，就给未来加 occlusion/clearcoat 的人重新埋了同一个坑。

因此 SP-A 的**第一项工作**是在导入器内部建立**一张角色描述符表**（tool-owned，单一事实源），每个角色一行：

| 字段 | 含义 |
|------|------|
| `role` | 枚举：Albedo / Normal / MetallicRoughness / Emissive |
| `manifestKind` | 对应 `ManifestAssetKind` |
| `dependencyUsage` | 对应 `ManifestDependencyUsage` |
| `dbKindName` | asset DB 字符串名（如 `normal_texture`） |
| `subassetPrefix` | 稳定语义 subasset key 前缀（如 `normal`，组合成 `normal:0`） |
| `filenameSuffix` | sidecar 文件名后缀（如 `_normal`） |
| `colorSpace` | `SRGB`（albedo/emissive）/ `UNorm`（normal/mr） |
| `sourceUriField` | `MaterialSlotInfo` 中对应的 URI 字段访问 |

下面 3.1–3.6 的所有站点都**从各自 target 内的角色逻辑取值**，不各自硬编码 albedo 专属分支。新增一个角色 = 加一行 + 对应枚举值，而不是改 6 个文件。这是服务正确方向的目标性结构化（owner 已确认“方向对则重构也值得”），角色只有固定 4 个（由 glTF 规范界定），是相称的、非投机性的抽象。

> **ownership 边界（GPT P2a，关键，避免误读为跨 target 共享表）**：`duct_asset_importer_core` 依赖 `duct_resource` + `duct_asset_database`（`tools/asset_importer/CMakeLists.txt:24-28`），而 `duct_resource` 是 **runtime 库，不得依赖任何 tool**。因此**不存在一张跨 runtime/tool 的公共表**。职责三分：
> - `engine/resource`（runtime）：只 owns `ManifestAssetKind` / `ManifestDependencyUsage` 枚举、其 string/parse、type-hash、以及角色化的 manifest 校验。
> - `tools/asset_database`（tool）：owns DB kind 名、parse、稳定语义 subasset key。
> - `tools/asset_importer`（tool）：owns 那张“导入器角色描述符表”，**消费**前两者的 public API（枚举 + DB 名 + subasset key），再补自己的 sidecar 文件名后缀、色彩空间、URI 字段访问。
> 这张表只统一 importer target 内部如何消费这些枚举/键的逻辑，消除 importer 侧的 albedo 专属分支，不强行做跨 target 公共表。

> **稳定契约 vs v0 限制（必须分清，否则会误伤正确的 schema）**：本批要消除的是**纹理角色被 albedo 独占**这一 v0 限制，**不是**所有“按 kind 分支的代码”。以下是**当前 schema 的稳定契约，保留合规、不在消除范围**：
> - `ManifestAssetKind::Mesh` / `Material` 这两个非纹理 kind；
> - 字符串名 `"material"`、扩展名 `.ductmaterial`；
> - subasset key `material:<slot>`（已核实 `asset_database.cpp:188-189`），以及 `Mesh` 返回空 key（`:186-187`）。
> 要消除的 v0 限制**只**是：`ValidateAssetManifest` / `BuildImportManifest` / asset DB 里**纹理依赖只认 albedo**。SP-A 之后，不允许任何 “albedo 专属” 的纹理依赖/角色分支作为长期设计继续散落存在——纹理角色一律走四角色泛化路径；而 Mesh/Material 的稳定 kind 逻辑原样保留。

### 3.1 manifest 贴图角色扩展 + 角色化校验（`engine/resource/`）

- `ManifestAssetKind`：在 `AlbedoTexture` 之外增加 `NormalTexture`、`MetallicRoughnessTexture`、`EmissiveTexture`。
- `ManifestDependencyUsage`：在 `Albedo` 之外增加 `Normal`、`MetallicRoughness`、`Emissive`。
- 同步更新 `ParseManifestAssetKind` / `ManifestAssetKindName` / `ParseManifestDependencyUsage` 及反向名称函数，覆盖新枚举值。
- **角色化校验（GPT point 4，必做）**：`ValidateAssetManifest` 当前硬编码“dependency usage 必须是 `Albedo`、shape 必须是 Material→AlbedoTexture”（`engine/resource/asset_manifest.cpp:166-176`）。必须扩展为接受四种 usage，且校验 shape 为 Material→对应纹理 kind（如 `Normal` usage 要求 to-entry 是 `NormalTexture`）。`ResolveManifestAssetTypeHash`（若按 kind 分派）同步覆盖新 kind。
- 这是“贴图角色”的稳定身份分类（符合 AGENTS.md #4，不用路径哈希凑身份）。

### 3.2 导入器解码全部四张图 + sidecar 命名去撞车（`tools/asset_importer/material_asset_output.cpp`）

- 将现在只对 `albedoTextureUri` 执行的“解析 URI → 解码 → `WriteTextureToBytes` → `FindOrCreateAsset` + `RecordArtifact` → 加入 manifest + 依赖”流程，**重构为按 3.0 角色表循环**，覆盖四个角色。
- **sidecar 命名去撞车（GPT point 1，必做）**：当前 `MakeSidecarOutputPath` 只按 material slot 生成 `model_0.ducttexture`（`material_asset_output.cpp:221-235`）。四张纹理同属 slot 0 会产出**四个同名路径**，而 CLI 有唯一写入路径检查（`tools/asset_importer/main.cpp` 的 write-plan 唯一性校验）会直接拦截。**必须把 `MakeSidecarOutputPath` 增加角色维度**，按 3.0 表的 `filenameSuffix` 产出 `model_0_albedo.ducttexture` / `model_0_normal.ducttexture` / `model_0_metallic_roughness.ducttexture` / `model_0_emissive.ducttexture`。material sidecar 命名保持不变。
- 重构要点：单角色处理逻辑抽成一个以“角色描述符 + 源 URI”为参数的辅助函数，避免四份复制粘贴。
- 已读出的 `normalTextureUri / metallicRoughnessTextureUri / emissiveTextureUri`（在 `MaterialSlotInfo`）不再被丢弃。
- **明确不在范围**：`MaterialSlotInfo.occlusionTextureUri` 已被 assimp 读出，但引擎 `MaterialResource` / 着色器当前**没有 occlusion 槽**，本切片不接入它（接入需要同时改渲染器，超出 SP-A “不碰渲染器”边界）。保持读出但不消费，记为已知边界，非静默丢弃。
- **`BuildImportManifest` 角色化（GPT point 4）**：当前只构建 `albedoTextureBySlot` 并只挂 albedo 依赖（`material_asset_output.cpp:505-525`）。必须按角色为每个 slot 的每张纹理挂对应 usage 的依赖。

### 3.3 色彩空间正确（硬要求）

- albedo、emissive → `TextureFormat::R8G8B8A8_SRGB`。
- normal、metallic-roughness → 线性 `TextureFormat::R8G8B8A8_UNorm`。
- 依据：glTF 2.0 规范强制（base color/emissive 为 sRGB，normal/metallic-roughness 为线性数据）。色彩空间错误会导致金属/粗糙/法线全部计算错误。
- 已核实：`TextureFormat` 已提供 `R8G8B8A8_UNorm` 与 `R8G8B8A8_SRGB` 两个枚举值（`engine/resource/resource_types/texture_resource.h:14-18`，注意拼写是 `_UNorm` 不是 `_UNORM`）。当前 albedo 已硬编码走 `R8G8B8A8_SRGB`（`material_asset_output.cpp:292-294`）。本项要做的只是按角色选对色彩空间，**无需新增枚举**。

### 3.4 读取真实 PBR 因子（`assimp_mesh_import.cpp` + `mesh_import.h` + `material_asset_output.cpp`）

- 已核实：`MaterialSlotInfo`（`mesh_import.h:30-44`）当前**有** `metallicFactor / roughnessFactor / baseColorFactor`，但**没有** `emissiveFactor`、**没有** `normalScale` 字段。`ExtractMaterialSlotInfo` 相应地也未读这两项。所以这是**确定要补的工作，不是“若缺”**：
  1. 在 `MaterialSlotInfo` 新增 `std::array<float,3> emissiveFactor = {0,0,0}` 与 `float normalScale = 1.0f`。
  2. 在 `ExtractMaterialSlotInfo` 读取 `AI_MATKEY_COLOR_EMISSIVE` 与 glTF normal-texture scale（assimp 的 normal scale 读取键，实现时确认具体 `AI_MATKEY`），带与现有因子一致的非有限值防御 + warning。
- `material_asset_output.cpp` 材质构造改用这些真实因子，不再写死 `0.0f / 0.5f`（当前 `metallic=0/roughness=0.5/emissive=(0,0,0)`，连已读出的 `metallicFactor/roughnessFactor` 都没用上）。
- **行为变化告知（不是 bug，须记录）**：glTF 规范对 metallic/roughness 的默认值是 **1.0 / 1.0**，而当前代码硬编码 **0.0 / 0.5**。接上真实因子后，未显式声明因子的 glTF 材质其金属/粗糙观感会改变——这是**变得更正确**（符合规范），但要明确记录，避免后续被误判为回归。assimp 侧 `MaterialSlotInfo` 的默认值（`metallicFactor=1.0/roughnessFactor=1.0`，见 `mesh_import.h:39-40`）已与规范一致。

### 3.5 asset database 角色化（`tools/asset_database/asset_database.cpp`，GPT point 2，必做）

- 已核实：asset DB 硬编码了 albedo 专属逻辑——`ParseAssetDatabaseKind` 只认 `"albedo_texture"`（`asset_database.cpp:150-165`）、`AssetDatabaseKindName` 只映射 `AlbedoTexture`（`:168-178`）、`SemanticSubassetKey` 只处理 `AlbedoTexture`（`:183-195`）。
- 三者都必须按 3.0 角色表扩展到四个角色。**subasset key 必须是稳定语义**（如 `normal:0`、`metallic_roughness:0`），绝不能靠输出路径或文件名凑身份（AGENTS.md #4）。
- 同步更新 asset DB 的 round-trip 测试（JSON 读写 `:753`、`:817` 路径）覆盖新 kind；同步 `architecture/**/06a-asset-identity-database.md` / `06b` 文档中“当前 kind 范围 mesh/material/albedo”的描述。

### 3.6 GLB 内嵌贴图提取（本切片真正的工程量）

- assimp 通过 `aiScene::mTextures[]` 与 `aiScene::GetEmbeddedTexture(uri)` 暴露内嵌纹理；`*N` 形式 URI 指向 `mTextures[N]`。
- **API 边界（GPT point 3，必做）**：`BuildSidecarOutputs` 当前只拿到 `MeshImportResult`，**没有 `aiScene`**，且 `MaterialSlotInfo` 只存 URI 字符串（`mesh_import.h:33-40`）。**绝不能把 Assimp 类型泄漏到 `tools/asset_importer` 的公共 header**。正确做法：在 assimp importer 内部（`assimp_mesh_import.cpp`，已 include assimp）把内嵌纹理转成 **tool-owned payload**，例如 `EmbeddedTextureSource { std::string uri; std::vector<std::byte> compressedBytes; /* 或 */ rawBGRA + width + height; std::string formatHint; }`，挂进 `MeshImportResult`（新增字段）。sidecar builder 只消费这个 tool-owned 结构，不见 assimp。
- 内嵌纹理两种形态：**已压缩**（`mHeight == 0`，`pcData` 为 PNG/JPEG 字节流，`achFormatHint` 给格式）或**未压缩 BGRA**（`mHeight != 0`）。importer 提取时分别填 payload。
- **decode 复用（我的补充 C，必做）**：`texture_decode.h/.cpp` 新增“从内存字节解码到 RGBA8”的入口（如包装 `stbi_load_from_memory`），且**必须复用与 `DecodeImageFileToRgba8` 相同的底层解码器**，保证文件来源与内嵌来源在格式支持上不会分叉。未压缩 BGRA payload 走显式 BGRA→RGBA8 转换路径。
- 替换当前对 `*` / `data:` 一律拒绝的行为：`*N` 改为走内嵌提取路径；`data:` 在本切片可继续显式拒绝（DamagedHelmet 不需要它），但要在 spec 记明这是已知边界，非静默 fallback。
- URI 解析重构（owner 已确认“方向对则重构也值得”）：**不在** `ResolveTextureUriToFile`（专为磁盘文件 + 路径安全校验而建）上硬塞内嵌分支。改为引入一个干净的“纹理源解析”步骤——输入是 tool-owned 来源（内嵌 payload 或经安全校验的磁盘路径），输出统一的原始 RGBA8 字节，两条来源汇入同一 decode 路径。磁盘安全校验与内嵌提取各自单一职责，不互相污染。这是服务正确方向的目标性重构，不是顺手扩散改动。

---

## 4. 职责边界与目录卫生

- 改动仅落在 `tools/asset_importer/` 与 `engine/resource/`（manifest 类型 + 可能的 TextureFormat/因子读取）。
- **不碰** `engine/rendering/`、着色器、engine 核心。
- **不引入任何模型/贴图文件进 `engine/`**；测试资产走既有 `tests/data/fetch_gltf_samples.py`（DamagedHelmet 已在 `tests/data/gltf_samples_manifest.json`）。
- 导入产物（`.ductmesh` / `.ducttexture` / `.ductmaterial` / `.ductmanifest`）写入测试/项目内容目录，不进 `engine/`。

---

## 5. 验证（“做完了”的客观标准）

扩展已有的真实模型 e2e（`tests/integration/rendering/`，当前 `test_gpu_real_model_e2e` 只验证几何），新增断言：

1. DamagedHelmet 导入产出四张 `.ducttexture`，文件名按角色区分（`*_albedo` / `*_normal` / `*_metallic_roughness` / `*_emissive`），manifest 含四条对应 `ManifestAssetKind` 记录与四条角色化 `ManifestDependencyUsage` 依赖。
2. 四张贴图色彩空间正确：albedo/emissive 为 `R8G8B8A8_SRGB`，normal/metallic-roughness 为 `R8G8B8A8_UNorm`。
3. 材质的 `MaterialTextureSlots` 四个 `ResourceRef` 全部非空（当前 normal/mr/emissive 恒空）。
4. **专用 synthetic fixture 做精确因子断言（GPT point 5）**：DamagedHelmet 负责真实链路，但它的某些因子可能恰好等于默认值（如 `normalScale=1`），无法证明“真读到了”。因此新增一个小型 synthetic glTF/GLB fixture，把 `metallicFactor / roughnessFactor / emissiveFactor / normalScale` **全设为非默认值**（如 `0.3 / 0.7 / (0.1,0.2,0.3) / 2.0`），断言导入产出的 `MaterialResource` 精确等于这些值。fixture 走 `tests/data/` 既有机制或测试内生成，不进 `engine/`。
5. asset DB round-trip：四个角色 kind 的 parse/name/subasset-key 正确往返；subasset key 为稳定语义（`normal:0` 等），非路径派生。
6. 端到端链路绿：importer → `.ductmesh` + 四 `.ducttexture` + `.ductmaterial` → manifest（角色化校验通过）→ ResourceRegistry → GPU mesh/texture/material cache → draw command 生成。
7. 内嵌贴图提取单元测试：`*N` URI 能从 GLB 取出（压缩与未压缩两种形态各一）并解码为正确尺寸 RGBA8；data: URI 显式返回错误（非静默）。
8. **embedded artifact 身份单元测试（呼应 3.6 的 hash 规则）**：同一 GLB 的同一内嵌纹理两次导入产出**相同** `ArtifactId`；改动 embedded 原始字节后 `ArtifactId` **改变**；证明身份来自 embedded 源内容而非输出路径/bytes。

### 5.1 精确执行命令（GPT P2b，可执行闭环）

默认 CTest preset **不会**证明真链路：`duct_test_gpu_real_model_e2e` 带 `gpu;window;importer` 标签且默认 `DISABLED`（`tests/integration/rendering/CMakeLists.txt:158-178`），样本资产默认不下载（`tests/data/CMakeLists.txt:1`，`DUCT_FETCH_TEST_ASSETS=OFF`）。

- **GPU 真链路（证明白模→真模）**：配置时开 GPU 测试 + `DUCT_FETCH_TEST_ASSETS=ON` → 构建 `duct_fetch_gltf_samples` 下载 DamagedHelmet → 构建 e2e target → 跑 `ctest ... -R duct_test_gpu_real_model_e2e`。具体 preset/flag 名实现时按 `CMakePresets.json` 现状确认。
- **防伪绿（我的补充）**：该 e2e 注释明确“资产缺失时运行期 clean skip”（`CMakeLists.txt:156-157`）——即**无资产时它会“跳过=通过”，是伪绿**。因此测试必须在资产存在时**断言真链路确实执行了**（断言四张纹理/材质产物存在并被消费），不能让 skip 路径被当作通过；若意图跑真链路却发生 skip，应判为失败或显式报告未验证。
- **非 GPU 必跑（无需显卡/窗口，CI 友好）**：manifest 角色化校验、resource 纹理/材质 round-trip、asset DB kind/subasset round-trip、importer 单元测试（内嵌提取 + 因子 synthetic fixture）这些 targeted test 必须在默认 `debug-no-benchmark` 流程内全绿，作为不依赖 GPU 的回归闭环。

构建/测试按 `AGENTS.md`「Build & Test Commands」一节的 watchdog 包裹 nmake/ctest 流程执行（见 `AGENTS.md` 第 83-115 行；Windows 本地用 pwsh 7 调用 `run_with_watchdog.ps1`）。

---

## 6. 约束（AGENTS.md #3/#4，零捷径）

- 无路径哈希身份；贴图角色用正规枚举分类。
- 无静默 fallback 冒充正式设计：`data:` URI 等未支持项必须显式返回 `Result` 错误，并在 spec 标记为已知边界。
- 无 demo 资产进 `engine/`。
- 所有可失败操作返回 `Result<T>`。
- 色彩空间区分不是可选优化，是正确性硬要求。
- 贴图角色的所有派生信息（manifest kind、依赖 usage、DB 名、subasset key、文件名后缀、色彩空间）统一从 3.0 角色描述符表取值，禁止在各站点重新硬编码角色分支。
- metallic/roughness 默认值随接真实因子从 `0.0/0.5` 变为规范的 `1.0/1.0` 属预期行为变化，须在提交信息/测试注释中点明，非回归。

---

## 7. 完成后的诚实预期

模型显现法线细节、正确金属/粗糙分布、自发光发亮——相比纯白是巨大提升。但大面积金属在无环境反射时仍偏暗偏平，**这是“方向光 + 无环境”的物理正确结果，不是 bug**，正是后续 SP-C（IBL）的动机。SP-A 不追求“金属好看”，只追求“四贴图 + 全因子正确进管线”。

---

## 8. 落地后的文档维护

- 若 `ManifestAssetKind` / `ManifestDependencyUsage` 或导入产物契约变化，按 `AGENTS.md` archmap 流程更新相关 `architecture/**` front-matter 并重生成 MAP.md 等（如适用）。
- 本 spec 完成后移入 `docs/archive/`（按来源分子目录，如 `archive/rendering-content/`）。
