# Asset Browser / Rendering 联合审查记录

审查基线：`80faeb6845f6cf4deee0902aab6baedbc3890140`。资料复核日期：2026-09-05。
性质：源码路径与文档的静态审查；本次交付是文档和目标 SVG，不包含业务代码修复或 GPU 验证。

> 当前执行范围见 [Rendering 架构纠正计划](../../plans/render-stack-architecture-convergence-plan.md)。
> 2026-09-07 用户已明确本轮只迁移现有实现；下表“先执行”与功能批次处置保留为本次历史审查记录，
> 不作为当前开工指令。当前入口为 RA-0～RA-7，新增算法以后另行启动。

## 1. 两个执行入口

| 任务 | 入口 | 先执行 |
|---|---|---|
| Asset Browser | [产品闭环计划](../../plans/asset-browser-product-closure-plan.md) | AB-1 只读目录与真实状态 |
| Rendering | [架构与分阶段执行计划](../../plans/render-stack-architecture-convergence-plan.md) | R-1 / RF-13A 最小 PostChain |

[ADR-0004](../../adr/0004-asset-publication-and-render-resolution-boundaries.md) 对旧 ADR-0003 的
局部过宽表述作正式澄清；不编辑已经 accepted 的历史记录。两项工作共用资产发布合同，不要求
Browser 等待全部 Renderer，也不把 shipping pack、完整 resolver 或 Mesh Shader 设为第一步前置。

## 2. 发现、影响与处置

以下“处置”均指已写入计划的要求。底层实现仍需执行相应 slice，不能据此把 status 标为完成。

| ID | 证据 / 问题 | 修订后的落地要求 |
|---|---|---|
| A1 | `editor_asset_browser_projector.*` 是文件扫描投影，string stableId 不是 source AssetId | 同一项目资产服务投影；未登记文件保留 locator/Untracked，不用路径造 GUID |
| A2 | `DispatchEditorAssetBrowserIntents` 的 Import/Create 分支只验证 capability | 开启功能前接真实命令、任务与结果，禁止按钮假成功 |
| A3 | `AssetDatabaseEntry` / `ValidateEntries` 要求有效 artifact/profile/output | 源状态与最近产物分开；AB-1 可只读组合现有记录，不靠空 artifact 表示未导入 |
| A4 | `asset_database.cpp::WriteFileBytes` 在 rename 失败后删除目标重试，使用固定临时名 | 写入 slice 先修安全替换、项目 writer 所有权、journal 和恢复；这是静态风险，未做故障复现 |
| A5 | `SemanticSubassetKey` 用 material/texture slot 生成 key | reimport 验证稳定映射；无法证明数组重排后的身份时 NeedsRemap，不静默改引用 |
| A6 | glTF 源可以引用外部依赖；现有 UI 不拥有完整导入事务 | 依赖闭包纳入指纹/复制/失效；不能根文件没变就认为无需重导入 |
| A7 | `ResourceRegistry::Load` 按路径复用对象，且是单线程 owner | Imported 与 active resource revision 分开；不可变 artifact、owner-thread 发布、显式 ReloadRequired |
| A8 | 文件操作与 Scene command 的生命周期不同 | 源+sidecar+DB+受支持 URI 事务；未知依赖不当作无引用；先恢复能力再开放删除 |
| A9 | `CreateMeshEntityCommand` 已消费 AssetId，但没有证据表明完整 Prefab/material-editor 已闭合 | 复用 Scene coordinator；先支持真实 mesh/material 粒度，未实现类型显式 unavailable |
| R1 | 原宏观计划把配置→RenderScene→View 画成单一流水线 | Scene、View、已解析政策是 Pipeline 的独立输入 |
| R2 | RF-12 要求未来 resolved hash，RF-13 又依赖全部 RF-12 | 分 build/cook 签名、create-time 政策和 frame bindings；最小 PostChain 不等 shipping pack |
| R3 | “FrameGraph 是所有 GPU lifetime owner”过宽 | 图内读写/barrier/transient 与 persistent resource owners/GPU retirement 分开，保留 ADR-0002 |
| R4 | “共享 HiZ/TLAS/history 一份”缺作用域 | scene/view/extent/config 兼容才共用，不全局 singleton |
| R5 | GI/reflection contribution 容易被理解成简单颜色相加 | 明确光照物理量、覆盖/残差/权重，probe 查询不强制全屏纹理 |
| R6 | Skinned/Terrain/MeshShader 被列为同级互斥 technique | producer、deformation、submission 三轴；仅实现需要的组合 |
| R7 | selected visible draw list 不足以生成遮挡描边 | coverage 请求不能简单继承 opaque 可见列表；各 pass 的变形与 alpha 一致 |
| R8 | history 首帧/resize 被笼统写成 invalid=fail | 合法初始化/失效与缺必需 motion/depth 区分；只提交成功版本进入 history |
| R9 | RF-14 把 BRDF LUT 写为 `.ductenv` 内嵌并引用旧 cache owner | `EnvironmentResourceDesc` 只有三组 cubemap payload；LUT 独立，不复活旧 owner |
| R10 | 全部公开接口必须等所有高级实现，工具诊断又排到 RF-17 之后 | 窄接口按领域实证；完整 SDK 延后，diagnostics 随对应功能进入 |
| T1 | 候选 test target 与已存在目标混写；`$` 锚点可能漏掉 `target::case` | 当前 CMake + CTest JSON 发现，逐组非零检查，`^target(::|$)`；不创建空 target 充数 |

## 3. 核对的主要源码与文档

源码均按上述提交读取，不以较旧 search index 的摘要替代当前内容：

- `editor-app/app/product/projection/editor_asset_browser_projector.h/.cpp`
- `editor-app/app/product/dispatch/editor_asset_browser_intent_dispatcher.cpp`
- `engine/ui/editor_surfaces/editor_asset_browser_model.h`
- `tools/asset_database/asset_database.h/.cpp`
- `engine/resource/asset_registry.h`、`engine/resource/resource_registry.h`
- `engine/resource/resource_types/environment_resource.h`
- `engine/rendering/render_core/render_pipeline.h` 及已核对的 runtime/pipeline/overlay 路径
- `engine/ui/editor_documents/create_mesh_entity_command.*`
- `tests/unit/tools/CMakeLists.txt`
- `AGENTS.md`、project overrides、docs 治理规则、reality/status、ADR-0002/0003、Rendering 宏观计划、RF-12～18

Asset Browser 当前的架构说明散布在 UI/project projection 与资产数据库文档中；本次检查的 active
plans 没有独立的 Browser 产品闭环入口，因此新增该入口而不制造第二个同名计划。

## 4. 成熟引擎资料复核

只使用官方文档作为参考，具体 Duct 边界仍以仓库代码和 ADR 为准。

| 官方资料 | 支持的判断 | 不据此作出的推论 |
|---|---|---|
| [Unity 6 Asset metadata](https://docs.unity3d.com/6000.0/Documentation/Manual/AssetMetadata.html) | ID、导入设置和伴随 metadata，改名移动时保持关联 | 不照搬 Unity 的自动建 meta、每目录 GUID 或整个 Editor 工作流 |
| [Unity 6 Refreshing the Asset Database](https://docs.unity3d.com/6000.0/Documentation/Manual/AssetDatabaseRefreshing.html) | 变更扫描、依赖、导入与刷新是受管理的流程 | 不声称 Duct 已有并行导入器、事务发布或 watcher |
| [O3DE Atom RPI system](https://www.docs.o3de.org/docs/atom-guide/dev-guide/rpi/rpi-system/) | Scene、View、Pipeline、Feature Processor 分工，一 Scene 可被多 Pipeline 消费 | 不复制庞大 Pass 对象树或按每个框新建类 |
| [Unreal Render Dependency Graph](https://dev.epicgames.com/documentation/en-us/unreal-engine/render-dependency-graph-in-unreal-engine) | External resources 可跨图，register/extract 与 transient graph 生命周期不同 | 不把所有持久 GPU 对象都交给图销毁；不假设 Duct 已有全部 RDG 能力 |
| [Godot ResourceUID](https://docs.godotengine.org/en/stable/classes/class_resourceuid.html) | 文件 move/rename 与稳定资源引用分离 | 不用 Godot API 替换 Duct 现有 AssetId/ArtifactId 模型 |

结论不是“所有引擎都采用同一种架构”，而是身份、作用域、数据依赖、图内/跨帧生命周期均须显式。
视觉多样性是支持多材质/Shader/光照/色彩策略与美术内容的结果，不由一个 Profile 名称保证。

## 5. 验证范围

本次在本地执行 Markdown UTF-8、末尾换行、trailing whitespace、代码围栏、内部链接及锚点检查；
检查分阶段依赖无环。两份 SVG 做 XML/ID 引用校验、文字宽度边界检查与 CairoSVG PNG 渲染，并分别
人工查看整体布局。远端发布后核对文件 blob SHA 与本地内容一致；提交说明记录实际结果。

未执行引擎编译、CTest、GPU gate、archmap 或真实性能测试；本环境没有完整项目构建树和项目 GPU
验证环境。文档列出的命令是后续执行门槛，不是本次已通过的记录。引用资料也不替代仓库 GPU 证据。

此次差异限定在 plans、一个新增 ADR 和 reference；不修改 C++、Shader、CMake、历史 ADR、模块
front-matter 或生成 archmap。以后实际实现改变模块依赖时仍必须执行正常架构检查/生成流程。
