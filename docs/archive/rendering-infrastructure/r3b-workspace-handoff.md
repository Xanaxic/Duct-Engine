# R3b 工作区交接：验收结论、后续批次与提交分组

定稿日期：2026-10-24（日本时间）。实现合同以 [R3b spec](batch-r3b-irradiance-probes-spec.md) 为准。
**当前状态：视觉验收已关闭（可达空间）。** 用户反馈“正常巡视无明显问题，穿墙异常按 §9 不修”。
性能收口（2026-10-25）：GPU烘焙已实现，完整帧计时已修正，C1/C2经测量决定不做。无详细采样的正常Release Vulkan完整Bake为 **107.690 s / P99 50.515 ms / 最大168.824 ms**；120 s通过，50 ms未通过。用户明确接受本次1800×1275窗口和P99欠账，当前双后端产品回归各31项通过，同源码计时/采样、数值与原物理证据有效；本次提交收口、不推送，不追求85 s。D3D12全场景Release耗时未测，不套用Vulkan结果。下阶段优化范围未授权，不继续重烘或实施C1/C2。详细证据与检查范围见[验证报告§11](../../build/verification/r3-indirect-lighting/r3b/gpu-bake/implementation/verification.md#11-完整帧计时与测量驱动优化)及[GPU计划§14](gpu-lighting-bake-plan.md#14-完整帧计时与测量驱动的后续优化)。
当前视觉验收工程为 `build/verification/r3-indirect-lighting/r3b/fit-padding/GISkyPlaced`；原 GISkyVulkan 的场景、作者数据及烘焙结果不修改，仅在其 ACCEPTANCE.md 更新入口和验收结论。

统一网格已否决并撤回：恢复格心漫反射网格、独立扩展天空可见度网格与 DIRV v3；Fit to Scene 改为每侧外扩当前作者 Probe Spacing，仍为一次 Undo。权重、偏移、阈值不变。统一网格的否决依据为 [unified-grid 验收](../../build/verification/r3-indirect-lighting/r3b/unified-grid/verification.md)与 [F1 可见性取证](../../build/verification/r3-indirect-lighting/r3b/lattice-check/f1-visibility/verification.md)。GISkyUnified 的 DIRV v4 证据副本保留，恢复后显示 Not baked 符合预期。

当前证据入口：[Fit 外扩与双后端验证](../../build/verification/r3-indirect-lighting/r3b/fit-padding/verification.md)、[Placed 摆放与七机位](../../build/verification/r3-indirect-lighting/r3b/fit-padding/placement-check/verification.md)、[用户视觉反馈原图](../../build/verification/r3-indirect-lighting/r3b/fit-padding/placement-check/visual-feedback.md)。历史 helper 编译产物误写的恢复缺口见 Fit 报告 §7，原始数值、图片和工程仍保留。

§1、§4–§8、§9.5、§11 为当前交接状态；§2–§3、§9.1–§9.4 保留历次实施与验收过程，其中当时的“未提交/未通过/待验”不替代本次可达空间签核。清理仍需单独批准。

## 1. 先看结论

**片 4/4b 视觉验收已关闭（可达空间）；性能与后续反射模型工作没有被本次验收代替。**

- 已提交基线为片 1/2/3/3b，线框及每视口开关已独立提交 `301d2a93`；本轮完整实现 A 已提交 `ecc96f83`，文档定稿 B 随本文所在提交交付。
- 当前实现包含创建/Fit/Undo、Inspector、选中体积与重定位探针预览、图标和真实 kind 资产显示、Forward 绑定退休、几何天空镜面遮挡、方向光烘焙输入修正。
- Fit 外扩后的正式屋顶回归双后端约 99.9574%；F1、墙角、内外墙、均匀天空、发布/退休等每后端 18 个不同用例通过，相关 CPU 125 个不同用例通过。
- GISkyPlaced 只调整六个反射盒并重烘反射（9.068 s），GI 5,500,180 字节完全复用；保存重载后 GI 与六个反射均 Baked，21 项诊断 Lit / 产品 Lit 为零差。
- 用户正常巡视未见明显问题。几何内部、楼板/墙体夹层、地下及单面背面观察按 spec §9 为未定义结果，穿墙异常保留原图、不在 R3b 修复。
- Fit 扩界探针靠近薄墙/棱边时仍可能影响室内；upper (722,242) 的外层加权 E 贡献为 48.06%，这是贡献份额而非漏光率。

| 当前交付物 | 入口 | 状态 |
|---|---|---|
| 可达空间视觉验收 | [GISkyPlaced](../../build/verification/r3-indirect-lighting/r3b/fit-padding/GISkyPlaced/SponzaLighting.ductproj) | 用户视觉验收已关闭（可达空间） |
| 七机位三列对照、Placed 八分量与逐盒数值 | [placement-check/verification.md](../../build/verification/r3-indirect-lighting/r3b/fit-padding/placement-check/verification.md) | 已交付；含 R1/R4 与 upper 数据 |
| 穿墙现象与六张用户原图 | [visual-feedback.md](../../build/verification/r3-indirect-lighting/r3b/fit-padding/placement-check/visual-feedback.md) | 依据 spec §9 排除，不继续作为本批修复门槛 |
| 构建、CPU / 双后端 GPU、shader、测试变更理由 | [fit-padding/verification.md](../../build/verification/r3-indirect-lighting/r3b/fit-padding/verification.md) | 已通过；原始 RED、超时及恢复缺口保留 |
| 本次定稿与提交核对 | [finalization/](../../build/verification/r3-indirect-lighting/r3b/finalization/)及本文 §11 | 全路径分组，build/ 全部排除 |

## 2. 历史实施记录

### 2.1 两个已经提交的里程碑

| 时间（JST） | 提交 | 内容与状态 |
|---|---|---|
| 10-23 03:50 | `8f0e3e21` | 片 3：Forward 消费烘焙体积，双后端着色与间接光显示；已验收并提交 |
| 10-23 13:16 | `a21b0763` | 片 3b：格子中心布点、两档独立重定位、有效性数据、边界采样修正、按阶段排队、sampler 去重；已验收并提交 |

此前片 1/2 的 `d81ab8a6` / `1b77d822` 已在 10 月 22 日提交，是今天的基础，不属于当前未提交包。

片 3b 的实际收益：

- 封闭盒的漫反射隔离门槛双后端通过；薄墙对照与 Sponza A/B/C 数据保留。
- Sponza 2 m 网格为 1,050 点，971 有效、79 无效；有效率约 92.48%。
- 反射探针单独变更可以只重烘反射；GI 变更才先 GI 后反射。仍然只有一个 Bake 入口。
- Auto Bake 会话默认关闭；手动 Bake 在全部新鲜时仍可强制重烘。
- D3D12 sampler 容量仍为 1,024，没有靠扩容掩盖重复分配；去重后测得高水位 12。

证据：[片 3b 完成记录](../../build/verification/r3-indirect-lighting/r3b/slice3b/continuation2-verification.md)。该文件开头的“未提交”是当时的交付快照，现已被上述提交事实覆盖。

### 2.2 已实现、但仍未提交的候选

| 工作 | 已经做了什么 | 现在的验收状态 |
|---|---|---|
| 创建与 Inspector | 创建 Irradiance Volume、Fit、Undo、数量/尺寸、无效数、状态、旋转警告、超限显示 | 实现和相关单元测试有证据；当前候选原生完整脚本未完成 |
| 视口显示 | 每视口 Show 开关；盒体；选中时显示实际重定位后的探针球；无结果时不画球 | GPU 与接线测试有证据；人工视觉待验收 |
| 预览球正确性 | 有效球显示该方向的 E/π；无效球纯红；半径按用户公式；用两个三角形做解析球，不是高面数球网格 | 空场景双后端通过：E/平面误差为 0，球误差约 0.0781%，低于 2% |
| Sponza 能量检查 | 对已接受 3b 数据逐有效探针核对天空占比与 E/global E，并报告重定位距离分布 | 双后端均未出现“天空占比 ≥25%，能量却低于全局 10%”的停止项；这份证据验证能量，不代替空间隔离和视觉验收 |
| 图标 | 3×3 圆点方框图标，源 SVG、manifest、atlas、provenance 一起生成；接入 Hierarchy、Inspector、视口实体图标、Asset Browser | 接线和发布测试通过；四处已有原生图，Asset Browser 的类型与图标对应已观察；其资产名称解析问题见 §9。创建菜单原本不给反射探针图标，因此未额外加一处 |
| 烘焙资产显示 | 不再把全部 `.ductbake` 当成反射；按真实 kind 区分 Baked Reflection / Baked Irradiance，并解析来源实体名称 | 实际发布测试通过；真实孤立资产仍保留缺失提示 |
| Forward 绑定回收 | 准备新视图绑定前，回收已经完成的旧视图绑定，修正片 4 原生重烘时暴露的描述符占用问题 | 回归有证据；随当前未提交候选保留 |
| D3D12 读回 helper | RGBA8 读回遵守设备行对齐，再去除 padding；补非对齐宽度覆盖 | Vulkan / D3D12 相关用例通过；属于测试读回路径，不是修改场景亮度 |
| 天空镜面遮挡 | 用捕获的几何信息约束全局天空镜面，保留局部反射自身数据；补外侧几何样本，避免墙外也被遮黑 | 小场景双后端、Vulkan 大场景全流程、双后端六机位渲染通过；最终人工验收未完成 |

证据入口：[片 4b 记录](../../build/verification/r3-indirect-lighting/r3b/slice4b/verification.md)、[天空修复记录](../../build/verification/r3-indirect-lighting/r3b/slice4b/sky-visibility/verification.md)。后者的 D3D12 状态段落已过时，见本文 §5，不能照抄其“已修复/正在验证”结论。

### 2.3 天空修复究竟解决了什么

用户看到夹层里仍然很亮，分量隔离表明：下层夹层的间接亮度约 99.997% 来自镜面反射，不是黑色 GI 探针在发光。原路径在局部反射盒之外直接使用明亮天空，没有判断几何是否挡住天空。

用户随后批准了几何天空可见度、格式升级和外侧样本。当前结果：

- 原 GI 网格仍为 1,050 点；新增 786 个外侧几何样本，总几何样本 1,836 个。额外样本不计入 UI 的 Probes / Invalid Probes，也不画成探针球。
- 971 有效、79 无效保持；原探针的位置/有效性数据保持。漫反射计算规则未改，重烘的 E 有微小数值差，不能说字节完全相同。
- Vulkan 完整计算与发布约 877.458 秒，包含最终 GI、6 个局部反射和场景保存。这是 Debug 验证运行，不是 Release 性能结果。
- 固定下层夹层机位：修复后的完整间接平均亮度约为“无遮挡天空对照”的 0.512%；外墙约保留 95.0%。这些是全图均值，不表示每个像素都没有误差。
- 三个原 Vulkan 机位的 Direct Lighting 最大 RGB 差为 0；没有靠调曝光、光强或材质变亮/变暗。
- D3D12 六机位渲染消费的是 **Vulkan 烘焙并发布的数据**，不代表 D3D12 完整烘焙通过。

屋顶细边仍有剩余亮点，几何插值也不是逐像素射线追踪。2026-10-24 用户实际浏览后确认：本批比上次好，但地下夹层仍有异常，屋顶还有明显的大块黑斑/黑带，视觉验收未通过。新发现的大块屋顶异常单列为待定位问题，不归入“细边残留亮点”直接豁免；原有均值与离屏通过结果仍保留其原本的证据范围。

## 3. 三种 D3D12 问题必须分开记

| 问题 | 原因/处理位置 | 当前状态 |
|---|---|---|
| sampler 堆耗尽 | 同样的 sampler 状态重复分配；在 D3D12 sampler 管理处共享相同状态 | **已修复并提交于 3b**，未扩大堆容量 |
| 视图绑定回收太晚 | 旧视图绑定尚未先回收，就准备下一批绑定；在 Forward 视图生命周期处调整顺序 | **已修复**，随本次 A 组提交 |
| GBV 内部内存持续增长 | 额外 GPU 检查功能在资源创建时记录内部命令，相关内存不断积攒；纯 D3D12 API 程序也能复现 | **未修复**，不是前两项的重复失败 |

最后一项的有效结论：

1. 首次失败是检查器内部内存不足，随后才报“命令列表没关闭”和设备移除。
2. 关闭 DRED 自动面包屑只能减少一部分占用，GBV 本身仍增长；两项 DRED 都强制关闭也如此。
3. 已测 Agility 1.619.3 / 1.619.6 均有该现象；1.619.6 没有进入项目依赖。
4. 最近一次完整 Sponza 尝试在 1,800 秒诊断停止线取消，停在最终档第 2/3 轮、824/1,050；当时非本地内存约 14.109 GiB。该次没有再发生设备移除，但也没有完成烘焙和发布。
5. 短渲染和小场景 D3D12 仍有通过证据。准确的阻塞是 **GBV 开启时的大场景长流程**，不是“D3D12 全部不能用”。

已经撤回的错误结论：

- “内存只有约 60 MiB，很稳定”：原来读的是不能反映这部分真实占用的统计。
- “70,200 次没报错，关闭面包屑就修好了”：只证明有限次数没有报错，没有证明内存有界。

用户最终决定：**撤回缓解，恢复完整诊断，保留根因与复现。** 无效源码、两个架构说明段落和新增纹理循环测试均已撤回；相关文件当前无内容 diff。Editor 已在回退后重建，时间为 10-24 00:11。之后复核遇到用户停止要求，不作为新的完整交付证据。

保留材料：[根因报告](../../build/verification/d3d12-device-removal/README.md)、[纯 API 复现](../../build/verification/r3-indirect-lighting/r3b/slice4b/sky-visibility/native-standalone/texture_lifetime.cpp)、原始日志、符号栈和实验 patch。没有改驱动、升级项目 SDK、默认关闭 GBV或对外提交问题。

## 4. 当前边界与未完成事项

| 事项 | 当前裁定与证据 | 后续责任 |
|---|---|---|
| 可达空间视觉验收 | 已关闭；正常巡视无明显问题，采用 GISkyPlaced | 不再以历史“视觉未通过”阻止收尾提交 |
| 穿墙/几何内部、夹层、地下、单面背面异常 | 间接光与直接光阴影均为未定义结果，按 spec §9 不修；用户原图保留 | 不扩大本批验收范围 |
| Fit 外扩与薄墙/棱边 | 外层探针可能影响室内；upper 单点外层贡献 48.06%，正常巡视未见明显问题 | 作为已知限制，不再尝试 DDGI 权重 |
| 中庭反射盒折中 | 单个轴对齐盒的影响与淡出共用范围，不能同时包含内壁并排除外侧屋面 | 后续影响盒/投影盒分离与镜面遮挡批次 |
| D3D12 GBV 长流程 | SDK 内部内存增长未修复，已保留纯 API 复现；不影响本次按既定包装完成的双后端小场景门槛 | 继续搁置，不擅自降级、升级 SDK/驱动或外部提交 |
| 片 5 Release 性能 | 未开始；Debug 耗时不能充当 Release 门槛结果 | 按 §8 顺序执行 |
| 旧副本、孤立资产和增量链接缓存 | §10 仅为清单；缺失来源 Scene 的资产仍应显示 Missing | 用户批准具体路径后方可清理 |

黑色有效探针仍参与插值，纯红预览球才表示无效；不按看起来暗就丢弃有效探针。当前原始诊断与失败证据不重做、不删除。

## 5. 文档与证据入口

| 入口 | 应怎样使用 |
|---|---|
| [R3b spec](batch-r3b-irradiance-probes-spec.md) | 当前实现合同；§9 定义可达空间验收与已知限制 |
| [Fit 外扩验收](../../build/verification/r3-indirect-lighting/r3b/fit-padding/verification.md) | 恢复/外扩、125 CPU、双后端各 18 GPU、门禁与既有测试改动理由 |
| [Placed 验收](../../build/verification/r3-indirect-lighting/r3b/fit-padding/placement-check/verification.md) | 六盒几何依据、GI 复用、七机位、21 个 Lit 零差与用户反馈 |
| [GISkyVulkan/ACCEPTANCE.md](../../build/verification/GISkyVulkan/ACCEPTANCE.md) | 当前验收转向 GISkyPlaced；其余正文为原 GISkyVulkan 历史现场 |
| slice3b / slice4 / slice4b / closeout 系列 | 各自时点的技术、UI、错误与修复证据；旧“未提交/未验收/正在验证”不是当前状态 |
| [GBV 根因报告](../../build/verification/d3d12-device-removal/README.md) | 保留的 SDK 内部问题及无效缓解撤回事实，不视为已修复 |

T1/gap-closure/save-system 的本轮文字差异只同步真实发布名称与引用，不表示新增 T1 或存档系统实现。

## 6. 本次提交盘点

以线框提交 `301d2a93` 为起点，定稿开始时 Git 状态共有 **116 个非 build/ 路径**：完整实现 A **101** 个、文档 B **15** 个。两组精确路径列于 §11，暂存前已核对每个路径恰好出现一次。

`docs/architecture/05-infrastructure/15-build-system.md` 只有 status 脏标记、内容 diff 为空，仍登记在 B 覆盖盘点，但不为凑清单制造文本变化；实质文档改动为其余 14 个路径。旧 `editor_reflection_bake_assets.cpp` 的删除与新 `editor_lighting_assets.cpp` 同属 A。

所有 build/ 内容（包括工程副本、ACCEPTANCE、原图、程序、日志）均不进入提交分组。磁盘大小只保留 §10 的历史盘点，清理前需要针对获批路径重新核对；本轮不删除。

## 7. 现在该打开哪份东西

| 对象 | 路径与用途 |
|---|---|
| 当前 Editor | `build/debug-msvc-ninja/editor-app/duct_editor.exe` |
| **当前已验收视觉工程** | `build/verification/r3-indirect-lighting/r3b/fit-padding/GISkyPlaced/SponzaLighting.ductproj`，Vulkan / validation disabled，复用 GI、六反射盒已重新摆放 |
| Tight / Padded 对照 | `fit-padding/GISkyTight` / `lattice-check/GISkyPadded`（相对 `build/verification/r3-indirect-lighting/r3b/`），原结果保留 |
| 原 GISkyVulkan | `build/verification/GISkyVulkan`；历史现场保留，不保存 Scene、不重烘；ACCEPTANCE 只指向新入口 |
| 统一网格被否决的证据 | `unified-grid/`、`lattice-check/f1-visibility/` 与 `lattice-check/GISkyUnified`；v4 副本不迁移 |
| 小场景流程历史 | `build/verification/GILightRoom/ACCEPTANCE.md`；原流程、失败和用户确认记录 |
| GBV 失败与复现 | `build/verification/d3d12-device-removal/README.md`、`slice4b/sky-visibility/native-standalone/texture_lifetime.cpp` |

工程目录名不证明后端：真实 GPU 测试在程序里强制后端与 Required validation，和上述 Editor 工程配置分别记录。

## 8. 剩余批次：按此顺序推进

| 顺序 | 批次 | 必须完成的范围 |
|---|---|---|
| 1 | GPU 卷积提速 | [正式精度与处理速度门已通过（方案 §13）](gpu-lighting-bake-plan.md#13-正式精度修正与处理速度门已通过)：双后端各 31 项计算正确性与 41 项相关产品用例有通过证据；当前 shader 含搬运的 GI 处理约快 4.8–18.5 倍、反射约快 27.6–32.6 倍。默认 GPU 链路已接；用户已叫停耗时过长的四份全场景测速，不自动续跑。同步视口读回的 Vulkan 时间不作为正常 Editor 性能结论；正常Release Vulkan已完成无详细采样验收，120 s通过、P99未通过且用户接受暂留；D3D12整场Release未测，不重跑七机位截图，原1 m工程不变 |
| 2 | 片 5 Release 性能 | 按原 §3 性能门槛测量；另查清 Vulkan 烘焙比 D3D12 慢约 7 倍的原因 |
| 3 | 影响盒与投影盒分离 / 镜面遮挡 | 解决中庭单盒影响与淡出范围的折中，另行定义与验收反射模型 |
| 4 | 本文 §10 清理 | 先核对拟删路径和保留证据，取得用户批准后执行；本次没有删除授权 |

约 7 倍来自现有 Debug 用例观测，例如屋顶 Vulkan 423.400 s / D3D12 57.399 s ≈ 7.38；不是同条件 Release 结论。片 5 要查清原因，不能用该倍率替代 Release 测量或直接断言后端本身慢 7 倍。原始数据见 [Fit 验收](../../build/verification/r3-indirect-lighting/r3b/fit-padding/verification.md#屋顶-red-与等待时间)。

GBV 长流程专项仍按用户决定搁置，不插入上述队列，不通过 GI 调参规避。完成收尾提交不自动授权启动下一批。

## 9. 历史验收脚本与执行记录

以下 §9.1–§9.4 保留旧现场与执行过程；当前可达空间签核见 §9.5。

### 9.1 历史两个入口，职责分开

| 用途 | 工程 | 入口说明 |
|---|---|---|
| 流程验收，允许 Bake | `build/verification/GILightRoom/LightRoom.ductproj` | 1 个体积、1 个反射探针；本次通过编辑器新建/Fit 后完整 Bake 约 25.1 s；无需创建 R3bWorkflow |
| 画面验收，不点 Bake | `build/verification/GISkyVulkan/SponzaLighting.ductproj` | 已有完整 DIRV v3；只查看已有结果 |

两者的 `engine.toml` 均为 **Vulkan / validation disabled**；这是原生工程配置，不是此前 Required-validation 测试程序的配置。

### 9.2 A：在小场景执行

打开工程后，选中已有体积。为完整演练“新建”，本次经用户确认删除旧体积实体，再执行第 1 步；没有删除任何文件。
数值字段双击输入，按 Enter 提交。所有烘焙入口均在 `Scene → Lighting`。

| 步骤 | 用户操作与通过标准 | 本次执行 |
|---|---|---|
| A1 | `Create → Environment → Irradiance Volume`；`Bounds → Fit to Scene`，核对数量 | 通过：Spacing 2 m，Bounds 6 × 4 × 6 m，中心 (0,2,0)，18 点（3 × 2 × 3）；`a01-fit-not-baked.jpg` |
| A2 | 确认 Auto Bake 关闭，点 Bake，等到两类结果完成 | 完成；首次约 25.1 s。状态栏已截到 Placing sky samples、最终 Irradiance，完整顺序另由 A7 截图补齐 |
| A3 | 选体积，检查小球与 Invalid Probes；纯红为无效 | 小球可见，当前小场景 Invalid 为 0；有无效点的显示使用画面工程补查，不能把 0 当作已看到红球 |
| A4 | Spacing 改为 3，按 Enter；应 Out of date，不自动烘焙 | 通过：8 点（2 × 2 × 2），保留旧结果，无自动开始；`a04-spacing-out-of-date.jpg` |
| A5 | 手动 Bake，应先 Irradiance 后 Reflections | 完成约 13.7 s；本次手动过程的快速中间阶段未完整截获，A7 有完整顺序证据 |
| A6 | 仅移动 Room Reflection 的 X，从 0 改为 0.1 m，再 Bake | 通过：体积仍 Baked，仅 Reflections 1/1，约 1.6 s；GI recipe 写入时间不变 |
| A7 | 开启 Auto Bake，再把 Spacing 改回 2 并按 Enter | 通过：提交后自动启动，约 21.3 s；依次捕获 Placing sky samples、Sky visibility、Irradiance preview、最终 Irradiance、Reflections；数字编辑过程中不提前启动 |
| A8 | 视口右上布局选左右两栏；左视口 Show 关闭 Irradiance Volumes | 通过：左边小球/盒体消失，右侧 Lit 顶视图的小球/盒体仍保留；`a08-left-off-right-on.jpg` |
| A9 | Clear Baked，两类结果消失、Not baked；Undo 恢复 | 原生失败已复现并修复：Clear 清掉 GI 身份后，下一 Observe 误判反射输入变化并让 Auto Bake 重新排队。Clear/Undo 重新建立当前观测基线；双后端四个移动机位逐像素等于无体积基准（RGBA8 差 ≤1），两类发布/Clear/Undo 回归通过。原生复验待用户。 |
| A10 | 新增第二体积，Bake 禁用并显示原因；删去新增体积后恢复；保存并重开 | 通过：用户新增 Irradiance Volume.001 后，Bake 禁用，提示 Only one irradiance volume is supported；删除新增体积后 Bake 恢复可用。用户确认保存重开后体积与 Room Reflection 均为 Baked，仍为 18 个探针 |

状态栏对照：`Placing probes` → `Placing sky samples` → `Sky visibility` → `Irradiance preview · Bounce 1/2` → 最终档 `Placing probes` → `Placing sky samples` → `Sky visibility` → `Irradiance · Bounce 1/3…3/3` → `Reflections` → 完成；Preview 有 2 轮，最终档有 3 轮。

2026-10-24 用户因额度限制接管原生操作；此后不再使用 computer use。A9 用户截图为 `closeout/screenshots/a09-user-after-clear.png`、`a09-user-after-camera-move.png`、`a09-user-undo-volume.png`、`a09-user-undo-reflection.png`；A10 多体积截图为同目录 `a10-user-two-volumes-disabled.png`。用户明确反馈恢复的是旧烘焙效果，而非移动后才显示清除结果。本收尾批已用真实 GPU 回归确认触发环节为 Auto Bake 误排队，并在引用管理边界修复；原始截图保留作为失败来源。两类 Undo 状态恢复已观察，A10 后半段由用户文字确认通过；清除部分不得凭 Inspector 文案判定通过。

额外 Inspector 截图：Not baked、Baking、Baked 且 Invalid > 0、超限、旋转警告；图标位置：Hierarchy、Inspector 标题、视口实体图标、Asset Browser 的 Baked Irradiance。当前进度已保存在截图目录，未取得的状态与图标证据继续保留为待验，不以已有技术测试代替。

旋转编辑/警告稳定性：**已修复，自动回归通过，原生复验待用户。** 原始失败图 `closeout/screenshots/a11-user-rotation-warning-transient.png` 中 X=0.6° 的警告瞬逝。根因是条件插入警告行改变下面 Transform 属性的 UI key，编辑事务失去原属性所有者而取消，旋转值回滚，警告随之消失；不是仅在拖动中计算。现在固定预留警告行 key；作者 Transform 任一欧拉分量绝对值 >1e-4° 时持续显示，清零后隐藏。真实 Begin/Update/Commit 后连续多帧投影的回归已通过。

超限显示与 Bake 禁用：**通过**。`closeout/screenshots/a12-user-probe-limit.png` 显示 Spacing 0.25 m、Scale (25,4,6)、Rotation (0,0,0)，计算为 100 × 16 × 24 = 38,400，Probes 用错误色显示 `38,400 · Limit 32,768`，Bake 禁用，Auto Bake 关闭。实际 X 为 25 m，不使用操作建议中的 24 m/36,864 覆盖实际证据。测试后恢复 Scale X=6、Spacing=2 尚待用户操作。

Asset Browser 类型与图标：**通过**。原图 `closeout/screenshots/a13-user-baked-asset-icons.png` 的 6 张卡片类型/图标正确。本收尾批逐项读取当前磁盘 **9 个** recipe 与当前已保存场景：六个历史资产的来源场景缺失、一个旧体积实体已删除，显示 Missing 正确；两个当前实体存在且引用各自资产，应显示 Irradiance Volume / Room Reflection，未发现应改名称解析的证据。完整来源场景 ID、实体 ID、资产 ID、存在/引用判定见 [9 项清单](../../build/verification/r3-indirect-lighting/r3b/closeout-fixes/verification.md#lightroom_lighting-的完整来源清单)及同目录 `asset-audit.json`。截图不含稳定 ID，不能编造六张卡片与当前资产的位置对应。既有名称解析/真实发布测试通过，当前两张卡片原生名称正等待用户核对；没有删除历史资产。

方向光烘焙输入：**续批已修复，21 项相关 CPU 回归通过。** 阶段输入由世界空间光照方向、颜色、强度、捕获使用的 Ambient Strength 和阴影参数组成，不记录位置/缩放或绕光轴旋转。方向分量的 `1e-5` 修订精度由用户明确批准，实际渲染方向不量化；该精度内的细微变化不要求过时。输入计算变化会使既有含方向光 recipe 全部标过时，继续显示旧结果；不改格式或 Undo，不迁移修订值。本续批未在任一工程重新 Bake。

### 9.3 B：固定六机位，只看已有画面

本段历史使用 GISkyVulkan，原场景保持不动；当前改用 §9.5 的 GISkyPlaced。历史每机位分别选 `Lit` 和菜单中的 `Indirect Lighting`（合同所称 Indirect Only）。不改曝光、灯光、材质或 Bake。
坐标来自天空修复报告原先使用的 `sky-visibility/compare.cpp`（本次扩展前副本为 `compare-before-components.cpp`）；单位 m，up=(0,1,0)，水平 FOV 90°，原读回画幅 1440 × 494。

| 机位 | Position | Look-at target | 看点 |
|---|---|---|---|
| 下层夹层 lower | (-12.9, 2.1, -7.9) | (7.1, 2.1, -7.9) | 墙面是否仍有大块异常亮区；朝天/朝墙球的方向亮度 |
| 上层夹层 upper | (-12.7, 5.6, 5.8) | (7.3, 5.6, 5.8) | 顶部细边残留亮点，不以均值掩盖细节 |
| 上层走廊 corridor | (-8, 0.8, 3.7) | (12, 0.8, 3.7) | 局部反射盒外是否仍有异常亮带 |
| 外墙 exterior | (0, 0, -14) | (0, 0, 0) | 朝外墙面是否被错误压黑 |
| 中庭地面 atrium-ground | (0, -4, 0) | (5, -6, 0) | 地面间接光、直射与阴影是否正常，小球是否仅为小点 |
| 中庭仰视 atrium-sky | (0, -4, 0) | (8, 5, 0) | 开放天空方向是否保持亮度，屋顶边缘残留程度 |

用户当前原生图为 `closeout/screenshots/b03-user-volume-box.png`：Lit 视口，选中 Irradiance Volume，Spacing 2 m、1,050 点（15 × 7 × 10）、Invalid 79（7.5%），状态为 **Out of date**。已观察到预览球、盒体和无效数；尚未取得要求中的 Baked（Invalid > 0）状态，不能将过时状态截图计为该项通过。本工程继续只看既有结果，不重烘；本图不属于六个固定机位的完整 Lit/Indirect 成对验收。

体积框显示规则：**本收尾批已按用户要求统一，自动接线回归通过。** 反射和 GI 原本共用 DrawBox，但 GI 缺少选择态判断。现复用相同选择判断：未选中不画盒体/球，选中画同样样式的盒体，有烘焙结果再画球；每视口 Show → Irradiance Volumes 控制两者，Icons 独立。已同步 spec §1.6 和 scene-tool-panels 的旧条款，不新增绘制设施。原生复验待用户。

固定六机位的原生截图及可复现相机入口仍待完成；不把此前离屏 GPU 图冒充本轮原生截图。

当前视角 Lit 参考：用户关闭 Show → Irradiance Volumes 后的 `closeout/screenshots/b04-user-lit-overlays-off.png` 已无体积盒框与 GI 探针球，仍保留选中实体的图标/操作手柄。随后提供 `b05-user-indirect-current-view.png`，模式确认为 Indirect Lighting，但相机从约 (7.6,-4.0,0.3) 移至 (8.2,-4.2,0.8)，选择态与辅助显示也改变，两张不是严格同机位对照，不计入固定六机位成对验收。

#### 用户视觉结论：有所改善，仍未通过

2026-10-24 用户明确反馈：“这批比上次好”，但“地下夹层还是有，屋顶也不对”，并怀疑算法等环节仍有问题。**保留这项改善判断，同时将视觉结果记为未通过；具体算法根因尚未确定。** 本轮不继续要求用户为证明已发现的问题反复截图，不修改光照算法、曝光、材质或烘焙结果。

| 现场 | 原生用户截图（相对 `closeout/screenshots/`） | 本轮记录 |
|---|---|---|
| 屋顶整体 | `b06-user-roof-wide.png` | 屋面出现明显的大块黑斑/黑带与亮暗分区；用户判定异常 |
| 屋顶近看 | `b07-user-roof-close.png` | 大块暗区持续可见，不能仅以此前“细边残留亮点”说明关闭问题 |
| 地下/下层夹层、近地面视角 | `b08-user-lower-level-indirect.png` | Indirect Lighting 模式；用户确认此前的地下夹层异常仍存在 |

截图时界面显示 `Lighting: Out of date`，场景标题带未保存标记。下一次诊断应先核对该现场的场景输入与现有烘焙数据的对应关系，再定位算法、采样或运行时消费的具体环节；当前不把“怀疑算法问题”写成已确认根因。固定六机位、外墙完整判定和 Baked（Invalid > 0）截图仍未补齐，不追加通过结论。

#### 本收尾批与续批：输入差异已确认，双状态诊断完成

当前已保存 Scene 的 Directional Light（`91a92153-555c-4343-8789-fe5159513aa4`）位置/旋转/缩放与烘焙输入不同；前批按原修订算法只在内存副本替换这三个字段，GI 与反射修订值都与有效 recipe 精确相等。Sponza 的 Transform/几何/材质 refs、体积 bounds/spacing/counts 及当前有效 recipe 的资源路径一致；b05 中模型位置本来就是已有位置，不能归咎于用户移了模型。实际场景未还原或保存；截图时未保存 World 的完整字段无法由已关闭 Editor 恢复。

初次诊断的旧相对 P99 门槛失败并按约定停止，记录保留在 [closeout-diagnostic](../../build/verification/r3-indirect-lighting/r3b/closeout-diagnostic/verification.md)。用户随后改为逐通道 `abs(Σ分量−Lit) ≤ max(0.001×Lit,Q)`，每图未解释像素 ≤0.01%。只重新分析原数据：Vulkan 七图各 0 点，D3D12 下层 8 点、原屋顶 3 点，9/9 通过；每个点的坐标、分量、差值与 Q 均在 `closeout-continuation/a-reassessment.json`。

续批在内存副本恢复太阳 position/rotation/scale 为上述历史值，作为“匹配”状态；当前保存场景作为“用户所见”状态。方向光输入算法已在续批改变，因此旧 recipe 仍会显示 Out of date，“匹配”是物理输入一致，不是新旧 hash 相等。匹配状态 Vulkan 原六机位加 roof=(24,14,0)→(0,1,0)，再按用户批准追加 b08 附近的 user-lower=(9.2,-5.6,0.8)→(-9,-3.6,0.8)。用户所见状态只渲染 lower/roof/user-lower；D3D12 两状态各 lower/roof。

**15 张八分量合成图、5 张 Direct only 状态差异图及区域判断表已交付。** 新读回的诊断 Lit 对产品 Lit 仍全为零误差；逐通道新界也全部通过。Vulkan 11 图没有未解释点；D3D12 两状态下层各 8 点、屋顶各 0 点。含 8 点的下层完整检查框按用户要求保留“无法判定”，其余框继续判断。

- b06 前部黑块：匹配状态仍在；可见度强制 1 也保留相同黑块，不能归给太阳变向或天空可见度乘数。06 保留的全局剩余权重与 prefilter 采样未单独分离，结论无法判定。
- b07 两侧斜屋面暗矩形：匹配状态仍在，暗轮廓在间接漫反射，天空镜面仍保留瓦纹；归入间接漫反射（探针）。
- b08 地面分区：匹配状态仍在，全局天空镜面占框内间接亮度约 80.54%，强制可见度 1 后不再呈同一分区；归入全局天空镜面 × 天空可见度。侧墙基座暗带同时缺少三项贡献，保留无法判定。
- 两状态全部共有机位的间接分量逐像素相同；太阳变向只解释 Direct 差异，不能整体解释上述异常。

完整相机、显示转换、每点数据、23 个状态/后端/区域及全部图像入口见 [closeout-continuation/verification.md](../../build/verification/r3-indirect-lighting/r3b/closeout-continuation/verification.md)。本次是近似复现同类屋面/近地面异常，不冒充原生截图精确配准或人工视觉通过。

### 9.4 构建、门禁与可复用测试证据

**当前收尾批**：Editor 与四个相关测试目标构建通过；projection 5 项、utility 15 项及名称解析/浏览器 2 项、Vulkan/D3D12 各 2 项发布/Clear 回归通过。全仓 include/error/clang-format、shader、archmap 三步及其 13 项 pytest 均通过。`check_test_edits.py` 的九个路径逐项理由、首轮工具/fixture 失败和最终日志见 [closeout-fixes/verification.md](../../build/verification/r3-indirect-lighting/r3b/closeout-fixes/verification.md)。以下为前一收口批保留证据，不覆盖上述新结果。

**续批**：Editor/utility 目标再次构建通过；方向光及相邻输入/Clear/冻结场景共 21 项 CPU 回归通过；全仓三项门禁与 `check_test_edits.py` 通过。C 的 40 次离屏程序执行、15 个组合的一致性检查通过。新日志与逐项测试理由见 [closeout-continuation/verification.md](../../build/verification/r3-indirect-lighting/r3b/closeout-continuation/verification.md)；产品 shader/架构声明未改，沿用前批有效 shader/archmap 证据。

- 2026-10-24 01:02 canonical Debug `duct_editor` 构建通过：`build/watchdog-logs/20261024-010245-with_msvc_env.out.log`（10 s，exit 0）。
- 全仓 include 1,760 文件与 error-policy 1,234 文件通过：`closeout/include.log`、`closeout/error-policy.log`。
- 全仓 clang-format **22.1.4** / 1,754 文件通过：`closeout/clang-format-pinned.log`。首次 PATH 命中 19.1.0 被版本检查拒绝；随后显式使用本机已有的钉定版本，未安装工具或修改源码。
- 前一收口批未重跑 GPU 测试，其当时引用的有效 GPU 证据在 `slice4b/sky-visibility/boundary-refined-{vulkan,d3d12}.{log,xml}`、`readback-{vulkan,d3d12}.xml`；完整数值和既有测试变更理由见同目录 `verification.md` 的技术段落。
- Forward 回收回归证据：`slice4/forward-retirement-green.xml`；当前格式/天空/发布的后续 CPU 证据见天空报告“构建、CPU 与门禁”。
- 前一收口批只改文档；当前收尾批的测试增量和逐项理由以上述 closeout-fixes 记录为准。`git diff --check` 已在本次同步后执行。

上述 `closeout` / `slice4` / `slice4b` 路径均相对 `build/verification/r3-indirect-lighting/r3b/`。

### 9.5 当前验收关闭：GISkyPlaced（可达空间）

**R3b 状态：视觉验收已关闭（可达空间）。** 用户反馈：“正常巡视无明显问题，穿墙异常按 §9 不修”。依据 [spec §9](batch-r3b-irradiance-probes-spec.md#9-已知限制)，几何内部、楼板/墙体夹层、地下或单面模型背面观察时的间接光与直接光阴影均为未定义结果；这些截图保留，不在本批继续修复或要求用户补测。

- 当前工程为 [GISkyPlaced](../../build/verification/r3-indirect-lighting/r3b/fit-padding/GISkyPlaced/SponzaLighting.ductproj)。从 Padded 复制，六盒水平范围/Blend Distance/捕获世界位置不变，只调整高度及 captureOffset；仅重烘反射，保存重载后七类状态均 Baked。
- 屋顶 R1 (720,380) globalWeight 为 Tight/Padded/Placed = 0/0/1，Lit Y = 0.095004/0.121835/0.140569；R4 地面 globalWeight mean = 0.827390/0.827390/0.064645。完整分布、七组三列图和 Placed 八分量见 [摆放报告](../../build/verification/r3-indirect-lighting/r3b/fit-padding/placement-check/verification.md)。
- upper (722,242) Tight Bounds 外探针的 E 贡献为 48.06%；正常巡视未见明显问题，作为 Fit 扩界后薄墙/棱边限制记录，不等于该点漏光率或新穿墙机位测量。
- 六张用户原图见 [视觉反馈](../../build/verification/r3-indirect-lighting/r3b/fit-padding/placement-check/visual-feedback.md)。21 个诊断 Lit / 产品 Lit HDR 与显示输出均零差；该检查证明输出一致，不替代可达空间验收边界。
- 当前候选构建、125 个不同 CPU 用例、双后端各 18 个 GPU 用例、shader 检查与测试变更理由，复用 [Fit 日志](../../build/verification/r3-indirect-lighting/r3b/fit-padding/verification.md#5-构建cpu-与静态检查)。
- 本次全仓三门禁、archmap 三步、13 项 archmap 工具测试及 diff 检查均通过，日志放在 [finalization/](../../build/verification/r3-indirect-lighting/r3b/finalization/)，提交分组及验证对应见 §11。

## 10. 清理清单（只列，不删）

本节只列清单，执行前仍须用户批准具体路径。以下大小为此前盘点快照，不是本次实时占用。
以下路径相对仓库根。目录大小为递归文件字节总和，MiB=1,048,576 B；父子行有包含关系，**不能相加**。
父目录行覆盖其中所有未单列的子目录；工程副本另列以免把历史工程错当验收入口。
每片报告引用的日志、原图、数据、用户操作副本，以及 GBV 根因/复现必须保留；可重建二进制不等于历史失败证据可以重做。

| 路径 | 大小 MiB | 内容/用途 | 能否重建 | 建议与理由 |
|---|---:|---|---|---|
| `build/verification/r3-indirect-lighting/r3b/preflight` | 0.002 | R3b 前置核查 | 程序可重编；历史观测不可替代 | 保留：报告引用与验收证据 |
| `build/verification/r3-indirect-lighting/r3b/slice1` | 0.232 | 片 1 验收报告与日志 | 程序可重编；历史观测不可替代 | 保留：报告引用与验收证据 |
| `build/verification/r3-indirect-lighting/r3b/slice2` | 2.427 | 片 2 验收、失败恢复日志 | 程序可重编；历史观测不可替代 | 保留：报告引用与验收证据 |
| `build/verification/r3-indirect-lighting/r3b/slice3` | 595.174 | 片 3 图像、质量场景与历史程序 | 程序可重编；历史观测不可替代 | 保留：报告引用与验收证据 |
| `build/verification/r3-indirect-lighting/r3b/slice3b` | 3051.042 | 已验收 3b，A/AB/ABC、sampler 与失败对照 | 程序可重编；历史观测不可替代 | 保留：报告引用与验收证据 |
| `build/verification/r3-indirect-lighting/r3b/slice4` | 983.998 | 片 4 原生截图、绑定回收与漫反射对照 | 程序可重编；历史观测不可替代 | 保留：报告引用与验收证据 |
| `build/verification/r3-indirect-lighting/r3b/slice4b` | 6676.060 | UI、能量、天空与 D3D12 历史证据 | 程序可重编；历史观测不可替代 | 保留：报告引用与验收证据 |
| `build/verification/r3-indirect-lighting/r3b/closeout` | 10.752 | 本批脚本截图、构建门禁与运行日志 | 程序可重编；历史观测不可替代 | 保留：报告引用与验收证据 |
| `build/verification/r3-indirect-lighting/r3b/closeout-fixes` | 约 1.5 | 流程缺陷 RED/GREEN、双后端回归、9 项名称审计与门禁 | 程序可重编；历史观测不可替代 | 保留：流程修复及待人工复验依据 |
| `build/verification/r3-indirect-lighting/r3b/closeout-diagnostic` | 约 352.4 | 原门槛停止现场、临时诊断 shader、原 HDR 与来源记录 | 程序可重编；历史读回保留 | 保留：原失败与续批 A 复判输入 |
| `build/verification/r3-indirect-lighting/r3b/closeout-continuation` | 约 947.7 | A/B/C 续批测试、双状态 HDR、15 张八分量图、5 张 Direct 差异图与区域判断 | 程序可重编；本次观测保留 | 保留：当前诊断、输入修正与交付依据 |
| `build/verification/GILightRoom` | 4.345 | 流程验收入口；本批允许重烘 | 缓存可重建；现场/输入需保留 | 保留：当前入口或回溯依据 |
| `build/verification/GISkyVulkan` | 188.833 | 历史画面现场；当前视觉改用 GISkyPlaced，不点 Bake | 缓存可重建；现场/输入需保留 | 保留：当前入口或回溯依据 |
| `build/verification/GISkyD3D12` | 180.443 | 历史长流程失败现场；实际配置也是 Vulkan | 缓存可重建；现场/输入需保留 | 保留：当前入口或回溯依据 |
| `build/verification/GI3bSponza` | 178.102 | 历史：3b 对照工程，不作为当前验收入口 | 缓存可重建；现场/输入需保留 | 保留：当前入口或回溯依据 |
| `build/verification/SponzaLighting` | 168.684 | 历史：早期 Sponza 工程，不作为当前验收入口 | 缓存可重建；现场/输入需保留 | 保留：当前入口或回溯依据 |
| `build/verification/d3d12-device-removal` | 11.092 | GBV 根因报告、符号栈、原始失败与撤回记录 | 缓存可重建；现场/输入需保留 | 保留：当前入口或回溯依据 |
| `build/verification/r3-indirect-lighting/r3b/slice3/manual-scene/SponzaGI` | 162.816 | 历史工程副本，不作为验收入口 | 导入缓存可重建；作者状态需保留 | 保留：历史数据与引用 |
| `build/verification/r3-indirect-lighting/r3b/slice4/SponzaUI` | 183.511 | 历史工程副本，不作为验收入口 | 导入缓存可重建；作者状态需保留 | 保留：历史数据与引用 |
| `build/verification/r3-indirect-lighting/r3b/slice4b/indirect-diagnosis/Project` | 180.443 | 历史工程副本，不作为验收入口 | 导入缓存可重建；作者状态需保留 | 保留：历史数据与引用 |
| `build/verification/r3-indirect-lighting/r3b/slice4b/sky-visibility/Project-d3d12` | 180.443 | 历史工程副本，不作为验收入口 | 导入缓存可重建；作者状态需保留 | 保留：历史数据与引用 |
| `build/verification/r3-indirect-lighting/r3b/slice4b/sky-visibility/Project-vulkan` | 180.821 | 历史工程副本，不作为验收入口 | 导入缓存可重建；作者状态需保留 | 保留：历史数据与引用 |
| `build/verification/r3-indirect-lighting/r3b/slice4b/SponzaUI` | 180.443 | 历史工程副本，不作为验收入口；用户操作过，禁止覆盖 | 导入缓存可重建；作者状态需保留 | 保留：历史数据与引用 |
| `build/verification/r3-indirect-lighting/r3b/slice4b/sky-visibility/native-standalone` | 18.023 | 纯 D3D12 API 源码、程序与复现日志 | 程序可重编；失败观测不可替代 | 保留：GBV/天空结论依据 |
| `build/verification/r3-indirect-lighting/r3b/slice4b/sky-visibility/agility-1.619.6` | 747.898 | 已授权 SDK 对照材料，非项目依赖 | 程序可重编；失败观测不可替代 | 保留：GBV/天空结论依据 |
| `build/verification/r3-indirect-lighting/r3b/slice4b/sky-visibility/backend-vulkan` | 54.738 | 已完成的大场景发布数据与日志 | 程序可重编；失败观测不可替代 | 保留：GBV/天空结论依据 |
| `build/verification/r3-indirect-lighting/r3b/slice4b/sky-visibility/backend-d3d12` | 2.642 | 长流程取消与失败记录 | 程序可重编；失败观测不可替代 | 保留：GBV/天空结论依据 |

本次新增保留范围：`build/verification/r3-indirect-lighting/r3b/lattice-check/`、`unified-grid/`、`fit-padding/`（含 GISkyPlaced、GISkyTight、placement-check 用户原图）、`finalization/`。本轮未重测其大小；这些运行材料均不进入 Git 分组，不因可重建就删除历史失败证据。

### 可单独清理的增量链接缓存

以下 `.ilk` 只服务增量链接，不是 exe、PDB、日志或图像。删除后可用现存源文件/历史提交和已有命令重新链接；不影响保留程序的直接运行。本批仅给清单，未删除。

| 路径 | 大小 MiB | 内容 | 能否重建 | 建议与理由 |
|---|---:|---|---|---|
| `build/verification/r3-indirect-lighting/r3b/slice3/manual-scene/prepare_scene.ilk` | 30.207 | MSVC 增量链接缓存 | 可以，重新链接 | 可删：不参与运行或符号分析 |
| `build/verification/r3-indirect-lighting/r3b/slice3/quality-scene/prepare_room.ilk` | 32.107 | MSVC 增量链接缓存 | 可以，重新链接 | 可删：不参与运行或符号分析 |
| `build/verification/r3-indirect-lighting/r3b/slice3/quality-scene/prepare_scene.ilk` | 32.139 | MSVC 增量链接缓存 | 可以，重新链接 | 可删：不参与运行或符号分析 |
| `build/verification/r3-indirect-lighting/r3b/slice3b/diagnostic-d3d12.ilk` | 236.915 | MSVC 增量链接缓存 | 可以，重新链接 | 可删：不参与运行或符号分析 |
| `build/verification/r3-indirect-lighting/r3b/slice3b/diagnostic-vulkan.ilk` | 236.915 | MSVC 增量链接缓存 | 可以，重新链接 | 可删：不参与运行或符号分析 |
| `build/verification/r3-indirect-lighting/r3b/slice3b/sampler-before.ilk` | 236.919 | MSVC 增量链接缓存 | 可以，重新链接 | 可删：不参与运行或符号分析 |
| `build/verification/r3-indirect-lighting/r3b/slice3b/sponza-current.ilk` | 264.074 | MSVC 增量链接缓存 | 可以，重新链接 | 可删：不参与运行或符号分析 |
| `build/verification/r3-indirect-lighting/r3b/slice3b/sponza.ilk` | 246.258 | MSVC 增量链接缓存 | 可以，重新链接 | 可删：不参与运行或符号分析 |
| `build/verification/r3-indirect-lighting/r3b/slice4/diffuse-gate/diffuse.ilk` | 248.416 | MSVC 增量链接缓存 | 可以，重新链接 | 可删：不参与运行或符号分析 |
| `build/verification/r3-indirect-lighting/r3b/slice4/prepare_ui.ilk` | 33.976 | MSVC 增量链接缓存 | 可以，重新链接 | 可删：不参与运行或符号分析 |
| `build/verification/r3-indirect-lighting/r3b/slice4b/energy/measure.ilk` | 258.897 | MSVC 增量链接缓存 | 可以，重新链接 | 可删：不参与运行或符号分析 |
| `build/verification/r3-indirect-lighting/r3b/slice4b/indirect-diagnosis/diagnose.ilk` | 249.940 | MSVC 增量链接缓存 | 可以，重新链接 | 可删：不参与运行或符号分析 |
| `build/verification/r3-indirect-lighting/r3b/slice4b/prepare_ui.ilk` | 33.976 | MSVC 增量链接缓存 | 可以，重新链接 | 可删：不参与运行或符号分析 |
| `build/verification/r3-indirect-lighting/r3b/slice4b/sky-visibility/compare.ilk` | 250.459 | MSVC 增量链接缓存 | 可以，重新链接 | 可删：不参与运行或符号分析 |
| `build/verification/r3-indirect-lighting/r3b/slice4b/sky-visibility/d3d_creation.ilk` | 250.347 | MSVC 增量链接缓存 | 可以，重新链接 | 可删：不参与运行或符号分析 |
| `build/verification/r3-indirect-lighting/r3b/slice4b/sky-visibility/d3d_native_creation.ilk` | 250.363 | MSVC 增量链接缓存 | 可以，重新链接 | 可删：不参与运行或符号分析 |
| `build/verification/r3-indirect-lighting/r3b/slice4b/sky-visibility/native-standalone/command_lifetime.ilk` | 0.726 | MSVC 增量链接缓存 | 可以，重新链接 | 可删：不参与运行或符号分析 |
| `build/verification/r3-indirect-lighting/r3b/slice4b/sky-visibility/native-standalone/texture_lifetime.ilk` | 0.990 | MSVC 增量链接缓存 | 可以，重新链接 | 可删：不参与运行或符号分析 |
| `build/verification/r3-indirect-lighting/r3b/slice4b/sky-visibility/sponza.ilk` | 250.299 | MSVC 增量链接缓存 | 可以，重新链接 | 可删：不参与运行或符号分析 |

这些缓存合计 **3.070 GiB**；源码、exe/PDB、SDK 对照、场景、原始日志与图全部留在保留范围。

## 11. 提交分组

沿用原 §11 的两组方案：**A 完整实现 → B 文档定稿**。线框已独立提交 `301d2a93`，不再重复分组。按完整路径归属，不按 hunk 重写实现。

- `editor_lighting_bake.cpp` 同时承担捕获/几何、UI 阶段与发布；`forward_render_pipeline.cpp` 同时承载绑定退休、天空几何与预览球；`test_forward_transparency.cpp` 同时覆盖行对齐、天空、发布和预览，不能按行为拆成互相缺依赖的提交。
- 真实 kind 资产、UI、图标与发布测试共用调用方；资源格式、shader 源、双后端二进制及 package 必须同组。
- B 依赖 A 的语义，不改编译输入；T1/gap-closure/save-system 的改动仅为发布名称/引用同步。
- 本清单覆盖定稿开始时全部 **116 个非 build/ 路径**，每个恰好一组。所有 build/ 内容不进入任何组，也不强制加入 Git。

| 组 | 路径数 | 依赖 | 英文 Conventional Commit 信息 |
|---|---:|---|---|
| A：完整产品、测试、工具与资源 | 101 | 线框基线 `301d2a93` | `feat(lighting): add irradiance authoring and geometry-aware sky reflections` |
| B：合同、架构说明与验收交接 | 15（14 个有内容差异） | A | `docs(lighting): finalize reachable-space acceptance and handoff` |

执行记录：A 已提交 `ecc96f83`；B 为本文所在的文档提交。A 的旧/新资产实现被 Git 识别为一次重命名，按路径盘点仍分别登记删除与新增，共 101 个路径。

### A 的验证依据

以下均为当前产品内容的已有日志；本次只定稿文档，不因分组重复运行 GPU/CPU 构建。

- [canonical Editor 与相关目标构建](../../build/verification/r3-indirect-lighting/r3b/fit-padding/build.log)、[等待修订后的双后端重建](../../build/verification/r3-indirect-lighting/r3b/fit-padding/build-timeout.log)。
- [125 个不同 CPU 用例汇总](../../build/verification/r3-indirect-lighting/r3b/fit-padding/cpu-summary.json)；UI/资产接线与预览球的此前证据见 [slice4b](../../build/verification/r3-indirect-lighting/r3b/slice4b/verification.md)及 [closeout-fixes](../../build/verification/r3-indirect-lighting/r3b/closeout-fixes/verification.md)。
- [每后端 18 项 GPU 汇总](../../build/verification/r3-indirect-lighting/r3b/fit-padding/gpu-summary-final.json)、[Vulkan 核心](../../build/verification/r3-indirect-lighting/r3b/fit-padding/gpu-vulkan.xml)、[Vulkan Clear](../../build/verification/r3-indirect-lighting/r3b/fit-padding/gpu-extra-vulkan.xml)、[Vulkan 薄墙最终串行](../../build/verification/r3-indirect-lighting/r3b/fit-padding/thin-wall-serial-300.xml)、[D3D12](../../build/verification/r3-indirect-lighting/r3b/fit-padding/gpu-d3d12.xml)。物理门槛未放宽。
- `gpu-extra-vulkan.xml` 是保留的混合运行：Clear 通过、薄墙旧 180 s 超时失败；最终汇总只引用其中 Clear，薄墙引用后续 300 s 串行通过记录。按用例核对最新有效结果，不把整个旧 XML 写成全过。
- [shader 源/二进制/package 检查](../../build/verification/r3-indirect-lighting/r3b/fit-padding/shaders.log)、[既有测试逐路径理由](../../build/verification/r3-indirect-lighting/r3b/fit-padding/test-edit-reasons.md)、[check_test_edits.py](../../build/verification/r3-indirect-lighting/r3b/fit-padding/test-edits-final.log)。
- [Placed 原始一致性数据](../../build/verification/r3-indirect-lighting/r3b/fit-padding/placement-check/consistency.json)及 §9.5 的可达空间用户签核。

### B 的验证依据

- 用户本次明确裁定 spec §9 的验收范围、可达空间签核、后续队列与提交授权；原图和物理数据保留，不将穿墙异常伪写为已修复。
- 全仓 [include](../../build/verification/r3-indirect-lighting/r3b/finalization/include.log)、[error policy](../../build/verification/r3-indirect-lighting/r3b/finalization/error-policy.log)、[钉定 clang-format](../../build/verification/r3-indirect-lighting/r3b/finalization/clang-format.log)。
- [archmap check](../../build/verification/r3-indirect-lighting/r3b/finalization/archmap-check.log)、[生成](../../build/verification/r3-indirect-lighting/r3b/finalization/archmap-generate.log)、[generated check](../../build/verification/r3-indirect-lighting/r3b/finalization/archmap-generated.log)、[13 项工具测试](../../build/verification/r3-indirect-lighting/r3b/finalization/archmap-tests.log)、[diff 检查](../../build/verification/r3-indirect-lighting/r3b/finalization/diff-check.log)。
- [本次 check_test_edits.py](../../build/verification/r3-indirect-lighting/r3b/finalization/test-edits.log)列出同一组 9 个已有测试路径，理由沿用 A 的逐路径记录；本次没有修改测试或代码。

### A：精确路径列表（101 个）

```text
 M editor-app/app/CMakeLists.txt
 M editor-app/app/product/composition/editor_command_menus.cpp
 M editor-app/app/product/composition/editor_product_main_menu.cpp
 M editor-app/app/product/composition/editor_scene_product_units.cpp
 M editor-app/app/product/dispatch/editor_asset_browser_session.cpp
 M editor-app/app/product/dispatch/editor_inspector_intent_route.cpp
 M editor-app/app/product/dispatch/editor_inspector_intent_route.h
 M editor-app/app/product/editor_domain_session.cpp
 M editor-app/app/product/editor_domain_session.h
 M editor-app/app/product/editor_lighting_bake.cpp
 M editor-app/app/product/editor_lighting_bake.h
 M editor-app/app/product/editor_lighting_bake_inputs.cpp
 M editor-app/app/product/editor_product_surface.cpp
 M editor-app/app/product/editor_project_assets.h
 D editor-app/app/product/editor_reflection_bake_assets.cpp
 M editor-app/app/product/interaction/editor_scene_edit_coordinator.cpp
 M editor-app/app/product/interaction/editor_scene_edit_coordinator.h
 M editor-app/app/product/projection/editor_asset_browser_projector.cpp
 M editor-app/app/product/projection/editor_asset_browser_projector.h
 M editor-app/app/product/projection/editor_hierarchy_projector.cpp
 M editor-app/app/product/projection/editor_inspector_projector.cpp
 M editor-app/app/product/projection/editor_inspector_projector.h
 M editor-app/app/workbench/command/editor_command_router.cpp
 M editor-app/app/workbench/editor_workbench.cpp
 M editor-app/app/workbench/viewport/editor_viewport_picker.cpp
 M editor-app/app/workbench/viewport/editor_viewport_picker.h
 M engine/rendering/pipelines/forward/CMakeLists.txt
 M engine/rendering/pipelines/forward/forward_frame_uniforms.h
 M engine/rendering/pipelines/forward/forward_material_bindings.cpp
 M engine/rendering/pipelines/forward/forward_material_bindings.h
 M engine/rendering/pipelines/forward/forward_render_pipeline.cpp
 M engine/rendering/pipelines/forward/forward_render_pipeline.h
 M engine/rendering/pipelines/forward/forward_render_pipeline_internal.h
 M engine/rendering/pipelines/forward_runtime_provider/forward_runtime_provider.cpp
 M engine/rendering/render_assets/environment/cube_prefilter.cpp
 M engine/rendering/render_assets/environment/cube_prefilter.h
 M engine/rendering/render_assets/environment/irradiance_probe_convolution.cpp
 M engine/rendering/render_assets/environment/irradiance_probe_convolution.h
 M engine/rendering/render_residency/render_residency_manager.cpp
 M engine/rendering/render_residency/render_residency_manager.h
 M engine/rendering/render_runtime/render_pipeline_device_services.h
 M engine/rendering/render_runtime/render_runtime_instance.cpp
 M engine/rendering/render_runtime/render_view_request.h
 M engine/rendering/scene_renderer/render_scene_source.cpp
 M engine/resource/resource_types/irradiance_volume_resource.cpp
 M engine/resource/resource_types/irradiance_volume_resource.h
 M engine/ui/editor_documents/create_entity_command.cpp
 M engine/ui/editor_documents/create_entity_command.h
 M engine/ui/editor_surfaces/editor_inspector_surface.cpp
 M engine/ui/editor_surfaces/editor_inspector_surface.h
 M engine/ui/editor_surfaces/editor_scene_hierarchy_surface.cpp
 M engine/ui/editor_surfaces/editor_scene_hierarchy_surface.h
 M engine/ui/ui_runtime/generated/editor_icon_manifest.generated.h
 M engine/ui/ui_theme/generated/editor_icon_roles.generated.h
 M resources/engine/ui/icons/duct_editor_icons.png
 M resources/engine/ui/icons/duct_editor_icons.provenance.md
 M resources/engine/ui/icons/duct_editor_icons_2x.png
 M resources/source/design/editor_icons.manifest.json
 M shaders/common/indirect_lighting.inc
 M shaders/common/irradiance_volume.inc
 M shaders/scene_renderer/irradiance_volume.glsli
 M shaders/scene_renderer/irradiance_volume.hlsli
 M shaders/scene_renderer/scene.frag.spv
 M shaders/scene_renderer/scene.ps.dxil
 M shaders/scene_renderer/scene_indirect_debug.frag.spv
 M shaders/scene_renderer/scene_indirect_debug.ps.dxil
 M shaders/scene_renderer/scene_local_reflections.frag.spv
 M shaders/scene_renderer/scene_local_reflections.ps.dxil
 M shaders/scene_renderer/scene_local_reflections_indirect_debug.frag.spv
 M shaders/scene_renderer/scene_local_reflections_indirect_debug.ps.dxil
 M shaders/scene_renderer/scene_shadowed.frag.spv
 M shaders/scene_renderer/scene_shadowed.ps.dxil
 M shaders/scene_renderer/scene_shadowed_indirect_debug.frag.spv
 M shaders/scene_renderer/scene_shadowed_indirect_debug.ps.dxil
 M shaders/scene_renderer/scene_shadowed_local_reflections.frag.spv
 M shaders/scene_renderer/scene_shadowed_local_reflections.ps.dxil
 M shaders/scene_renderer/scene_shadowed_local_reflections_indirect_debug.frag.spv
 M shaders/scene_renderer/scene_shadowed_local_reflections_indirect_debug.ps.dxil
 M shaders/shader_packages.ductshader
 M tests/integration/rendering/test_forward_transparency.cpp
 M tests/shared/irradiance_volume_fixture.h
 M tests/unit/editor_app/test_editor_asset_browser_projector.cpp
 M tests/unit/editor_app/test_editor_lighting_bake.cpp
 M tests/unit/editor_app/test_editor_product_projection.cpp
 M tests/unit/editor_app/test_editor_project_assets.cpp
 M tests/unit/rendering/test_forward_pipeline.cpp
 M tests/unit/rendering/test_irradiance_probe_convolution.cpp
 M tests/unit/resource/test_irradiance_volume_resource.cpp
 M tools/asset_database/lighting_bake_package.cpp
?? editor-app/app/product/editor_lighting_assets.cpp
?? engine/rendering/pipelines/forward/irradiance_probe_preview_pass.cpp
?? engine/rendering/pipelines/forward/irradiance_probe_preview_pass.h
?? resources/source/design/icons/48/icon-editor-irradiance-volume-48-filled.svg
?? shaders/scene_renderer/irradiance_probe_preview.frag.glsl
?? shaders/scene_renderer/irradiance_probe_preview.frag.hlsl
?? shaders/scene_renderer/irradiance_probe_preview.frag.spv
?? shaders/scene_renderer/irradiance_probe_preview.ps.dxil
?? shaders/scene_renderer/irradiance_probe_preview.vert.glsl
?? shaders/scene_renderer/irradiance_probe_preview.vert.hlsl
?? shaders/scene_renderer/irradiance_probe_preview.vert.spv
?? shaders/scene_renderer/irradiance_probe_preview.vs.dxil
```

### B：精确路径列表（15 个）

```text
 M docs/architecture/01-core/03k-render-pipeline-forward.md
 M docs/architecture/02-systems/06-resource.md
 M docs/architecture/02-systems/06a-asset-identity-database.md
 M docs/architecture/02-systems/25-save-system.md
 M docs/architecture/05-infrastructure/15-build-system.md
 M docs/architecture/05-infrastructure/editor-app.md
 M docs/architecture/CODEBASE_REALITY.md
 M docs/plans/batch-gap-closure-research.md
 M docs/plans/batch-r3-indirect-lighting-spec.md
 M docs/plans/batch-r3b-irradiance-probes-research.md
 M docs/plans/batch-r3b-irradiance-probes-spec.md
 M docs/plans/batch-t1-texture-compression-spec.md
 M docs/reference/editor-ui/control-catalog.md
 M docs/reference/editor-ui/scene-tool-panels.md
?? docs/plans/r3b-workspace-handoff.md
```

### 归属与提交核对

- 无归属路径：空；跨组重复路径：空；build/ 路径：0。
- `docs/architecture/05-infrastructure/15-build-system.md` 登记在 B，但内容无差异，不制造变更；暂存时允许索引刷新清除其脏标记。
- 新增 shader 源、SPIR-V/DXIL、package、图标 SVG/manifest/atlas/生成头全部属于 A；没有漏加未跟踪资源。
- 旧 reflection-only 资产实现删除与 lighting 资产实现新增同属 A，作为同一职责迁移接收。
- 原始分组及实际提交核对保存在 `build/verification/r3-indirect-lighting/r3b/finalization/`；本轮只提交，不推送、不清理。

摩擦/缺口：Git 提交曾被 17:55 遗留空索引锁阻挡；确认没有 Git 进程且可独占打开后仅清除失效锁，记录见 `finalization/index-lock-recovery.log`。未执行 §10 清理。性能与反射模型工作保持后续队列。


### GPU烘焙与计时收口（2026-10-25）

本次将GPU处理/吞吐和完整帧计时/Profiler覆盖合为一个可构建提交：`feat(rendering): run lighting bake processing on the GPU`。两者共同修改LightingBake的阶段、结束和发布入口；不为拆分构造已撤回的旧计时版本。完整路径清单和验证对应见[原报告§11](../../build/verification/r3-indirect-lighting/r3b/gpu-bake/implementation/verification.md#11-完整帧计时与测量驱动优化)及同目录`closeout-commit-paths.json`，build内容全部排除，不推送。

结论分别保留：GPU烘焙已实现；计时修正完成；C1/C2经测量决定不做。正常Release Vulkan为107.690 s，120 s通过；P99 50.515 ms未通过，用户明确接受暂留。D3D12正常Release Sponza耗时未测。下一优化批不在本次提交授权内。

当前验证：Debug/Release构建通过，Vulkan与D3D12产品回归各31/31；正式帧计时、缓冲采样和延迟编号的定向证据与未变的数值/物理证据复用。测试编辑理由及全仓检查结果见原报告，不把旧候选绿灯冒充新增回归。

## 12. 双报告审查整改

执行依据：[3847bb5到0d4e7e6双报告合并审查](https://chatgpt.com/space/page_270ba069c93c8191b3e2324fdc1c3a09)。用户已授权按报告修复，一批验证完成即提交，不推送；不再逐批请示。原验收工程和已接受的P99欠账保持原裁定，正确性问题不由该裁定豁免。

| 顺序 | 范围 | 当前结果 |
|---|---|---|
| 1 | N01 外置vcpkg | `0afd74b3`；triplet改为自包含的钉定默认值；Windows与Linux冷配置各8项通过，外置根且fixture无extern的真实vcpkg依赖规划通过；DirectXTex Debug优化及CRT不变 |
| 2 | N02/N03、T01、M01 | `daf30f96`；GPU来源显式导出/导入读取范围；Forward声明Fragment/Vertex读取；同layout复制写入仍同步，mirror显式导出CopySrc；统一读回消费/清票/退休。三槽背压、独立内容、复用、取消、partial abort/retry与关闭帧证明均有真实owner回归。FrameGraph79、GpuRuntime45、RenderRuntime68通过；Vulkan同步验证与D3D12产品各31项、资源合同各4项通过 |
| 3 | N04/N05/N06、M02 | `b25770b6`；输入解析完整返回无GI；作者删除/替换不继承旧结果，CPU/GPU两view按volumeId联结；非物理编辑只重核物理输入，不停止自动工作或改写捕获provenance。真实删除/替换、Rename、方向光变换、Undo/Redo回归通过；RenderRuntime69、Editor21、Vulkan同步验证/D3D12产品各33项通过 |
| 4 | N07/N08 | `7ddc4723`；按Scene已知归属、作者关联与Scene目录发现目标，严格重核recipe/sidecar；已提交未采用或提交后取消再Prepare保留同一身份，无关坏recipe只保留行诊断。publication12项与提交后取消1项、Editor12项、Vulkan产品2项/D3D12产品3项通过；不放宽引用扫描或并发校验 |
| 5 | N09/N10 | `be09e2e3`；最终编码按共享队列剩余预算切块，scratch与ticket有界、满额背压，整套校验/退休后交付；只编码最终targets。Clone复制源与geometry借用分开，按真实初始化退休释放前代。Runtime71项、两后端资源各2项及产品各35项通过；包2.0/24B ABI及shader验证同步 |
| 6 | N11/N12/N13、M08 | `0ec6f80d`；三段HDR统一有限FP16存储策略，捕获源共用hash/decode、解码前预算；DENV2/meta在共享事务成组发布并先恢复再读归因。按2026-10-26用户决定保留大文件，journal4记录字节数、有界流式hash/备份/恢复，默认项目预算不变。GI真实bounds取景、Fit过滤作者Visible；HDR10、CLI19、事务30（含512MiB+1恢复）、目录64、ProjectImport75、取景25、产品8、SHA-256 3项及原子IO5项通过 |
| 7 | CPU参考退役、T02/T03、M01–M06/M09 | `6cfd8dc4`；GPU-only capture/encoder及独立物理预期接线完成；SceneSource统一照明/预览选择、GI来源互斥、共享不可变内容与canonical identity，显式shader包初始化及64B共享ABI，publication阶段和实际Profiler限额收敛。两后端数值各37项、产品各41项、历史renderer完整RGBA精确对照各1项通过；required Editor目标15项通过，其中六项真实焦点/读回/上传恢复由用户协助窗口焦点完成。Runtime71、Forward62、资源14、相关Editor29、拾取/marker/frame28、Profiler31、实际GPU计时7项通过；M03拾取边界按下方用户裁定执行 |
| 8 | A01–A03、M10 | 保留非重叠self-copy；D3D12内部scratch沿既有registry提交/退休，Vulkan补齐复合读写可见性。两后端原生范围/零大小/重叠/链式内容/abort与退休验证通过；Vulkan BC imageHeight 0/8/9/12预检和原生验证通过；空布局直接Dispatch及root signature切换通过。DXGI基础16项映射收敛为低依赖私有头并逐项核对等价；Native Vulkan同步验证8项、D3D12 Required+GBV 8项通过，GPU Runtime45、allocator15、resource-state11项通过，canonical Editor重建通过 |

证据续写现有 `gpu-bake/implementation/verification.md` §12；各批原始日志放 `build/verification/r3-indirect-lighting/r3b/review-fixes/`，不提交。

### M03 拾取边界裁定（2026-10-26）

用户明确将审查中的“拾取消费同一帧记录”改为“共享实体身份与几何规则，保持绘制和命中一致”。
本批统一照明与预览的资源选择，并以互斥类型表示 GI 的 CPU/GPU 来源；拾取保持现有流程，
不增加上一帧缓存、不重排 UI/Extract。相关既有回归检查相机转动、非中心投影、正交视图及命中；
若发现实际错位，只报告可复现输入与最小修复范围，不自行扩大架构。

### 临时基线清理完成（2026-10-26）

用户已手动删除以下两项，本轮复核确认两个路径均不存在：

- 临时源码及构建目录：`build/baseline-36121686`。
- 源码归档：`build/verification/r3-indirect-lighting/r3b/review-fixes/cpu-retirement/baseline-source.tar`。

已提交的两后端基线图像、重现 patch/README 及运行验证记录均保留，临时基线清理不再是未决项。
原工程人工视觉与已接受性能欠账不变。
