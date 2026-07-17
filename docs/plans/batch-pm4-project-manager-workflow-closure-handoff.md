# Batch PM4 — Project Manager 合并整改跨电脑交接

更新时间：2026-07-18

当前分支：`codex/project-manager-chrome-visual-pass`

当前批准视觉 source：`96114103ded97caf3c2eb88615c47b01f29eaf8e`。拉取后应在当前分支历史中看到
`fix(project-manager): fail closed on unavailable project capabilities` 和批准 corpus 提交。

当前阶段：PM4 workflow Unit 0–4、A1/A2、B1–B4、C1–C4、D1–D3、E1/E2 和 PM4-R15 已完成，
E3 正在执行。仍未闭合：E3/E4；不得把 E1/E2/C4/R15 或 E3 的局部门禁通过误写成整个整改完成。

执行规范（SSOT）：`docs/plans/batch-pm4-project-manager-merge-readiness-remediation-spec.md`

本文件是跨电脑恢复快照，不替代整改规范。若本文、旧 workflow spec 与当前代码冲突，必须以当前
分支、`AGENTS.md` 和整改规范重新核实。不得从旧文档的“下一步 Unit 3”重新执行已经完成的 handoff。

## 1. 明天在另一台电脑从这里开始

当前电脑的提交必须先出现在远端，另一台电脑才能拉取。拉取后执行：

```powershell
git fetch origin
git switch codex/project-manager-chrome-visual-pass
git pull --ff-only origin codex/project-manager-chrome-visual-pass
git status --short --branch
git log -5 --oneline
```

硬门槛：

- 工作树必须为空；若不为空，先判断改动归属，不得覆盖。
- 最近历史必须包含 `f0ddc2a8`、`fe3b8dd7`、`ef1e461d`、`e26131a0`，以及 D3 的
  `fix(project-manager): fail closed on unavailable project capabilities`。
- 不从 `main` 重开，不回到已完成的 PM4 Unit 3/4，不把 `build/` 下旧截图当成远端资产。

开始工作前依次阅读：

1. `CLAUDE.md`
2. `AGENTS.md`
3. 本交接文档
4. `docs/plans/batch-pm4-project-manager-merge-readiness-remediation-spec.md`
5. `docs/reference/editor-ui/project-manager-preview-baseline.md`
6. `docs/architecture/CODEBASE_REALITY.md`
7. `docs/architecture/05-infrastructure/editor-app.md`
8. `docs/architecture/05-infrastructure/testing-gates.md`
9. `docs/engineering/agent-coding-guidelines.md`
10. `docs/engineering/project-coding-overrides.md`

## 2. 当前真实进度

### 2.1 PM4 workflow 已完成

| 阶段 | Commit | 结果 |
|---|---|---|
| Unit 0 | `8cb1ad9b` | 修正文档 truth，建立 PM4 执行规范 |
| Unit 1 | `e5845854` | 正式入口接入真实 ProjectIndex-backed content |
| Unit 1/2 boundary | `2369ca83` | 锁定 Open/Create 必须等待 handoff sink |
| Unit 2 | `6d8b52ec` | finalized action、Manager-local workflow、异步 native dialog |
| Unit 3 | `4b780f0e` | typed launch request、Manager teardown、bootstrap revalidation |
| Unit 4 / DPI closure | `d9e70326` | truth docs、正式入口和 DPI/交互初轮收口 |

旧 `batch-pm4-project-manager-workflow-closure-spec.md` 只保留历史执行证据，不再是下一步工作入口。

### 2.2 合并整改已完成

| 批次 | Commit | 结果 |
|---|---|---|
| A1 | `5ef3f80b` | SDL async native dialog 完整拥有 filter/callback 生命周期 |
| A2 | `ad5edc0d` | Create staging、verify、atomic commit、显式 cleanup error |
| B1 | `36f202f7` | native path / UTF-8 codec 贯通 Manager → bootstrap |
| B2 | `c42c5bef` | 移除 surface 260 字节路径限制，覆盖长 Unicode path |
| B3 | `c6cbc850` | MouseButton position validity 保持旧 producer 兼容 |
| B4 | `10058a53` | handoff 携带 ProjectId/path/origin 和 recovery context |
| C1 | `1220d9c2` | 恢复 `HTMAXBUTTON`、Snap Layout 与单一点击 owner |
| C2 | `56cf1061` | visual target 改为 semantic target，DPI 交互不再依赖手写坐标 |
| C3 管线 | `f0ddc2a8` | 65-case corpus manifest/checker/candidate/fail-closed runner 已实现 |
| C3 UI 收口 | `fe3b8dd7` | 150% Save/Delete modal 溢字修复，100% 既有 geometry 被锁定 |
| C3 批准语料 | source `96114103` | 65-case matrix-v4 corpus 已在固定 reference environment 人工批准 |
| D1 | `ef1e461d` | 可取消 Scan job/state machine，主线程原子发布结果 |
| D2 | `e26131a0` | 项目名 validator SSOT、跨平台 display path |
| D3 | 见本交接所在分支历史 | capability fail-closed、transition dependency preflight |

不在本任务内：PM4-R07 DGUI generation 与 PM4-R18 Workbench lifecycle 已移交 Editor UI 重做阶段；
不得为了让本分支变绿而修改 dock、Workbench 或 Editor Framework。

## 3. 本次高 DPI 修复合同

真实路径：

```text
Windows DPI change
  -> ProjectManagerRenderPath / EditorProductUiHost rebuild fonts
  -> ProjectManagerSurfaceRoute borrows generation-bound bindings
  -> DrawProjectManagerSurface
  -> measured modal body/button width
  -> fixed approved minimum at 100%, expansion only when content requires it
```

已锁定的不变量：

- Save Template 的 Save/Cancel 和 confirmation 的 danger/Cancel 按实际字体宽度扩展。
- 100% Inter 19 下仍保持原 132px action button 与 480px confirmation modal。
- confirmation question、正文、footer button group 都参与 modal preferred width。
- 所有 text-only button 最终以自身 rect 裁剪，任何极端字体也不得影响相邻点击区域。
- 用户已于 2026-07-17 在真实应用中人工通过本次 Save/Delete modal 修复。

验证证据：

- C++ Project Manager route/mock/surface/layout：`111/111` 通过。
- 最终 modal 回归：`3/3` 通过。
- visual matrix + baseline Python tests：`35/35` 通过。
- include boundary：通过。
- 65-case corpus 已从同一 committed source 重拍：100% 33 case、150% 32 case；对应 client 与
  full-window evidence 均已人工检查。150% 使用 3620x2036 显示模式，保证 2040x1470 restored client
  完整位于屏内；2560x1440 下受任务栏/屏外像素污染的诊断 set 已拒绝且未提升。
- 批准 corpus 锁定 Windows build 26200、Vulkan、`NVIDIA GeForce RTX 5060 Ti`、matrix 和 UI asset
  SHA256。C4 已在真实 100%/150% 环境从头完成 window-owned capture + exact compare；2026-07-18
  用户又在相同 DPI 环境完成 restored/maximized window/interaction 人工验收并明确批准。

## 4. 当前 C3 状态：65-case 语料已批准

`f0ddc2a8` 已实现：

- `tools/ui_visual/project_manager_visual_baselines.py`：准备 candidate、校验完整 corpus、锁定 hash/provenance。
- `tools/tests/test_project_manager_visual_baselines.py`：缺项、孤儿、越界、hash 漂移、candidate 冒充
  approved 等 fail-closed 测试。
- matrix v4：33 个 100% case + 32 个 150% case，共 65 case。
- 普通 compare 在读取 PNG 前必须先通过 approved manifest；`-CaptureOnly` 只能生成证据。

历史 `build/ui-visual-baseline-candidate-c3-v3/` candidate 未提升：

- manifest source revision 是 `56cf1061`；
- candidate 在 `fe3b8dd7` 高 DPI modal 修复之前生成；
- `approval.status` 仍是 `candidate`；
- `build/ui-visual-captures-c3-modal-fix/` 只用于本次 150% 诊断，不能与旧 100% 截图拼接后冒充
  同一 committed source 的最终 corpus。

最终 corpus 位于 `docs/reference/editor-ui/project-manager-preview/matrix-v4/`，包含 65 个 client PNG
和 approved `baseline_manifest.json`。source revision 为 `96114103`，批准时间、reference environment、
matrix/theme/font/icon/PNG SHA256 均由 manifest 锁定；普通 exact runner 现在必须先通过 corpus checker。

## 5. C3 完成记录与复现命令

### 5.1 构建与工具门禁

```powershell
.\tools\run_with_watchdog.ps1 -- `
  .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target duct_editor

python -m pytest `
  tools/tests/test_project_manager_visual_matrix.py `
  tools/tests/test_project_manager_visual_baselines.py -q
```

### 5.2 从同一 committed source 重拍

使用同一个新的 capture root，例如 `build/ui-visual-captures-c3-final`。必须在真实对应 DPI 的显示器
上分别执行；脚本拒绝请求 DPI 与窗口实际 DPI 不一致。

```powershell
.\tools\ui_visual\run_project_manager_visual_matrix.ps1 `
  -DpiPercent 100 -Capture -CaptureOnly `
  -CaptureRoot build/ui-visual-captures-c3-final

.\tools\ui_visual\run_project_manager_visual_matrix.ps1 `
  -DpiPercent 150 -Capture -CaptureOnly `
  -CaptureRoot build/ui-visual-captures-c3-final
```

完成后必须恰好有 65 个 `*-client.png`：100% 为 33，150% 为 32。不得复用或混入旧 candidate。

### 5.3 准备新 candidate

```powershell
$revision = git rev-parse HEAD
python tools\ui_visual\project_manager_visual_baselines.py prepare-candidate `
  --repo-root . `
  --matrix tools\ui_visual\project_manager_visual_matrix.json `
  --capture-root build\ui-visual-captures-c3-final `
  --output-root build\ui-visual-baseline-candidate-c3-final `
  --source-revision $revision `
  --os-name Windows `
  --os-build <实际 Windows build> `
  --renderer-backend Vulkan `
  --renderer-adapter <实际 adapter 名称>
```

### 5.4 人工批准与提升

先逐个审查 65 个 client PNG 及对应 full-window evidence。重点复查：

- 100%/150% 的 Save Template、Remove/Delete confirmation；
- restored/maximized chrome hover/pressed 和 Snap；
- Settings dropdown、Projects scrollbar、empty/index-error；
- 所有文字、点击区域、modal footer 不越界。

没有用户明确批准前，停止在 candidate；不得写 `approval.status = approved`，不得把 PNG 复制进
`docs/reference/**/matrix-v4/`。批准后才提升 65 个 client PNG + manifest，并运行 corpus checker。

## 6. C4 完成记录

1. 在真实 100% 和 150% 环境分别运行非 `CaptureOnly` exact matrix，要求 65 case 零容差 RGBA 通过。
2. restored/maximized 人工验证 Minimize、Maximize/Restore、Close、Snap、拖动、resize cursor。
3. 人工验证 Search、Sort、Settings dropdown、scrollbar、modal close/cancel/action。
4. 记录 reference machine 的 Windows build、GPU adapter、字体/theme/icon hash。
5. D1–D3 已提前完成，不得重做；C4 通过后才允许进入 E1 的行为保持型重构。

## 7. 尚未闭合的批次与 finding

| 项目 | 状态 | 闭合目标 |
|---|---|---|
| C3 批准语料 | 已完成 | source `96114103` 的 65-case corpus 已批准并由 manifest 锁定 |
| C4 | 已完成 | window-owned 65-case exact 与真实 100%/150% window/interaction 人工门禁均通过 |
| PM4-R15 | 已完成 | 历史 v1 fixture、SHA-256/LF、只读字节门禁与正式 Controller 路径均已覆盖 |
| E1 / PM4-R13 | 已完成 | session/surface/controls 已按 feature 拆分，正式入口、行为和 geometry 保持不变 |
| E2 / PM4-R17 | 已完成 | dead unavailable state 与无 owner dialog builder 已删除，Controller domain seam 保留 |
| E3 | 进行中 | 全量 MSVC/clang-cl/WSL/boundary/truth-doc closure record，并关闭红门禁 |
| E4 / PM4-R16 | 未开始 | 归档 PM4 spec/handoff/整改 spec，重接引用并做 branch-range diff check |

推荐的剩余执行顺序：`E3 -> E4`。C4 与 PM4-R15 已作为 E1/E3 的前置证据闭合。
PM4-R07 DGUI generation 与 PM4-R18 Workbench lifecycle 继续
留在 Editor UI 重做阶段，不属于上述剩余批次，也不得借 E1/E2 顺手修改。

PM4-R15 自动化证据：ProjectIndex fixture source `186e6cac`，`.ductproj` fixture source `9df3ccd6`；
fixture 锁定 LF 与 SHA-256，覆盖正常 v1、Missing/Corrupt、UTF-8 路径、字段乱序和 fail-closed 错误。
`duct_test_project_config`、`duct_test_editor_project`、`duct_test_project_manager` 三个 target 构建成功，
相关 CTest `81/81` 通过；正式 Controller 读取不改字节，显式 Open 后仍写 ProjectIndex v1。

E1 自动化证据：Product Session、surface 和 controls 已按 feature 拆为私有 TU，唯一 public renderer 与
正式 `route -> finalized queue -> session -> domain/platform owner` 路径不变。MSVC 聚焦 `140/140`、
clang-cl surface/layout 目标、Python 门禁 `68/68`、include boundary 与 diff check 通过；100% restored
exact 通过，150% window/interaction 由用户人工复验通过。100% maximized-none 批准图带有旧 row hover，
而当前 capture harness 会主动将 pointer 停到 client 外；本次未改 baseline，该 oracle 污染留给 E3 闭合。

E2 自动化证据：`lastUnavailableIntent_`、`BuildOpenProjectDialogDesc()` 和
`BuildCreateProjectParentDialogDesc()` 已从产品/测试代码移除；unsupported action 仍返回无副作用
`monostate` 和可见 feedback，Import 继续锁定 `.ductproj` filter 与 project-file parent initial directory。
MSVC 聚焦 `84/84` 通过，E2 改动的生产/测试 object 经 clang-cl 编译通过；完整 clang-cl target 仍只被
本 handoff 已登记的 Win32 chrome 4 个 missing-field initializer 阻断。include boundary 与 diff check
通过，UI checker 仍只有第 8 节的 2 条既有 test-only 违规。Controller 的
`RefreshProjectStatus/ToggleFavorite/MarkMissing` 及对应稳定 ProjectId 测试原样保留。

D3 自动化证据：MSVC 聚焦 `133/133`、全量 non-benchmark `2515/2515` 个启用测试通过（57 个
GPU/集成测试按 preset disabled），MSVC Ninja 全量 build 与 Python 工具测试 `151/151` 通过；include
boundary、error policy、diff check 通过。UI boundary checker 仅保留第 8 节登记的 2 条既有测试违规。
clang-cl 仍被 D1 已提交 Win32 chrome 文件的 4 个 missing-field initializer `-Werror` 阻断，WSL 因缺少
`cmake`、`ninja`、`g++` 在编译前阻断；两者都不能记为 D3 回归，也不能记为已通过。

E3 当前证据（2026-07-18）：`4c3a46e4` 已把 Win32 chrome native structs 改为 portable explicit
initialization，`6327dd1a` 已把 surface test 的 native ImGui inspection 收进 DGUI test-only seam，
`b37ab519` 已补全 Project Manager/bootstrap 的 portability-sensitive aggregate initialization。
MSVC 与 clang-cl Ninja 全量 build 均通过；Python tools/build-test suite `159/159`、include boundary、
UI architecture boundary 和 branch-range diff check 均通过。MSVC 全量 non-benchmark 在 2577 个注册
测试中只出现 `DguiDockLayoutService.HandleCannotCrossNativeContextGeneration` 一次失败，单独复跑通过；
该 generation finding 已移交 Editor 重做，但 full-suite stop gate 仍未满足。clang-cl 全量执行 2595 个
测试并包含 benchmark 与真实 D3D12/Vulkan 集成，唯一失败是与 PM4 路径无关的
`SceneRendererIntegration.RendersScenePreviewFrames`，单独复跑仍稳定失败，错误为
`RenderFrameLifecycle: no in-flight frame for retired serial 1`；不得把它写成 E3 通过，也不得在 PM4
提交里顺手修 rendering lifecycle。

WSL2 Ubuntu 24.04 可启动且有 `/usr/bin/python3`，但缺少 `cmake`、`ninja`、`g++`、`clang++`、
`glslangValidator` 和 `spirv-val`，因此 Linux 双编译器门禁停在 host prerequisites，尚无 Linux
源码结论。视觉 reference lane 从 committed source 拍摄 100% 时，window/client capture 全部为纯黑；
该 33-case 输出已判无效，不得准备或提升 candidate。`553aa200` 已让 capture harness 对全黑 client
fail-closed，工具测试 `22/22` 通过；仍需先恢复可信 window-owned capture surface，再从同一 committed
source 重拍 100%/150% 全部 65 case。

分支继续保持 **Request Changes / 不建议合并**，直到 E3/E4 和 Definition of Done
全部闭合。

## 8. 已知红门禁与 stop gate

`python tools/check_ui_architecture_boundaries.py` 既有 2 条 test-only native ImGui 违规已由
`6327dd1a` 闭合：native draw-list inspection 现在由 DGUI test seam 拥有，surface test 不再直接调用
`ImGui::FindWindowByName` 或使用 `ImVec4`。checker 未增加豁免，production target 未引入 native type；
当前 UI architecture boundary 为零违规。

其他 stop gate：

- 100% maximized-none 的批准 baseline 残留 hover；E3 必须从可信 window-owned capture surface、同一
  committed source 重拍完整 65-case corpus。当前全黑捕获已被 fail-closed 且作废，不得提升 candidate。
- exact RGBA 因环境不确定而漂移时，固定 reference lane 或拆 oracle，不调大 tolerance。
- 新 candidate 不是同一 clean committed source 时，删除并重拍，不拼接旧图。
- full suite 需要 retry/排除新增用例才绿时，停止，不进入归档。
- 任何批准 geometry/interaction 漂移都先回退并缩小修复，不顺手重做 UI。

## 9. 新会话可直接粘贴的指令

```text
打开并完整阅读：
1. AGENTS.md
2. docs/plans/batch-pm4-project-manager-workflow-closure-handoff.md
3. docs/plans/batch-pm4-project-manager-merge-readiness-remediation-spec.md
4. docs/reference/editor-ui/project-manager-preview-baseline.md

当前分支是 codex/project-manager-chrome-visual-pass。PM4 workflow Unit 0-4、A1/A2、B1-B4、C1-C4、
D1-D3、E1/E2 和 PM4-R15 已完成；批准 corpus source 是 96114103，Windows build 26200，Vulkan，NVIDIA GeForce RTX
5060 Ti。C4 window-owned 65-case exact 与真实 100%/150% window/interaction 人工门禁均已通过；
PM4-R15 历史 v1 兼容门禁也已通过；尚未闭合的是 E3/E4。
继续完成 E3：保留本 handoff 第 7/8 节的真实失败证据，先恢复可信 window-owned visual capture，
再从同一 committed source 重拍并人工批准 100%/150% 的完整 65-case corpus；补齐 WSL prerequisites
后运行双编译器门禁，并处理 full-suite stop gate。不要重做 E1/E2、C3/C4、PM4-R15、Unit 3 或 D1-D3，
也不要借验证修改 dock、Workbench 或 Editor Framework；rendering lifecycle 稳定失败需独立任务授权。
```
