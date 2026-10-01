# RF-12 Render Asset Cook / Pack 执行合同

> Status: future capability specification；shipping cook/pack 需用户另行启动，不属于本轮架构纠正。
> Baseline: `80faeb6845f6cf4deee0902aab6baedbc3890140`。
> Authority: [ADR-0004](../adr/0004-asset-publication-and-render-resolution-boundaries.md)。
> Entry: [Rendering](../reference/rendering/rendering-verification-contract.md)；
> Shared prerequisite: Asset Browser 的导入与重导入换绑已落地，见 [ADR-0004](../adr/0004-asset-publication-and-render-resolution-boundaries.md)。

> 本轮执行 RA-0～RA-7，见上述 Rendering 入口。本文保留未来能力合同；开工前按迁移后的代码重基，
> 不重复创建已有资产/资源服务，也不把本文作为本轮实现或验收前置。

## 1. 前置与范围

前置是共享源身份、完整导入依赖、可恢复 artifact publication，不是 Asset Browser UI 完成。
这些能力可由 AB-2 先交付，或作为同一共用工具 slice 交付；两条路线不得各建一套。

当前 importer/dev manifest 是合法开发路径，但不是 shipping pack。RF-12 负责从已验证 import
records 生成确定性 cook/pack，并使 shipping runtime 无 importer/database/JSON/Assimp 依赖地加载。
不以未来完整 RenderStackResolver、TAA、GI 或 Mesh Shader 为前置。

## 2. 当前事实与复用位置

复用 `tools/asset_database/**`、`tools/asset_importer/**`、`tools/asset_manifest_io/**`、
`engine/resource/**`、`engine/rendering/render_assets/**`、ShaderLibrary/package/reflection。
当前源 AssetId 来自 `.ductmeta`；artifact identity 已独立；shipping mount 仍需本批真实闭合。

当前 schema 3 的单 latest-output 记录并不自动等价于多目标/多版本 artifact catalog。
如需扩展，用明确工具迁移；不保留 runtime 双读，不造平行 identity index。

## 3. 身份与键

| 项 | 合同 |
|---|---|
| AssetId | source/subasset 稳定身份；move/rename 不变 |
| ArtifactId | 指定构建输入与目标的产物身份；内容/依赖/版本变化可改变 |
| Build compatibility signature | 实际 pipeline/material/shader/技术版本与目标 variant 集的确定性签名 |
| Runtime resolution fingerprint | 当前设备从可用 variants 作出的选择；诊断用，不反向驱动 cook |
| Path | source locator 或 immutable artifact locator；不是身份 |
| Resource/RHI/GPU slot | 运行时绑定；不可作为持久身份 |

初期以现有实际合同计算兼容签名，不预造 RenderStackAssetId、未实现 semantic version 清单或
虚假的 ResolvedRenderStackHash。真实 RenderStack asset 出现后复用 AssetId，并将其相关结构输入
纳入构建签名；不会改变源资产身份权威。

Key 必须覆盖实际读取的源依赖闭包、importer/compiler/tool 版本、设置、schema、目标平台和相关
variant 约束。不能只 hash 根 glTF、只看 mtime 或把机器路径纳入 identity。

分区原则：mesh 不因普通 Look 数值变化重建；材质依赖相关 model/layout；Shader 依赖源/include/
compiler/variant；environment 依赖源与 bake 参数；pack manifest 引用已验证 artifact。
更改外部纹理应只失效真实依赖链。DB revision 用于 UI 新鲜度，不应成为所有构建键的全局盐。

## 4. 实施步骤

### RF-12A 构建记录与候选产物

输入是已验证的 source/subasset、依赖指纹和导入结果。定义窄的 cook record、兼容记录、失败记录
与 provenance；复用既有字段，只有真实消费才加新 schema 字段。

先在 staging 中生成候选 mesh/material/texture/shader/environment 输出，校验类型、schema、
依赖 AssetId/ArtifactId、目标平台、hash。缺失 Shader variant 返回定位信息，不自动换模型。

### RF-12B Pack 与发布

定义 versioned pack manifest、bundle/chunk 范围、校验和与 mount record。源路径仅作 provenance。
同一 revision 的 manifest 与产物集合必须一致；先完成验证，再经共用发布事务切换可用 revision。
中断不能覆盖 last-known-good；回滚与提交后恢复各自幂等，不通过删除旧文件赌第二次 rename。

### RF-12C Shipping loader 与真实内容 gate

runtime 只消费 runtime schema、VFS/解压、AssetRegistry/ResourceRegistry。
在资产服务边界把已发布 records 转成 runtime mapping，不将 tool DB/JSON parser 带进 shipping。

用真实项目内容走 source→import→cook→pack→mount→load→residency→当前 pipeline。
环境与独立 BRDF LUT 均由正式映射解析；内置 `/engine` 资源可以作为明确包内容，但硬编码路径
不是证明 project cook 正确的替代品。禁止为了测试成功临时合成默认天空或材质。

## 5. 原子性与 live resource 边界

复用 AB-2 的 writer lock、dependency fingerprint、staging、journal、epoch/freshness 检查。
不可变 artifact locator 避免 ResourceRegistry 的 path cache 误读新旧 bytes。
磁盘发布不自动强制已加载 Scene 换版本；live rebind 另有 CPU/GPU retirement 合同。

## 6. 测试与验收

必须覆盖：确定性；source 移动 ID 不变；外部依赖变化；同源多目标输出；设置/tool/schema 变化；
look-only 不重建无关 mesh；cache 损坏；中途写失败；旧集合保活；错误 platform/variant；
path/handle 被当 identity 的拒绝；shipping target 无工具链接；独立环境/LUT 依赖；真实内容闭环。

现有工具 tests 复用并扩展；cook/pack、runtime loader、真实 GPU gate 按真实实现注册。
逐组证明 CTest case 存在，再运行；共用 [Rendering 验证合同](../reference/rendering/rendering-verification-contract.md#1-验证范围与测试目标)
的命令与 strict GPU gate。不建空目标满足名称，不用 dev manifest 测试代替 shipping loader。

完成标准：全部 scope 的 records、发布、mount 和真实内容证据闭合；旧 schema 只在工具中迁移；
没有第二 DB、隐藏 fallback 或 runtime resolver/cook 依赖循环。RF-12A/B 单独完成不表示 RF-12C 通过。
