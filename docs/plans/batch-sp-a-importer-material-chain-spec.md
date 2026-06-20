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

### 3.1 manifest 贴图角色扩展（`engine/resource/`）

- `ManifestAssetKind`：在 `AlbedoTexture` 之外增加 `NormalTexture`、`MetallicRoughnessTexture`、`EmissiveTexture`。
- `ManifestDependencyUsage`：在 `Albedo` 之外增加 `Normal`、`MetallicRoughness`、`Emissive`。
- 同步更新 `ParseManifestAssetKind` / `ManifestAssetKindName` / `ParseManifestDependencyUsage` 及其反向名称函数，覆盖新枚举值。
- 这是“贴图角色”的稳定身份分类（符合 AGENTS.md #4，不用路径哈希凑身份）。

### 3.2 导入器解码全部四张图（`tools/asset_importer/material_asset_output.cpp`）

- 将现在只对 `albedoTextureUri` 执行的“解析 URI → `DecodeImageFileToRgba8` → `WriteTextureToBytes` → `FindOrCreateAsset` + `RecordArtifact` → 加入 manifest + 依赖”流程，**重构为按角色循环**，覆盖 albedo / normal / metallic-roughness / emissive 四个角色。
- 重构要点：把单角色处理逻辑抽成一个以“角色 + 源 URI + 目标 ManifestAssetKind + 色彩空间 + ManifestDependencyUsage”为参数的辅助函数，避免四份复制粘贴（保持文件聚焦，符合“单元小而清晰”原则）。
- 已读出的 `normalTextureUri / metallicRoughnessTextureUri / emissiveTextureUri`（在 `MaterialSlotInfo`）不再被丢弃。
- **明确不在范围**：`MaterialSlotInfo.occlusionTextureUri` 已被 assimp 读出，但引擎 `MaterialResource` / 着色器当前**没有 occlusion 槽**，本切片不接入它（接入需要同时改渲染器，超出 SP-A “不碰渲染器”边界）。保持读出但不消费，记为已知边界，非静默丢弃。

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

### 3.5 GLB 内嵌贴图提取（本切片真正的工程量）

- assimp 通过 `aiScene::mTextures[]` 与 `aiScene::GetEmbeddedTexture(uri)` 暴露内嵌纹理；`*N` 形式 URI 指向 `mTextures[N]`。
- 内嵌纹理可能是**已压缩格式**（`mHeight == 0`，`pcData` 为 PNG/JPEG 字节流，`achFormatHint` 给格式）或**未压缩 BGRA**（`mHeight != 0`）。需分别处理：压缩流走 `DecodeImageFileToRgba8` 的等价“从内存解码”路径，未压缩走直接拷贝/转换。
- 因此 `texture_decode.h/.cpp` 需新增“从内存字节解码到 RGBA8”的入口（现有只有 `DecodeImageFileToRgba8(path)`）。
- 替换当前对 `*` / `data:` 一律拒绝的行为：`*N` 改为走内嵌提取路径；`data:` 在本切片可继续显式拒绝（DamagedHelmet 不需要它），但要在 spec 记明这是已知边界，非静默 fallback。
- URI 解析入口需要从 `ResolveTextureUriToFile`（只处理磁盘文件）扩展为先判别“内嵌 vs 磁盘”，再分派；内嵌路径不经过文件系统校验。

---

## 4. 职责边界与目录卫生

- 改动仅落在 `tools/asset_importer/` 与 `engine/resource/`（manifest 类型 + 可能的 TextureFormat/因子读取）。
- **不碰** `engine/rendering/`、着色器、engine 核心。
- **不引入任何模型/贴图文件进 `engine/`**；测试资产走既有 `tests/data/fetch_gltf_samples.py`（DamagedHelmet 已在 `tests/data/gltf_samples_manifest.json`）。
- 导入产物（`.ductmesh` / `.ducttexture` / `.ductmaterial` / `.ductmanifest`）写入测试/项目内容目录，不进 `engine/`。

---

## 5. 验证（“做完了”的客观标准）

扩展已有的真实模型 e2e（`tests/integration/rendering/`，当前 `test_gpu_real_model_e2e` 只验证几何），新增断言：

1. DamagedHelmet 导入产出四张 `.ducttexture`（albedo/normal/metallic-roughness/emissive 各一），manifest 含四条对应 `ManifestAssetKind` 记录与四条 `ManifestDependencyUsage` 依赖。
2. 四张贴图色彩空间正确：albedo/emissive 为 `R8G8B8A8_SRGB`，normal/metallic-roughness 为 `R8G8B8A8_UNORM`。
3. 材质的 `MaterialTextureSlots` 四个 `ResourceRef` 全部非空（当前 normal/mr/emissive 恒空）。
4. `metallicFactor / roughnessFactor / emissiveFactor / normalScale` 从 glTF 正确读出，非写死默认。
5. 端到端链路绿：importer → `.ductmesh` + 四 `.ducttexture` + `.ductmaterial` → manifest → ResourceRegistry → GPU mesh/texture/material cache → draw command 生成。
6. 内嵌贴图提取单元测试：`*N` URI 能从 GLB 取出并解码为正确尺寸 RGBA8。

构建/测试按 `AGENTS.md` 的 watchdog 包裹的 nmake/ctest 流程执行（owner 偏好 pwsh 7 调用，见记忆 [[build-watchdog-needs-pwsh7]]）。

---

## 6. 约束（AGENTS.md #3/#4，零捷径）

- 无路径哈希身份；贴图角色用正规枚举分类。
- 无静默 fallback 冒充正式设计：`data:` URI 等未支持项必须显式返回 `Result` 错误，并在 spec 标记为已知边界。
- 无 demo 资产进 `engine/`。
- 所有可失败操作返回 `Result<T>`。
- 色彩空间区分不是可选优化，是正确性硬要求。

---

## 7. 完成后的诚实预期

模型显现法线细节、正确金属/粗糙分布、自发光发亮——相比纯白是巨大提升。但大面积金属在无环境反射时仍偏暗偏平，**这是“方向光 + 无环境”的物理正确结果，不是 bug**，正是后续 SP-C（IBL）的动机。SP-A 不追求“金属好看”，只追求“四贴图 + 全因子正确进管线”。

---

## 8. 落地后的文档维护

- 若 `ManifestAssetKind` / `ManifestDependencyUsage` 或导入产物契约变化，按 `AGENTS.md` archmap 流程更新相关 `architecture/**` front-matter 并重生成 MAP.md 等（如适用）。
- 本 spec 完成后移入 `docs/archive/`（按来源分子目录，如 `archive/rendering-content/`）。
