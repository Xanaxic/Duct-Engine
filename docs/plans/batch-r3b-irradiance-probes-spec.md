# R3b 光照探针（Irradiance Volume）实施规格

状态（2026-10-22）：片 1 已验收并提交 `d81ab8a6`；片 2 已实现，构建及相关自动回归通过，未提交，等待用户验收；未开始片 3。
修订（2026-10-22）：RHI 不支持深度→buffer 拷贝，不为 R3b 扩展；改由颜色 alpha 携带距离。

## 0. 前置与边界
- 开工前核对 main 已包含 include-boundary 修复与 gap-closure slice 6（GPU BC6H）提交；任一缺失则停止并报告。
- 依据：docs/plans/batch-r3-indirect-lighting-spec.md（D04/D05/D12/D13/D15）、docs/plans/batch-r3b-irradiance-probes-research.md（§2–§7）、docs/reference/editor-ui/scene-tool-panels.md（反射探针 UI 合同）。
- 下列 §1 裁定就是本批合同，覆盖研究文档 §7 的 R3b-Q01…Q12。先把 §1 原样写入新文件 docs/plans/batch-r3b-irradiance-probes-spec.md，并在研究文档 §7 每个问题后标注“已裁定→spec §x”，然后再写代码。
- 本批不做：Embree（D06/B03）、dirty-probe 局部重烘、probe 位置重定位（relocation）、多体积混合、体积边界淡出、texture array、MRT、BC6H 压缩 GI 数据、scrolling/相机锚定 grid。

## 1. 裁定（你不能改）

### 1.1 算法（Q01/Q02/Q03/Q12）
- 方案 A：复用 HdrCubeCapture 光栅 cube 捕获，跨轮反馈 E^k = S + T(E^(k-1))。每一轮所有 probe 采完后才切换到新 E；轮内只读上一轮 E。
- 第 1 轮体积内的间接 diffuse 设为 0，不用全局 irradiance 代替。天空作为捕获背景直接进入 radiance，太阳与其他直接光照照常进入 S，不额外缩放（Q12：能量只来自正常渲染，不加系数）。
- GI 捕获模式（只用于 GI 捕获，不影响反射捕获和主视口）：
  - cull none。GI 捕获变体的颜色目标仍是现有 RGBA16F，回读路径不变。
  - alpha 写入带符号径向距离（米）：s = ±length(worldPos − probePos)。
    - 正面为正，背面为负；双面材质恒为正。
    - 天空/背景写 +65504（FP16 最大值）。CPU 端 |s| ≥ Dmax 时按 Dmax 处理，正负号照常判正背面。
  - OPAQUE/MASK 不开混合，直接写 alpha。
  - BLEND 材质在 GI 变体中颜色混合不变；alpha 混合因子设为 src=Zero、dst=One，保留下面不透明表面的距离，与“距离只来自 OPAQUE/MASK”一致。
  - 间接 specular 关闭；直接光（含 specular）、emissive、天空保留。
  - 间接 diffuse 来自上一轮 E 的 atlas。
- 两档进度（D12，只发布完整快照）：
  - 预览档：cube 32²，2 轮。
  - 最终档：cube 64²，3 轮。
  - 每档完成后发布一次完整快照。
- 反射探针捕获排在最终档 GI 发布之后（Q03），捕获时 diffuse 使用最终 GI。
- 编辑失效、自动排队、取消、Play/Profiler 下的行为与现有反射烘焙完全一致，不新增规则。
- 距离矩只在每档第 1 轮计算（几何在各轮之间不变），后续轮只算 E。不新增“几何是否变化”的状态。

补充裁定（2026-10-22）：
1. 最终档从零开始（第 1 轮体积内间接 diffuse = 0），不用预览档的 E 作为初值；预览档与最终档互相独立，结果不依赖是否经过预览。
2. 体积外的着色点在捕获时仍使用全局 irradiance，与运行时着色一致；“设为 0”只针对体积内。
3. 预览档、最终档的快照发布方式（WriteSession 及资产写盘时机）与现有反射烘焙的完整快照发布完全一致；不为预览档新增内存专用发布路径。

### 1.2 数据（Q04/Q05/Q06）
- 新组件 `IrradianceVolume`，纯数据。
  - 体积范围沿用 Reflection Probe 的 Transform 约定（位置＋缩放＝盒体）。旋转不参与计算，体积始终轴对齐。
  - 作者字段只有 `spacing`（米）：默认 2.0，范围 [0.25, 8.0]。
- 每轴数量 N = max(2, ceil(extent / spacing) + 1)，probe 均匀铺满盒体（含两端）。总数上限 32768，超出时禁止烘焙并给出原因。
- 每个场景只允许 1 个启用的体积。多于 1 个时 BakeAvailability 不可用，提示中列出体积名称。
- 线性索引 x + Nx*(y + Ny*z)。八面体映射复用 engine/core/math/packing.h，baker 与 shader 共用同一定义。
- atlas：
  - E：内区 6²＋1 px 边框＝8² tile，RGBA16F，存线性 E，约定与 environment_convolution 相同：均匀 L 时 E = πL，已写入单元测试。
  - 距离：内区 14²＋边框＝16² tile，RG16F，存 d/Dmax 和 (d/Dmax)²。Dmax = 1.5 × √(sx² + sy² + sz²)，sx/sy/sz 为铺满盒体后的实际轴间距；写入 metadata（米制）。
  - alpha（E atlas 的 A 通道）存 probe 有效位。
- 采样偏移：normalBias = viewBias = 0.1 × 最小轴 spacing，固定常量，不暴露给作者。
- 新资产类型 Baked Irradiance Volume，持久格式标识 DIRV v1。持久化、AssetId、归属 Scene 以及 Asset Browser 分组（参照 99eb89e1）全部照 Baked Reflection 现有家族；扩展名、kind 命名照同一家族规则。
- runtime-app：Baked Reflection 怎么在 runtime 被消费，GI 就怎么被消费。若 runtime 本来不消费反射，GI 也不接，并在交付中写明。

### 1.3 有效性（Q07/Q10）
- 分类：背面比例按 s < 0 的立体角加权占比计算，阈值仍是 25%；> 25% 判为无效。无效 probe 在采样中权重为 0。不做重定位。
- 参与集：radiance 用捕获时渲染器实际绘制的全部内容（OPAQUE/MASK/BLEND/emissive）；距离只来自 OPAQUE/MASK 写入颜色 alpha 的带符号径向距离，BLEND 保留已有 alpha。
- 体积内 8 个邻居全部无效或权重为 0 时，输出保守黑色（D04），不回退到天空。

### 1.4 着色（D15）
- shaders/common/indirect_lighting.inc：
  - 着色点在已烘焙体积盒内时，用 8 邻居三线性＋法线方向权重＋Chebyshev 距离可见性加权并归一化。
  - 盒外仍用全局 irradiance。边界硬切换，本批不淡出，把这一点写进 spec 的已知限制。
- 材质 AO 只乘一次。全局 irradiance 路径上已有的 AO 不能在 probe 路径里再乘一次。
- 反射探针 specular 路径不变。
- 调试视图 indirect-only 必须显示 probe 结果，不新增调试模式（D13）。

### 1.5 捕获调度与内存
- 修改 HdrCubeCapture 调度：每帧可以返回多个 view。
  - 32² 档：每帧最多 6 个 probe（36 face）。
  - 64² 档：每帧最多 2 个 probe（12 face）。
  - 以常量形式实现，不做自适应。
- 不扩展 RHI 深度回读；GI 捕获沿用现有 RGBA16F 颜色回读路径。
- 距离 tile 由 |s| 计算 d/Dmax 和 (d/Dmax)²。只在每档第 1 轮使用。
- 某个 probe 的 6 个 face 回读完成后，立刻在 jobs 上卷积成 E tile 和距离 tile，然后丢弃 cube。全程不保留整组 cube。

### 1.6 UI（Q08/Q09/Q11，全部由我定）
- 创建：与 Reflection Probe 放在同一个创建菜单分组，条目名 `Irradiance Volume`。放置规则同 Reflection Probe，默认缩放 10×4×10 m。
- Inspector（IrradianceVolume 段），顺序固定：
  1. `Spacing`：数值框，单位 m，范围同 §1.2。
  2. `Probe Count`：只读，格式 `16 × 8 × 11 = 1,408`；超上限时显示为错误色并附原因。
  3. `Fit to Scene Bounds`：按钮，把 Transform 位置/缩放设为场景可渲染物 AABB，进入 undo。
  4. `Status`：只读，取值 `Not Baked` / `Baking · Preview 1/2` / `Baking · Final 2/3` / `Baked` / `Outdated`。已烘焙时追加 ` · Invalid 37`。
  5. 旋转非单位时显示一行警告：`Rotation is ignored; the volume is always axis-aligned.`
- Show 菜单：新增 `Irradiance Volumes`，放在 `Reflection Probes` 之后，每视口内存设置，默认开。同步更新 scene-tool-panels.md 中的 Show 描述句。
  - 未选中：只画盒体线框，样式同 Reflection Probe 盒体。
  - 选中：盒体＋全部 probe 小球。有效 probe 的球面按球面法线方向采样该 probe 的 E 着色；无效 probe 为纯红实心小球。球半径 = 0.1 × 最小轴 spacing。
- 状态栏：只有一个 Lighting 状态。格式 `Lighting: GI Preview 1/2 · 640/1408` → `Lighting: GI Final 3/3 · …` → `Lighting: Reflections 5/8` → 完成态沿用现有文案。N/M 统一为“本轮已完成 probe / 总 probe”。
- Bake 仍是一个入口。BakeAvailability 改为：≥1 个 ReflectionProbe，或恰好 1 个启用的 IrradianceVolume（editor_domain_session.cpp 现有判断处）。
- Clear Baked 同时清除反射结果和 GI 结果。
- 所有新文案写入 scene-tool-panels.md，结构参照 Reflection Probe 一节。

## 2. 切片（每片：构建＋相关测试＋全仓 include / error-policy / clang-format 检查，然后报告；不跨片堆积）
1. 数据与数学：
   - 组件与序列化、数量/索引、atlas 布局、八面体共用定义。
   - CPU 卷积（一个 cube → E tile＋距离 tile＋背面比例）。
   - DIRV v1 与资产 kind。
   - 单元测试。
2. 捕获：
   - GI 捕获模式、多 view 调度、alpha 距离编码、轮/档流程、分类。
   - 快照发布、BakeAvailability、Clear Baked、状态栏。
3. 着色消费：双后端、AO 规则、indirect-only。
4. UI：创建、Inspector、Show、probe 可视化、文档。交付前自己按 §4 验收脚本完整走一遍并截图。完成后停下，等用户做人工视觉验收。
5. 测量与证据（§3）。

## 3. 测试与证据
- 单元测试（从合同推导，不抄实现）：
  - 八面体往返与边框复制。
  - 均匀环境 L → E 符合 §1.2 约定（误差 < 1%）。
  - 用 FP16 量化 s 后再生成距离矩，在 0.5–30 m 范围内与 float 结果的相对误差 < 1%。
  - 实心立方体内的 probe 被判为无效。
  - 索引布局。
  - DIRV 读写往返与损坏输入报错。
- 集成 fixture：
  - 漏光：两个房间以 0.1 m 墙隔开，一侧有光。暗房贴墙采样点的 E 必须 < 亮房对应点的 1%。
  - 封闭：带一扇窗的封闭盒，室内平均 E 必须低于室外。
- Sponza（Release，2 m）报告：
  - probe 数和无效数。
  - 从点击 Bake 到预览档发布、最终档发布、反射完成三个时间点。
  - 烘焙期间编辑器帧时间（均值/P99）。
  - 烘焙期间相对开始前的峰值 RAM 增量。
  - 1080p/1440p/4K 着色新增 GPU 时间（双后端，方法同 sponza-gpu-baseline）。
- Sponza 截图：同一机位烘焙前/后各一张室内图、indirect-only 一张、选中体积时 probe 可视化一张。
- python tools/check_test_edits.py：逐项说明为什么改动了已有测试。

## 4. 验收脚本（你自己走，用户再走一遍）
1. 打开 Sponza，创建 Irradiance Volume，点 Fit to Scene Bounds，确认 Probe Count = 16 × 8 × 11 附近。
2. 点 Bake，观察状态栏依次出现 GI Preview → GI Final → Reflections → 完成；预览档发布后室内即变暗。
3. 选中体积，看到 probe 小球；柱子内部的 probe 为红色；Inspector 显示 Invalid 数。
4. 把 Spacing 改为 3，状态变为 Outdated 并自动重新排队。
5. Show 中关闭 Irradiance Volumes，盒体和小球全部消失，另一个视口不受影响。
6. Clear Baked 后两类结果都消失，Status = Not Baked，室内恢复全局 irradiance 的亮度。
7. 再加一个体积，Bake 不可用且提示列出两个体积名；删掉其中一个后恢复可用。
8. 保存、重开场景，烘焙结果仍在并直接生效。

## 5. 你不能决定的事
- 上述任何常量、档位、文案、菜单位置、Inspector 顺序。
- 新增作者字段、调试模式、Show 项或设置。
- 用全局 irradiance 或 AO 填补体积内的空洞。
- 改变反射探针现有行为（§1.1 规定的捕获时序除外）。

## 6. 停止条件（停下报告，不自行换方向）
- 任一后端的 GI 变体无法按管线单独设置 alpha 混合因子。
- FP16 量化测试不达标。
- Sponza Release 最终档完成 > 120 s，或烘焙期间编辑器 P99 帧时间 > 50 ms。
- 峰值 RAM 增量 > 64 MiB。
- 1080p 下 probe 采样新增 GPU 时间 > 0.5 ms。
- 漏光 fixture 不达标，且只能靠增加作者参数或修改裁定常量才能通过。
- 现有测试与本合同冲突。

## 7. 交付
每片列出：改动文件、运行过的命令及结果、未运行项及原因、“摩擦/缺口”一行。

## 8. 开工核对

核对源码基点：`d9532c4e`，分支 `main`；include-boundary 修复 `cc6de918` 与
GPU BC6H slice 6 `d9532c4e` 均已包含（两次 ancestor 检查 exit 0）。
现有 `ColorBlendState` 已分别表达颜色与 alpha 的混合因子，Vulkan 与 D3D12 管线分别映射：
`engine/rendering/rhi/rhi_pipeline.h:89–109`、`engine/rendering/vulkan/vk_common.h:298–307`、
`engine/rendering/d3d12/d3d12_pipeline.cpp:253–263`。本批不扩展 RHI。

## 9. 已定限制

体积边界采用硬切换，不做边界淡出。无效点不重定位；体积内没有有效邻居时输出黑色，
不回退天空。其余不做项保持 §0，不能为通过漏光或性能门槛自行放宽。

片 1 证据：`build/verification/r3-indirect-lighting/r3b/slice1/verification.md`。
组件已进入 Scene v6 持久化与快照克隆，DIRV v1 已注册 kind/默认 loader；CPU 卷积只接收单个
cube 并输出固定尺寸 tile。片 1 不将数学/资源测试记为整批产品验收。

片 2 证据：`build/verification/r3-indirect-lighting/r3b/slice2/verification.md`。
GI 多 view 捕获、符号距离、跨轮反馈、完整档快照、统一写盘采用、双类 Clear/Undo、
BakeAvailability 和状态栏已接线。Vulkan/D3D12 各 28 项捕获回归通过，新增真实 Editor GI
多视图回读失败恢复及原有预览上传失败保留各在双后端通过。两条旧 Reflection 回读回归
首次因窗口焦点前置失败，取得焦点后补跑均通过，实际进入错误注入并验证恢复与不重试。
片 2 累计 400 个不同 C++ 用例通过，不重复计算补跑；全仓 include、错误策略、格式及
shader/archmap 检查通过。完整命令、边界和初次失败记录见上述证据。
主视口/作者 GI 消费仍属片 3，创建/Inspector/Show 属片 4，完整场景与性能证据属片 5。

摩擦/缺口：片 2 无未决项；其余切片按 §2 等待验收后推进。
