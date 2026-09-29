# Project Manager 布局试点施工合同

> 归档：2026-09-29。对应代码已经在仓库里。现行行为以源码和架构文档为准，本文不再是施工入口。

修订日期：2026-09-10。适用仓库：`D:\project\Duct Engine`。

**状态：Codex 已核对源码并完成 A/B/C 裁定；2026-09-13 A/B/C 已施工并验证，2026-09-18 同步：A/B/C 已提交（`963999a8`），自动测试通过；A2 人工视觉仍未签。**
本文是布局试点的唯一施工合同。[翻新总计划](../../plans/codebase-renovation-plan.md)只维护入口和进度。

**2026-09-11 接续：全仓命名计划已撤销，布局试点不再等待词汇裁定。**
沿用现有 `ProjectManager` 家族，局部命名按[命名规则](../../engineering/naming-contract.md)处理，不应用旧 `Pm` patch，也不清理命名 baseline。

## 1. 目标、起点与边界

目标：让入口校验、内部计算、缩放和绘制顺着读得懂，删除没有产品消费者的重复布局接口。
保持现有可达失败行为、正常布局数字、视觉和交互；Navigation 恢复根错误是下文明确批准的诊断变化。

审查起点：`252a2adfffb057814b64b1cfcd700f75b712b326`。审查时 C++ 无未提交差异；
工作树有治理文档、内存计划及其他会话材料。消费者由 CodeGraph 与全仓自有 C++ 定向引用搜索交叉核对。
开工时记录实际 HEAD、相关 diff；保留其他工作，不 reset/clean/stash，不提交或推送。

遵守 AGENTS、[维护规则](../../engineering/code-maintenance.md) §1～§3/§5、
[错误策略](../../architecture/01-core/error-policy.md)、[命名合同](../../engineering/naming-contract.md)、
[UI 合同](../../engineering/ui-language-contract.md)及 OVR-004/007/008/006/011。

本批不改 Button、Canvas/Frame/Window 生命周期、窗口约束、控件语义、视觉数字或 Result 基础库。
不合并五个 modal，不新建布局框架/公共校验器/库，不启动内存任务，不重扫 Result。
不修改 literal、持久键或测试名来配合命名；本批明确删除的三个测试除外。

## 2. 已核实的输入与消费者

产品路径：`ProjectManagerSurfaceRoute → DrawProjectManagerSurface → ResolveProjectManagerSurfaceLayout`。
Route 不直接调用布局函数。

- `Canvas::WindowSize()` 提供当前窗口尺寸，没有类型级最小值。Surface 检查
  `contentTopInset` 有限、非负且小于窗口高度，再计算内容区。
- `MakeDrawContext → Context::LayoutScale → ResolveLayoutScale(ScaleEnvironment)` 验证缩放环境，
  返回以 `userScale` 为值的 `LayoutScale`，有限且在 `(0,8]`。不是再乘一次 framebuffer scale。
  本次绘制使用保存的缩放值；逻辑画布为内容区除以该值，仍需检查有限性和最小尺寸。
- 正式窗口逻辑下限 760×624，含 64 高的 chrome；布局内容区下限 760×560。
  平台窗口限制不能替代公开布局函数的输入检查，preview/测试/派生尺寸不受该保证。
- 多数布局以逻辑像素输入和输出，随后统一缩放。PreviewHeight 只做比例计算：
  产品传入 `cardWidth - Scaled(20)` 或 `previewWidth`，可能已在窗口坐标中且不保证为正。
  它的输入输出必须同空间，不能强改成“只接受逻辑像素”或无失败的 `float`。
- 布局值仅用于这次绘制；后续窗口尺寸或缩放改变后重新计算，不能缓存后跳过入口。

审查时的直接消费者：

| 现有符号组 | 生产消费者 / 处理 |
|---|---|
| SurfaceLayout | DrawProjectManagerSurface；保留公开 Result 入口 |
| ResponsiveLayout 函数及指标结构 | 仅 SurfaceLayout；按 §3 收为内部计算 |
| TemplateToolbarLayout | DrawProjectManagerTemplateToolbar |
| Settings / NewProject / SaveTemplate / Confirmation / Feedback ModalLayout | 各自 Draw…Modal；五个公开入口保留 |
| TemplateDetailActionsLayout | DrawProjectManagerTemplateDetail |
| TemplatePreviewHeight | DrawTemplateList、DrawProjectManagerTemplateDetail |
| TemplateColumnCount | DrawTemplateList |
| TextButtonWidth | modal footer、project toolbar |
| CenteredContentLayout / ButtonVerticalLayout | DrawProjectManagerNavigation；保留 |
| ActionContentLayout 函数 | 仅 Adaptive 和一个测试；按 §5 删除 |
| AdaptiveActionContentLayout 函数 | 仅两个测试；按 §5 删除 |
| ScaleProjectManagerRect / ScaleLayout | 实际缩放消费者保留并按 §6 复用 |

这些是审查时的用途，不把行数、函数数量或零产品调用单独当作好坏标准。

## 3. 裁定 A：responsive 收为内部普通计算

**批准去掉重复 Result，但同时收回公开入口。** 不能只在公共头里去掉 Result，
留下一个无校验且隐含 `width >= 760` 的新公共合同。

固定施工：

1. `project_manager_responsive.h` 保留被多处消费的 `ProjectManagerResponsiveClass` 枚举。
   移除公开 `ProjectManagerResponsiveLayout` 指标结构、resolver 声明和不再需要的 Result include。
2. 将指标结构与三档计算移入 `project_manager_surface_layout.cpp` 匿名 namespace。
   私有名称使用 `ResponsiveMetrics` / `GetResponsiveMetrics`；不加 ProjectManager 前缀。
   函数直接返回指标值，只由 SurfaceLayout 在有限性及 760×560 检查成功后调用。
3. 逐字段保留三档指标和 900/1160 的分支边界。删除没有任何读取点的 `twoRowToolbar` 字段，
   Surface 当前如何按档决定 toolbarHeight 就保持如何决定，不改成另一套算法。
4. 删除只承载该函数的 `project_manager_responsive.cpp`，从同目录 CMake 源文件列表移除这一项。
   枚举头及其他 include 消费者保留；不删除整个 responsive 类型族，不创建替代 TU 或 CMake target。
5. SurfaceLayout 保留入口 InvalidData 和原文；随后直接取得指标、计算布局并返回值。
   不新增重复校验、断言包装层或“已验证宽度”公共类型。

**常量裁定：** 760/560 继续以布局 cpp 的私有 `kMinimumWidth/kMinimumHeight` 单点表达。
移走 responsive 的重复校验后不再需要新增公共 `kProjectManagerMinimumLogical…` 常量，
也不允许 responsive.cpp 反向包含 layout.h。平台窗口约束中的 760/624 属于独立窗口合同，本批不改。

## 4. 裁定 B：按清单删除，不能一律删第二个 if

保留所有对外入口的有限性/范围检查、错误码与原文。仅批准删除下面六个函数的指定派生检查。
返回结构、计算顺序、clamp/min/max、常量不变。

| 函数 | 删除的派生条件 | 当前常量和入口下的证明 |
|---|---|---|
| SurfaceLayout | `bodyHeight <= 0 || listWidth <= 0` | bodyHeight 至少 312；Narrow/Compact/Wide 的 listWidth 下界分别为 728/556/800 |
| SettingsModalLayout | `modalWidth <= 0 || contentHeight <= 0 || controlWidth + padding*2 >= modalWidth` | modalWidth=640，contentHeight 至少 406，控制列需求 340 < 640 |
| SaveTemplateModalLayout | `modalWidth <= 0 || contentHeight <= 0 || leftColumnWidth <= 0` | modalWidth=720，contentHeight 至少 406，leftColumnWidth=408 |
| ConfirmationModalLayout | `width <= 0 || contentHeight <= 0` | width 至少 480，contentHeight=108；输入 preferredModalWidth 已检查有限且正 |
| FeedbackModalLayout | `width <= 0 || contentHeight <= 0` | width=560，contentHeight=122 |
| TemplateDetailActionsLayout | `startY <= 0 || width <= 0` | panelWidth>40；Compact 最紧的三按钮 startY 至少 130，非 Compact 至少 346 |

**NewProjectModalLayout 的完整第二个 if 保留。** 不把它套进上表。
初稿“左列总是至少 320”的推断忽略了 float 精度：以
`canvasWidth = preferredRightColumnWidth = 17179869184.0F`（2^34），`canvasHeight = 560.0F`，
逐步 float 运算会使 `innerWidth - 28 - 320` 和 innerWidth 相同，
最终 `leftColumnWidth == 0`。输入都能通过现有入口，这条 InvalidData 是可达失败。
本轮用 Python binary32 逐操作舍入重算得到该反例；未运行引擎 C++ 测试，施工时由 §7 回归验证。

不能改画布上限、改 double、加 clamp 或返回零宽成功来制造“不可达”。
未列入表的二次检查全部保持，例如 TemplateToolbar 的搜索区域检查。
常量以后若变，需重新审查受影响计算；不为防未来改错而补回一套运行时重复校验。
测试的边界输入/预期数字保持独立字面量，不全部换成生产常量后自证一致。

## 5. 裁定 C：删除无人消费的 Action / Adaptive 两个函数

**删除，不保留第二套没有产品调用者的按钮列策略，也不把它接进 Button。**

删除声明、实现以及只服务它们的私有常量：
`kMinimumActionButtonWidth`、`kActionIconColumnRatio`、`kActionTextColumnOffset`。
删除 layout 测试中的三个专属用例：

- `AlignsDetailActionsToOneIconAndTextColumn`
- `KeepsDetailActionColumnsWhenMeasuredTextFits`
- `CentersDetailActionGroupWhenDpiScaledTextWouldOverflow`

**必须保留：** `ProjectManagerActionContentLayout` 数据结构仍由 CenteredContentLayout 返回；
Centered、Vertical、TemplateDetailActionsLayout 及其产品调用与测试都保留。不要按 Action 子串删类型或其他函数。

生产实际走 `editor_widgets::Button → PlaceProjectManagerContent`，按钮策略仍归该实现。
它和待删 Adaptive 的窄宽行为本来不同，不能宣称二者等价、拿旧 helper 测试当 Button 证据，
或把 helper 的报错政策移植过去。不新增第三份 helper，不为移走测试改 Button。
命名历史表/基线里的旧名是历史证据，不顺手重录整个 baseline 或改历史映射。

## 6. 调用方整理与错误合同

### 6.1 Navigation 保留子错误

`DrawProjectManagerNavigation` 当前将 Centered/Vertical 的错误换成泛化 InvalidData。
改为先水平、后垂直的两个 `DUCT_TRY_ASSIGN`，之后直接读取成功值：

```cpp
DUCT_TRY_ASSIGN(const auto horizontal,
                ResolveProjectManagerCenteredContentLayout(
                    settingsWidth, settingsIconSize, settingsIconTextGap, settingsLabelSize.x));
DUCT_TRY_ASSIGN(const auto vertical,
                ResolveProjectManagerButtonVerticalLayout(
                    settingsMax.y - settingsMin.y, settingsIconSize, settingsLabelSize.y));
```

示例沿用审查时公共旧名，施工使用命名终稿。失败时保留子错误的 code/subsystem/root message/origin，
宏追加其正常传播位置帧；不再构造“navigation settings content is invalid”根错误。
两项都失败时先报告水平错误；水平失败后不再执行垂直的纯计算。
不要移动之前的 HitTarget/绘制/输入处理，也不能声称这个绘制函数因此获得事务回滚。

### 6.2 复用 ScaleLayout

- TemplateToolbar：先取得逻辑布局，再调用已有 `ScaleLayout(toolbar, context.uiScale)`；
  代替 allFilter/builtInFilter/customFilter/search 四次单独 ScaleRect。
- TemplateDetail actions：一次已有 ScaleLayout 代替三个 rect 缩放和 compatibleEngineY 手乘。
  已核实重载涵盖这些字段；showDelete 不缩放。
- 其余 modal 已使用 ScaleLayout，只收拢这些布局调用旁的纯错误传播：
  `auto r=Resolve…; if(r.IsErr()) return Err(TakeError()); …Unwrap()`
  改为 `DUCT_TRY_ASSIGN`，成功值作用域与一次求值保持。
- 不清扫整个文件的所有 IsErr；不改变 modal 开关、结束/清理次序；不把绘制返回值改 void。
  原裸传播变为宏后允许追加一个空文本位置帧；不要声称帧数逐字相等。
- 保留现有 Rect 与 ScaleRect/ScaleLayout 工具，不另造泛型字段遍历、成员指针表或新包装层。
  这些共享工具的名字沿用现状，不在布局批次单独重命名。

Surface/modal/toolbar/preview/column/text-width/Centered/Vertical/detail-actions 的 Result 均保留。
没有新的正常缺失情形，不引入 optional 或 UnwrapOr 默认布局。
`PreviewHeight` 接受实际派生宽度，其失败可达；“只有一行除法”不能作为删 Result 的理由。

## 7. 测试要求

复用现有成功数字、边界、不同缩放和点击行为断言；不为每个 helper 创建镜像测试/新 target。
删除 §5 的三个无生产消费者用例，新增下面的真实区别：

| 场景 | 必须断言 |
|---|---|
| Surface 高度低于下限 | (760,559) 返回 InvalidData，宽 759 的既有用例继续保留 |
| Toolbar 过窄 | (759,Wide) 返回 InvalidData |
| Compact 模板搜索 | (1000,Compact) 的 search.width=320、search.y=70 |
| NewProject 浮点反例 | (2^34,560,2^34) 返回现有“cannot preserve its content columns”根错误，不能输出零宽成功 |
| Navigation 水平布局失败 | 从真实 DrawProjectManagerNavigation 返回 Centered 根错误 |
| Navigation 垂直布局失败 | 水平正常时，从同一真实入口返回 Vertical 根错误 |

最后两项放现有 `test_project_manager_surface_controls.cpp`，复用 ControlsFixture/DrawControlFrame。
保持合法 Canvas/窗口、非空且合法的 tabs、正 rect：水平例用本次 context 的字体测量超出 Settings 固定宽；
垂直例用不足以容纳 icon/text 的正高度。不要加产品错误注入开关或公共 mock 接口来凑路径。
断言 code/subsystem 和原 root message，错误来源仍指向相应布局实现；不锁绝对源码行号或空上下文帧总数。
DrawControlFrame 的成功 End / 失败 Abort 继续保持。

已有 899/900/1159/1160 responsive 断点、最小 modal、模板宽高比、列数以及缩放/点击测试继续执行。
将 §4 的 NewProject 反例作为冻结现有行为的回归，同本批其余测试一起构建执行；
本次 binary32 重算是审查依据，不能当作 C++ 已通过，也不要求为这个样本单独启动一次前置构建。
测试使用有诊断的 EQ/FLOAT_EQ，必要时同用例多条字段断言，不复制实现公式作为预期值。

## 8. 固定裁定及开工条件

| 决定 | 最终执行项 |
|---|---|
| A | 普通返回值仅用于私有 responsive 计算；共享枚举保留，公开指标 API 和单函数 cpp 收回 |
| B | 删除 §4 六项指定派生检查；NewProject 完整第二个 if 与所有未列项保留 |
| C | 删除两个无生产消费者函数及三个专属测试；共享数据结构与真实 Button 保留 |

A/B/C 不再等待执行者选择。**当前只完成合同裁定；已撤销命名词表前置，布局尚未开工。**
本合同明确待删/私有化的实体直接按下文处理，不为即将删除的代码先做改名。
仍保留的 enum/类型/函数沿用现有家族；局部表达按命名规则判断，不扩大本批范围。
命名施工落地后，执行者通过映射更新本文定位信息；纯符号/路径变化不重开 A/B/C。

## 9. 验证：整批一次具名增量

本轮只核实 CMake 接线，没有运行以下命令。命名如改了 target/path，先用已批准映射确认实际接线后等价替换。

| 目标 | 位置 / 理由 |
|---|---|
| `duct_editor_surfaces` | `engine/ui/editor_surfaces/CMakeLists.txt`；布局及全部批准调用方同库 |
| `duct_test_project_manager_surface_layout` | `tests/unit/editor_surfaces/CMakeLists.txt`；布局数值和可达失败 |
| `duct_test_editor_surfaces` | 同目录；真实绘制入口、缩放、点击和新增根错误回归 |

使用现有 canonical tree，不清 cache、不新建树、不重叠构建。删除 cpp 后允许 Ninja 触发必要 CMake 自动再生成，
不为此另跑全仓 configure 或改变 target/dependency。每个测试过滤器先在模块目录 `-N` 确认非零。

```powershell
$taskNinja = ((Select-String -Path build/debug-msvc-ninja/CMakeCache.txt -Pattern '^CMAKE_MAKE_PROGRAM:FILEPATH=').Line -split '=', 2)[1]
& $taskNinja -C build/debug-msvc-ninja -n duct_editor_surfaces duct_test_project_manager_surface_layout duct_test_editor_surfaces
.\tools\run_with_watchdog.ps1 -TimeoutSeconds 900 -IdleTimeoutSeconds 180 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target duct_editor_surfaces duct_test_project_manager_surface_layout duct_test_editor_surfaces

ctest --test-dir build/debug-msvc-ninja/tests/unit/editor_surfaces -N -R "^duct_test_project_manager_surface_layout(::|$)"
ctest --test-dir build/debug-msvc-ninja/tests/unit/editor_surfaces -N -R "^duct_test_editor_surfaces(::|$)"
.\tools\run_with_watchdog.ps1 -TimeoutSeconds 300 -IdleTimeoutSeconds 120 -- ctest --test-dir build/debug-msvc-ninja/tests/unit/editor_surfaces -C Debug -R "^(duct_test_project_manager_surface_layout|duct_test_editor_surfaces)(::|$)" --output-on-failure --no-tests=error
python tools/check_error_policy.py --root .
git diff --check
```

若 MSVC 环境已初始化，用同一环境的直接 Ninja/CTest；不要重复初始化直到 cmd 行过长。
以真实退出码和测试结果记录完成，不能仅凭 exe 时间戳和空 err 文件宣称构建成功。

预算：具名预览、一次增量、两类定向测试和文本门禁，暂估约 20 分钟，实际以 dry-run/已有构建状态为准。
超预期说明根因与剩余检查，不自动升全量。已运行进程按 watchdog 管理，不关用户进程。
失败先定位，仅修本批问题并补跑受影响检查，不改期望几何掩盖回归。

不默认运行 Editor exe、全量 CTest、GPU、WSL、benchmark 或 route 测试；没有渲染/资源合同变更。
人工视觉只由用户签，自动化布局/控件测试不代签。若发生未批准的可见差异，停止相关改动。
仅移除现有 target 的源文件、更新正文不触发 archmap 全套；若实际触及 front-matter/依赖/target 合同，
按 AGENTS 执行相应检查，不能借本文豁免。

## 10. 文件范围、交付与停止条件

允许的源码（以下路径以 `engine/ui/editor_surfaces/` 为根，命名落地后按映射定位）：

- `project_manager_surface_layout.h/.cpp`、`project_manager_responsive.h/.cpp`，同目录 CMake 仅移除旧 cpp 条目。
- `project_manager_surface.cpp`、`project_manager_surface_settings.cpp`、
  `project_manager_surface_new_project.cpp`、`project_manager_surface_save_template.cpp`、
  `project_manager_surface_confirmation.cpp`、`project_manager_surface_feedback.cpp`、
  `project_manager_surface_controls_templates.cpp`、`project_manager_surface_controls_shell.cpp`、
  `project_manager_surface_controls_projects.cpp`、`project_manager_surface_templates.cpp`：
  只限布局结果取得、指定错误传播与缩放，不顺带整理其他代码。
- `project_manager_surface_internal.h` 仅必要 include 整理；已有 ScaleLayout 本身无需重写。
- `tests/unit/editor_surfaces/test_project_manager_surface_layout.cpp`、
  `tests/unit/editor_surfaces/test_project_manager_surface_controls.cpp`：仅上述回归与删除项。
- 本合同、总计划状态及确实引用被移除 API 的当前模块正文；不改 ADR/历史证据，不重录 naming baseline。

依次实施 §3 → §4 → §5 → §6 → §7 → §9。局部变量、断言组织、必要 include 和改动行格式可自行决定；
固定接口归属、删除清单、保留项、视觉常量和失败次序不能自行更换。无需逐文件交回审批。

停止相关工作并交回 Codex 的条件：发现新的真实生产消费者；公式/输入合同与本审查不同；
要更改 Button/Canvas/窗口约束/持久键；需修改布局期望值才能通过；过滤器为零或所需目标无法定位。
命名已定的纯路径变动自行对照，不作为重新做全套审计的理由。

交付：实际 diff、A/B/C 落地与保留项、构建退出码和测试发现/通过/失败/skip、未执行项及一行“摩擦/缺口”。
原始日志放忽略的 `build/verification/project-manager-layout/`，不把编译输出写进合同或聊天。
验收者 Codex；自测不叫独立验收，不提交、不推送，不自动启动 Canvas 或内存下一批。

## 11. 审查事实记录

2026-09-10：初稿 A/B/C 均已裁定。本次只改文档；读取实际实现、消费者和测试接线，并用
binary32 算术复核 NewProject 的可达失败，没有编译/运行引擎或签人工视觉。

对初稿的实质更正：NewProject 浮点反例否定“一律不可达”；SaveTemplate 左列为 408 而非 416；
不新增公共最低尺寸常量；responsive 计算私有化；无产品消费者的两个按钮 helper 删除；
补 Navigation 根错误回归；取消要求保留长名称的旧限制，命名和布局按明确顺序实施。

2026-09-13：A/B/C 施工完成并验证（起点 HEAD `79fdd604`，工作树原干净）。
responsive.cpp 整文件删除并移出 CMake，指标/三档计算私有为 `ResponsiveMetrics`/`GetResponsiveMetrics`；
§4 六项派生检查删除、NewProject 第二 if 保留；两个 Action helper、三个私有常量和三个测试用例删除；
Navigation 改两个 `DUCT_TRY_ASSIGN` 并保留子错误；Toolbar/Detail actions 复用 `ScaleLayout`；
新增 §7 六个回归场景（含 2^34 NewProject 反例与两个真实 DrawNavigation 根错误）。
构建 `duct_editor_surfaces`/`duct_test_project_manager_surface_layout`/`duct_test_editor_surfaces` 通过，
208/208 用例通过；error policy、clang-format（5 源文件）、`git diff --check` 通过。
可读性复查删除私有 `ResponsiveMetrics::detailIsDrawer`（无读取点，与 `twoRowToolbar` 同类）。
未跑 GPU/全量 CTest/人工视觉；A/B/C 已随 `963999a8` 提交，A2 人工视觉仍未签。
