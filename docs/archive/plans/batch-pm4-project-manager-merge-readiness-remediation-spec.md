# Batch PM4 — Project Manager 合并前工业化整改规范

状态：已完成并归档（A1/A2、B1–B4、C1–C4、D1–D3、E1–E4 和 PM4-R15 已闭合；
PM4-R16/R17 已收口；PM4-R07/R18 与三项命名的非 PM4 全量门禁 finding 已转交。
本归档只宣称 PM4 范围化闭合，不宣称所有 full suite 全绿）

- 审查日期：2026-07-16
- 审查分支：`codex/project-manager-chrome-visual-pass`
- 审查基线：`8ca86011 fix(editor): refine project manager chrome visuals`
- 审查 HEAD：`d9e70326 fix(editor): harden project manager dpi interactions`
审查范围：`8ca86011..d9e70326`，80 个文件，约 `+5437/-897`

## 0. 结论

PM4 的主方向应当保留：正式入口和 preview 共用唯一 renderer，真实副作用在 finalized DGUI
frame 之后执行，ProjectId 作为 recent identity，Manager 完整析构后再启动 Workspace，并在 handoff
后重新校验 project manifest。这些不是需要推倒重来的部分。

在 2026-07-16 审查时，当时分支仍不满足工业化合并标准。按当时范围复核，整改保留 6 个 P1 合并阻断项、
9 个 P2 收口项和 1 个 P3 清理项；另有 1 个 P1（R07）和 1 个 P3（R18）只属于现有 Editor UI/
Workbench，移交 Editor 重做阶段，不再阻断 Project Manager 与 Workspace 交接接口收口。风险不只是
UI 观感，而是：

- 异步 native dialog filter 存在悬空指针风险；
- Create 的磁盘写入不是可靠事务，失败可能留下不可重试半成品；
- Project Manager 为解决点击/视觉问题降级了 Windows `HTMAXBUTTON`，破坏 Snap Layout 语义；
- 150% DPI 交互矩阵可能点击错误控件，当前视觉证据不能证明交互正确；
- Windows Unicode/长路径仍穿过窄字符串和固定 260 字节缓冲区；
- 任意目录递归扫描在 UI tick 同步执行，可冻结产品窗口。

本规范记录问题、目标合同、修复顺序和验收证据。2026-07-18 最终裁定和转交记录
见第 10–13 节；归档后不得把本文件当作活跃执行计划。

## 1. 审查边界与判定规则

### 1.1 审查对象

- PM4 spec、handoff、架构文档和 README 的事实一致性；
- 无参数 Project Manager → Open/Create → Manager teardown → Workspace 的真实入口；
- ProjectIndex v1、`.ductproj` v1、ProjectId、路径编码和平台事件的兼容合同；
- native dialog、Windows custom chrome、DPI/输入、视觉矩阵；
- controller/session/surface 的职责边界、重复实现、废旧状态和测试门禁；
- 本分支改动直接引入的问题，以及被本分支正式产品路径暴露的既有基础缺陷。

### 1.2 非目标

- 不实现 Duplicate、Rename、Save as Template、Custom Template 或热切换；
- 不引入第二套 Project Manager renderer；
- 不借整改重做全部 editor UI 或全仓路径系统；
- 不修改或验收现有 Workspace/Editor UI、Workbench、dock/layout、panel、viewport、
  `editor_framework` 或 `EditorShell`。本规范中的 Workspace 只指 Manager teardown 后的 owned launch
  request、ProjectId/path 交接、manifest revalidation 和 Application lifetime 接口；验收必须停在该
  接口边界，不得要求进入或操作现有 Workspace UI；
- 仅在现有 Editor UI/Workbench 内成立的问题直接移交 Editor 重做阶段，不得为了当前 PM4 整改向
  Editor UI 传播 API 或补临时适配；
- 不修改 ProjectIndex v1 和 `.ductproj` v1 的持久化语义；
- 不用 detached thread、全局 singleton、静态 flag、重试判绿或 silent fallback 绕过问题。

### 1.3 严重级别

| 级别 | 含义 | 合并要求 |
|---|---|---|
| P0 | 已知会造成广泛数据损坏、安全问题或发布不可用 | 立即停止，必须修复 |
| P1 | 真实产品路径的生命周期、数据、平台、兼容或门禁阻断 | 本分支合并前必须修复 |
| P2 | 长期维护、恢复语义、可测试性或文档治理缺口 | PM4 最终收口前必须修复 |
| P3 | 不改变当前行为的清理和可读性改进 | 可独立提交，但不得继续积累 |

当前没有单独判定为 P0 的发布事故；异步悬空指针和 Create 数据完整性问题按本分支的合并流程
列为最高优先级 P1 blocker。

## 2. 真实产品路径与应保持的不变量

```text
main.cpp
  -> RunEditorBootstrap()
      -> ResolveEditorBootstrap()
          -> ProjectManager mode
              -> RunProjectManager()
                  -> ProjectManagerRenderPath
                      -> ProjectManagerSurfaceRoute
                          -> DrawProjectManagerSurface()
                          -> stage typed intents
                      -> FinalizeFrame()
                      -> consume finalized intents
                      -> ProjectManagerProductSession
                          -> ProjectManagerController / native dialog / filesystem
                      -> one-shot launch request
                  -> Application complete teardown
              -> owned ProjectManagerRunResult
          -> revalidate selected project
          -> Workspace Application
```

必须保持：

1. 正式入口和 preview 只有一个 `DrawProjectManagerSurface()`。
2. surface 只画 borrowed view、维护 transient state、返回 typed intent，不执行真实 IO。
3. 真实 IO、dialog、index mutation、quit 只发生在 frame finalize 成功后。
4. ProjectId 是 recent entry 的稳定身份；路径不是身份，也不能用路径 hash 替代。
5. Manager 和 Workspace 是同进程顺序 Application lifetime，绝不重叠。
6. handoff outcome 必须拥有数据；Workspace 启动前重新加载并验证 manifest。
7. corrupt index 只能由显式 Reset 覆盖，其他操作不得隐式修复或清空。
8. 不支持的能力必须 disabled 或给出显式反馈，不能显示成功。
9. ProjectIndex v1 和 `.ductproj` v1 必须继续可读、可写、可回滚诊断，不能静默升级。
10. Windows 100%/150%、restored/maximized 下，窗口按钮必须单击生效并保持系统 Snap 语义。

## 3. Findings 总表

| ID | 级别 | Clean Code 级别 | 类别 | 判定 |
|---|---|---|---|---|
| PM4-R01 | P1 | 高 | 生命周期 | async dialog filter 指针不拥有字符串，可能 UAF |
| PM4-R02 | P1 | 高 | 数据完整性 | Create 不是完整事务，失败可留半成品 |
| PM4-R03 | P1 | 高 | 平台合同 | `HTMAXBUTTON` 被改成 client，Snap Layout 回退 |
| PM4-R04 | P1 | 高 | 测试可信度 | 视觉矩阵没有可执行的批准 baseline 来源 |
| PM4-R05 | P1 | 高 | DPI/交互 | 150% 坐标把 logical offset 当 physical offset |
| PM4-R06 | P1 | 高 | 兼容性 | Unicode/长路径经过窄字符串和 260 字节缓冲 |
| PM4-R07 | 移交 | 高 | Editor UI 身份/测试 | DGUI dock generation ABA；归入 Editor 重做阶段 |
| PM4-R08 | P2 | 高 | 响应性 | Scan Folder 在 UI tick 无界递归扫描 |
| PM4-R09 | P2 | 中 | 兼容性 | MouseButton 新坐标字段破坏旧事件生产者语义 |
| PM4-R10 | P2 | 中 | 恢复语义 | handoff 丢失 ProjectId，重验证失败无法更新 recent 状态 |
| PM4-R11 | P2 | 中 | SSOT/跨平台 | UI 重复项目名规则并硬编码 Windows 分隔符 |
| PM4-R12 | P2 | 中 | 扩展性 | capability 默认 true，未来字段会 fail-open |
| PM4-R13 | P2 | 高 | SRP/结构 | session 与 surface 已形成高风险修改热点 |
| PM4-R14 | P2 | 中 | 状态事务 | launch sink 先改变，再校验 application control |
| PM4-R15 | P2 | 中 | 兼容测试 | 已完成：pre-PM4 v1 golden fixture、只读字节门禁与正式入口回归 |
| PM4-R16 | P2 | 中 | 文档治理 | 活跃 spec/handoff 陈旧且 branch-range diff check 失败 |
| PM4-R17 | P3 | 低 | YAGNI/废旧状态 | `lastUnavailableIntent_` 只写不读，存在未接生产 helper |
| PM4-R18 | 移交 | 低 | Editor Workbench | 相邻 Workbench lifecycle 问题归入 Editor 重做阶段 |

## 4. P1 合并阻断项

### PM4-R01 — Native dialog filter 生命周期不满足 SDL 异步合同

- **原则**：生命周期所有权、显式失败、结构清晰度。
- **位置**：
  - `engine/platform/native_dialog.cpp:23-35`
  - `engine/platform/native_dialog.cpp:167-173`
  - `editor-app/app/manager/project_manager/product/project_manager_product_session.cpp:237-255`
  - SDL3 `SDL_dialog.h:284-288`
- **问题**：`NativeDialogOperation::State` 只拥有 `SDL_DialogFileFilter` 数组；数组中的 `name` 和
  `pattern` 指针却指向调用方 `NativeDialogFilter` 的 `std::string::c_str()`。PM4 用临时 descriptor
  调用 `BeginOpenFileDialog()`，函数返回后 descriptor 和字符串即销毁。SDL 明确要求 filter array
  及其内容至少存活到 callback。
- **影响**：异步回调前存在悬空指针，表现可以是筛选器乱码、错误筛选、访问违规或偶发闪退。
- **来源**：平台层既有缺陷，被 PM4 的真实异步入口直接暴露；不能因平台 API 早于 PM4 而降级。
- **工业化修复**：
  1. operation state 自己拥有 `std::vector<NativeDialogFilter>` 或两组稳定的字符串存储；
  2. 完成所有 reserve/复制后，再构造指向 state-owned 字符串的 SDL filter array；
  3. properties、filter storage、callback state 统一由 operation state 管理到 callback 完成；
  4. 明确 quit/shutdown 时 pending dialog 的取消或 drain 合同，禁止 callback 访问已销毁 SDL/window；
  5. 测试必须在 descriptor 离开作用域后再触发 fake callback，验证名称、pattern 和结果仍有效。
- **兼容要求**：保留现有 `Begin*Dialog(desc)` API；修复只加强内部所有权，不改变调用方行为。
- **执行状态（2026-07-16）**：代码与自动化验证已完成。operation state 现在持有 filters/strings 和
  稳定 backend pointer views；Project Manager 在 pending dialog 期间延迟 close、消费普通输入，并在
  callback 完成后只请求一次 quit。descriptor-death、close-defer 和 input-guard 回归测试已加入；真实
  Windows owner/modal 人工门禁已通过：主窗口 close 在 folder dialog pending 时保持进程存活，取消
  dialog 后自动干净退出；独立 Import dialog 正确显示 `Duct Project (*.ductproj)`，普通取消后 Manager
  继续运行。门禁使用隔离 `APPDATA`，未触碰用户真实 recent-project index。

### PM4-R02 — Create 的 commit point 不明确，错误清理被静默丢弃

- **原则**：事务边界、错误处理、文档与实现一致。
- **位置**：
  - `engine/tools/editor_project/project_template.cpp:103-108`
  - `engine/tools/editor_project/project_template.cpp:140-187`
  - `engine/tools/editor_project/project_template.cpp:214-277`
  - `engine/tools/editor_project/project_template.h:24-43`
- **问题**：
  - `RemoveDirBestEffort()` 丢弃 `remove_all` 错误，与头文件“cleanup failure 写入 diagnostic”冲突；
  - 预存在的空目录会被直接写入，但失败时因 `createdProjectDir == false` 不回滚；
  - manifest 写入后才 canonicalize，可能出现“磁盘上已有有效项目，但 API 返回失败”；
  - 再次 Create 会因半成品目录非空而不可重试。
- **影响**：用户可见失败与磁盘事实不一致，存在半成品、不可重试和误清理风险。
- **来源**：模板服务既有基础缺陷；PM4 首次把 Create 接到正式产品路径后成为合并阻断。
- **工业化修复**：
  1. 对最终路径、父目录、名称、所有输出路径先做完整预校验；
  2. 目标不存在时，在同一父目录的唯一 sibling staging 目录生成全部内容；
  3. 在 staging 中完成 scene/config/manifest 写入和完整 `LoadProject()` 验证；
  4. 最后以同文件系统 rename 作为唯一 commit point；
  5. 只清理由本次操作创建的 staging，清理失败作为 related error 返回；
  6. 对“预存在空目录”保留兼容策略：当前 overload 先维持可识别的 legacy policy，并用明确
     option/diagnostic 过渡；长期推荐 `RequireMissingTarget`，不得静默删除调用方目录或 ACL；
  7. 加入 directory/scene/config/manifest/verify/rename/cleanup 故障注入测试。
- **兼容要求**：`.ductproj` v1 内容不变；已创建项目不重写；API 行为变化必须通过显式 policy 和
  一个弃用周期完成。
- **执行状态（2026-07-16）**：代码与自动化验证已完成，正式 Project Manager Create 显式使用
  `RequireMissingTarget`。缺失目标在同父目录 owned staging 内生成并经 `LoadProject(path)` 验证，
  Windows/Linux atomic no-replace directory rename 是唯一 commit point；失败只清理 owned staging，
  cleanup failure 进入 related error。预存在空目录由带 warning 的 legacy policy 兼容，回滚不删除调用方
  根目录或陌生内容。directory/scene/config/manifest/verify/rename/cleanup、提交竞态、可重试和产品错误反馈
  回归已加入；MSVC 完整 non-benchmark suite 2449/2449 通过，clang-cl 的 R02 core/template 48/48 通过。
  真实 Project Manager 人工门禁已通过：正常 Create 产生有效 handoff，且 bootstrap revalidation
  接受该项目；预存在空目录被拒绝且保持为空，不产生 launch request；错误摘要完整显示，详情保留
  用户相关错误码/路径而不暴露 `.cpp`、行号、函数签名或 internal context；失败后使用新的缺失目标
  重试可再次产生有效 handoff。

### PM4-R03 — Project Manager 破坏 Windows 原生 maximize/Snap 语义

- **原则**：平台合同、单一所有者、行为回归。
- **位置**：
  - `editor-app/app/manager/project_manager_surface_route.cpp:20-27`
  - `editor-app/app/manager/project_manager_surface_route.cpp:247-257`
  - `engine/ui/editor_framework/editor_chrome_controller.cpp:407-414`
  - `engine/platform/win32/window_chrome_win32.cpp:108-137`
  - `engine/platform/win32/window_chrome_sdl3_win32.cpp:508-519`
  - `tests/unit/editor_app/test_editor_chrome_controller.cpp:86-102`
- **问题**：通用 chrome controller 有意把 maximize 区域标为 `MaximizeButton`，Win32 映射为
  `HTMAXBUTTON` 以保留 Snap Layout；PM4 route 又把它重写成 `Client`，测试还把降级后的状态固定成
  正确合同。
- **影响**：最大化按钮可能能单击，但 Windows Snap flyout、系统 hover/非客户区行为和辅助功能语义
  回退。局部视觉修复改变了公开平台行为。
- **工业化修复**：
  1. 删除 PM4 的 semantic rewrite，保持 `HTMAXBUTTON`；
  2. 将“绘制外观”和“命中语义”分离：DGUI 仍绘制按钮，platform owner 负责 native hit test；
  3. 若 native hover overlay 与自绘冲突，在 Win32 chrome adapter 内建立明确的 hover/paint contract，
     不能把 maximize 降成普通 client click；
  4. 增加 Win32 integration/manual gate：hover、单击、maximize/restore、Snap flyout、拖拽、双击标题栏；
  5. 删除 `KeepsMaximizeHitTestClientOwned`，改为断言 Project Manager 也保留 `MaximizeButton`。
- **兼容要求**：恢复 PM4 前已存在的 Windows Snap 行为，不改变 Linux 的 client-drawn 路径。
- **Editor 边界**：该项只允许删除 Project Manager route 的错误 rewrite，或在 platform chrome adapter
  修正 Manager 所需合同；不得修改 `editor_framework`/Editor UI 行为。若无法在 Manager/platform
  边界闭合，整项移交 Editor 重做阶段，不得向现有 Workspace UI 传播改动。

### PM4-R04 — 视觉矩阵存在 runner，但没有可消费的批准 baseline 来源

- **原则**：测试可执行性、证据闭环、项目规范。
- **位置**：
  - `tools/ui_visual/project_manager_visual_matrix.json:1-75`
  - `tools/ui_visual/run_project_manager_visual_matrix.ps1:57-88`
  - `docs/reference/editor-ui/project-manager-preview-baseline.md:61-85`
  - `tools/tests/test_project_manager_visual_matrix.py`
- **问题**：manifest 定义 34 cases/DPI、两个 DPI 共 68 cases；runner 在每个 case 缺 baseline 时失败。
  当前 Git 只跟踪一个被文档明确标记为旧历史证据的 PNG。Python 测试只验证 manifest/脚本形状，
  不证明 clean clone 能取得 68 个批准 baseline。
- **影响**：`CaptureOnly` 只能生成评审证据，不能证明 exact-RGBA 回归通过；PM4 DoD 的 protected
  visual regression 尚未闭合。
- **工业化修复**：
  1. 选择一个权威 baseline 来源：仓库内版本化资产，或不可变 artifact registry；
  2. 不强制把 68 张 PNG 全部塞入 Git，但 clean clone 必须能按 hash 拉取、校验和消费；
  3. baseline manifest 记录 SHA256、OS build、字体/图标 hash、主题版本、DPI、窗口状态和渲染环境；
  4. baseline 更新必须走独立人工批准流程，runner 不提供自动覆盖开关；
  5. 增加 completeness checker：每个 case 有且只有一个 baseline，无孤儿文件；
  6. CI/release lane 执行真正 compare；普通 PR 可生成全矩阵 artifact 并执行代表性确定性 oracle。
- **兼容要求**：旧 `baseline-projects-restored.png` 保留为历史证据，但不得冒充 v3/v4 matrix baseline。

### PM4-R05 — 150% DPI 交互坐标不命中 case 声称的控件

- **原则**：测试真实性、魔法数字、DPI 合同。
- **位置**：
  - `tools/ui_visual/project_manager_visual_matrix.json:22-70`
  - `tools/ui_visual/capture_project_manager_visual_preview.ps1:307-359`
  - `tools/ui_visual/capture_project_manager_visual_preview.ps1:406-463`
  - `tools/tests/test_project_manager_visual_matrix.py:171-195`
- **问题**：restored client size 按 DPI 转为 physical pixels；`-23/-69/-115` 等 manifest offset 却原样
  加到 physical client geometry。150% 时 `-69` physical 等于约 `-46` logical，可能落在相邻按钮边界。
  Python 测试反而禁止 scale conversion，把错误实现锁成脚本合同。
- **影响**：名为 maximize-hover/pressed 的截图可能实际命中 close、边界或其他 client 区域，无法作为
  用户“单击无反应”和 150% UI 的回归证据。
- **工业化修复**：
  1. visual manifest 升级为新版本，坐标单位必须显式声明为 logical；
  2. 注入 Win32 message 前按实际 window DPI 转为 physical；
  3. 更推荐使用语义 anchor，如 `chrome.maximize.center`、`modal.scrollbar.thumb`，由真实布局/hit rect
     解析坐标；
  4. harness 在发送输入前断言 logical point 命中预期 region；
  5. 100%/150%、restored/maximized 对每个窗口按钮分别验证 hover/down/up/click outcome。
- **兼容要求**：旧 manifest version 必须显式拒绝或经一次性迁移工具转换，不能静默套用新坐标语义。

### PM4-R06 — 路径合同不能覆盖 Windows Unicode 和现代长路径

- **原则**：向后兼容、跨平台、数据所有权。
- **位置**：
  - `engine/ui/editor_surfaces/project_manager_surface.h:50-57`
  - `editor-app/app/manager/project_manager_surface_route.cpp:56-73`
  - `editor-app/app/manager/project_manager/product/project_manager_product_content.cpp:82-98`
  - `editor-app/app/manager/project_manager_controller.cpp:121-225`
  - `editor-app/app/bootstrap/editor_bootstrap.cpp:145-169`
  - `engine/core/config/project_config.h:22`
  - `engine/platform/native_dialog.cpp:52-69`
- **问题**：正式路径反复执行 `filesystem::path -> .string() -> const char* -> filesystem::path`；SDL callback
  明确返回 UTF-8，Windows native `filesystem::path` 却以宽字符为真源。surface 又把路径存入固定
  `char[260]` 并按字节长度拒绝合法选择。
- **影响**：中文/非 ASCII 路径可能编码损坏，260+ 合法路径被 UI 拒绝，多字节 UTF-8 更早耗尽缓冲；
  ProjectIndex 中的路径和实际打开路径可能不一致。
- **工业化修复**：
  1. 内部 authoritative API 使用 `const filesystem::path&` 或 owned `filesystem::path`；
  2. `LoadProject(filesystem::path)` 成为主入口，保留 `LoadProject(const char*)` 兼容 adapter，并明确其
     输入为 UTF-8、标注弃用周期；
  3. platform/core 建立唯一 UTF-8 ↔ native path codec；SDL UTF-8 在边界显式转换；
  4. product/session 拥有完整 path，surface 只借用动态 UTF-8 edit/display text；显示裁剪不能截断存储；
  5. 移除 `MAX_PATH` 式业务限制，文件系统可用性由真实 IO/平台错误决定；
  6. Windows 中文、emoji、260+ 路径和 Linux round-trip 进入自动化测试。
- **兼容要求**：不改变 ProjectIndex v1/manifest v1 字段；旧窄字符 API 至少保留一个迁移周期，禁止
  自动重写用户文件。
- **B1 执行状态（2026-07-16）**：已完成 native path / UTF-8 codec 与 Manager → bootstrap →
  Application 交接接口迁移。`LoadProject(path)`/`LoadEngineConfig(path)` 为 authoritative entry，旧窄字符
  overload 保留为 UTF-8 adapter；manifest v1、ProjectIndex v1 和 SDL dialog 边界均显式使用 codec，
  Windows CLI 使用 `wmain`，Linux argv 按 UTF-8 解码。中文/emoji、invalid UTF-8、260+ codec、manifest/
  index round-trip、Manager Open/Import/Scan 和 owned handoff callback 回归已加入。B2 的 surface 动态
  路径状态与 260 字节 UI buffer 尚未执行，且本批没有进入或修改 Workspace/Editor UI。
- **B2 执行状态（2026-07-16）**：Project Manager 默认/新项目位置已迁移为动态 UTF-8
  `std::string` state，路径 field 通过 DGUI-owned resize callback 扩容，Browse native path 回填和
  Create/dialog UTF-8 输入均经 B1 codec 显式转换。已删除 260 字节 surface capacity 拒绝路径，并加入
  中文、emoji、300+ 字节、动态输入扩容、intent/route/session 无截断回归。Dear ImGui 依赖启用
  `wchar32`，保证 emoji 等非 BMP code point 在真实编辑/剪贴板链路中不被替换；缺失 emoji 字体字形
  只影响显示，不改变底层 UTF-8。Windows 人工门禁已确认长路径末尾和 emoji clipboard round-trip；
  未改变批准视觉 geometry，未进入或修改 Workspace/Editor UI。

#### B2 跨机器交接（2026-07-16）

- **远程分支**：`origin/codex/project-manager-chrome-visual-pass`。
- **到家电脑拉取**：

  ```powershell
  git fetch origin
  git switch codex/project-manager-chrome-visual-pass
  git pull --ff-only origin codex/project-manager-chrome-visual-pass
  git status --short
  ```

- **依赖恢复**：B2 为 Dear ImGui manifest 新增 `wchar32` feature；本仓库的本地快速 preset 关闭自动
  manifest install，首次构建前必须显式执行：

  ```powershell
  .\tools\bootstrap_vcpkg.ps1 -Triplet x64-windows
  .\tools\with_msvc_env.ps1 cmake --preset debug-msvc-vcpkg-ninja
  .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja
  ```

- **已关闭合同**：Manager path edit state 无 260 字节业务容量；Browse/Create/dialog 使用 B1 codec；
  中文、emoji、300+ 字节数据在 surface → intent → session/native path 链路保持完整。
- **源机器验证**：MSVC 全量非 benchmark `2467/2467`、clang-cl B2 focused `146/146`、Python
  工具测试 `133/133`；include boundary、error policy、ArchMap、generated ArchMap 和 diff check 通过。
  UI boundary checker 仍只报告 `test_project_manager_surface_controls.cpp` 中 B2 前已存在的两处 native
  ImGui 测试访问，本批未新增该类违规。
- **后续批次**：B3 已在同一分支完成；下一项按依赖顺序执行 B4（typed launch request 携带
  ProjectId/recovery context），继续排除 Workspace/Editor UI 交互实现。
- **不得顺手处理**：PM4-R07 的 DGUI dock generation/Editor UI 身份问题继续移交 Editor 重做阶段；
  其已知地址复用测试不稳定不属于 B3。

### PM4-R07 — [移交 Editor] DGUI generation 以可复用地址作为身份

- **原则**：稳定身份、无效状态不可表示、测试门禁。
- **位置**：
  - `engine/ui/dgui/dgui_dock_layout_service.cpp:195-200`
  - `engine/ui/dgui/dgui_dock_layout_service.cpp:231-249`
  - `engine/ui/dgui/dgui_dock_layout_service.cpp:277-289`
  - `tests/unit/dgui/test_dgui_dock_layout_service.cpp:232-272`
  - `docs/archive/plans/batch-pm4-project-manager-workflow-closure-handoff.md`
- **问题**：service 用 `ImGuiContext* + HostFrameSerial` 判断 native context generation。allocator 可复用同一
  context 地址，新 runtime 的 frame serial 也从相同值开始，旧 handle 因此可能被新 generation 接受。
- **证据**：完整 non-benchmark suite 单次运行通过；同一构建对该 CTest 执行
  `--repeat until-fail:50`，第 5 次复现 `stale.IsErr() == false`。这证明是身份 ABA，不是可忽略顺序噪声。
- **影响**：旧 native handle 能跨 context generation 使用；handoff 文档通过“组合排除、单独重跑”弱化
  了真实缺陷，门禁可能假绿。
- **工业化修复**：
  1. DGUI backend/runtime 创建进程内单调递增的 64-bit context generation/host instance id；
  2. dockspace record 和 handle 绑定该 generation，不以指针值作为身份；
  3. context destroy 后旧 generation 全部失效；wraparound 必须显式拒绝；
  4. 测试通过注入/可观测 generation 确定性覆盖地址复用，不依赖 allocator 运气；
  5. full suite 不允许排除、失败后重跑判绿或在 handoff 中豁免。
- **兼容要求**：DGUI handle 是 runtime-only，不需要持久化迁移；外部 public API 可保持不变。
- **范围处置（2026-07-16）**：该问题只作用于现有 Editor docking/layout 生命周期，不属于 Project
  Manager 自身或 Manager → Workspace 的 launch/revalidation 接口。A3 的未提交实现已全部撤回；R07
  移交 Editor 重做阶段，本规范不修改 DGUI dock、Editor Framework/Shell，也不以进入 Workspace 或
  Reset Layout 作为人工门禁。该既有测试不得被描述成 PM4 产品回归；Editor 重做阶段仍需独立解决，
  不能把单独重跑通过当作缺陷消失。

## 5. P2 工业化收口项

### PM4-R08 — Scan Folder 在主线程执行无界递归 IO

- **原则**：响应性、所有权、状态机。
- **位置**：
  - `editor-app/app/manager/project_manager_controller.cpp:121-218`
  - `editor-app/app/manager/project_manager/product/project_manager_product_session.cpp:337-364`
- **问题**：native folder dialog 是异步的，但选择完成后立刻在 UI tick 调用
  `recursive_directory_iterator`，逐个加载所有 `.ductproj`，没有取消、进度、预算或 generation。
- **影响**：扫描大目录、网络盘、权限异常树时窗口可长时间无响应；“异步 dialog”不能掩盖后续同步 IO。
- **修复**：建立 product-owned `Idle/Scanning/Completed/Failed/Cancelled` 状态机；使用已有 jobs/受控 worker
  执行可取消扫描，结果携带 generation，主线程只发布 immutable result 并原子提交 index draft。
  不需要引入通用任务框架，也不能 detached thread。
- **D1 执行状态（2026-07-17）**：正式 Project Manager route 已消费 Application-owned `JobSystem`；
  scan worker 只拥有 root/index snapshot 与 operation-owned cooperative cancel/result state，不持有
  session/controller/`EngineContext` borrow。product session 以 generation 丢弃旧结果，controller 再以
  live index revision 拒绝 stale draft，只有主线程 `SaveProjectIndexAtomic` 成功后才替换 live index。
  扫描期间原 Scan Folder control 在相同 stable id/geometry 上显示 Cancel Scan；新 scan 取消旧 job 并只保留
  最新请求，route close/shutdown 请求取消。MSVC+Ninja 全量构建通过，正确构建目录的非 benchmark 测试
  `2500/2500` 通过（57 项 GPU/window 测试按默认配置 Disabled），Project Manager 定向 `89/89`、
  JobSystem/route `49/49`、Python 工具 `151/151`、ArchMap `9/9`、include/icon/diff gate 通过。
  UI boundary checker 仍只报告本批未修改的 `test_project_manager_surface_controls.cpp:445/447` 两处既有
  native ImGui 测试访问；D1 未新增该类违规。

### PM4-R09 — MouseButton 新字段破坏旧 producer 的缺省语义

- **原则**：向后兼容、数据模型明确性。
- **位置**：
  - `engine/platform/event.h:102-106`
  - `engine/platform/input.cpp:58-72`
  - `engine/ui/imgui_backend/imgui_platform_input.cpp:338-343`
  - `docs/architecture/01-core/01-platform.md:682-686`
- **问题**：PM4 给 `MouseButtonData` 增加默认 `(0,0)` 坐标，Input 和 ImGui 无条件使用；旧测试、回放或
  自定义 backend 只赋 button 时会把鼠标瞬移到左上角。platform 文档也没有更新合同。
- **修复**：增加默认 false 的 `hasPosition` 或 typed optional position；旧 button-only producer 保持旧行为，
  SDL converter 显式标记 true，consumer 只在存在坐标时更新位置。增加两类兼容测试并同步架构文档。
- **B3 执行状态（2026-07-16）**：已完成。`MouseButtonData::hasPosition` 默认 false，SDL button down/up
  显式置 true；Input 与 ImGui consumer 仅在位置有效时更新坐标，`(0, 0)` 仍是合法显式坐标。事件 union
  默认存储初始化覆盖 legacy producer 仅赋 `button` 的路径，button-only press/release 均保持已有鼠标位置。
  platform 架构文档已同步合同。MSVC 与 clang-cl 定向测试各 `59/59`，MSVC 全量构建 `740/740`，
  include boundary、error policy、Python 工具测试 `133/133` 和 diff check 通过。全量非 benchmark 中 B3
  相关用例通过；另有两项未触及的 Project Manager path 测试在本机因 `Administrator`/`ADMINI~1`
  路径表示差异稳定失败，不能计为 B3 回归，也不能将整套测试描述为全绿。UI boundary checker 仍只报告
  B2 交接已记录的两处 native ImGui 测试访问，本批未新增该类违规。

### PM4-R10 — Handoff 丢失 ProjectId，恢复状态只能显示不能持久化

- **原则**：稳定身份、错误恢复、端到端闭环。
- **位置**：
  - `editor-app/app/manager/project_manager/product/project_manager_product_session.cpp:106-178`
  - `editor-app/app/bootstrap/editor_app.h:34-49`
  - `editor-app/app/bootstrap/editor_bootstrap.cpp:140-156`
  - `tests/unit/editor_app/test_editor_bootstrap.cpp:213-246`
- **问题**：Open 在 session 中按 ProjectId 解析 entry，但 launch sink/outcome 只携带 path。handoff 重验证
  失败后虽然返回 startup-error Manager，却无法按稳定身份把 recent entry 更新为 Missing/Corrupt。
- **修复**：引入 typed request `{ProjectId, canonicalProjectPath, origin}`；revalidation failure 将 recovery
  context 交给新 Manager session，由 controller 按 ProjectId 更新状态并保留 related index-save error。
  Create 的新 ProjectId 同样随 outcome 传递。保留 path-only overload 作为短期 source adapter。
- **B4 执行状态（2026-07-16）**：已完成。正式 Open/Create 只生成 owned typed request，bootstrap 在
  Manager Application 完整析构后重新加载 manifest，并同时校验 canonical path 对应内容与 request
  ProjectId；身份不一致不会进入 Workspace。revalidation failure 将原 ProjectId、origin 和 typed error
  交给新的 Manager session，在首次 content rebuild 前由 controller 将对应 recent entry 更新为
  Missing/Corrupt；index-save failure 作为原 handoff error 的 related error 保留。path-only overload 继续
  作为短期 source adapter，未回流到 formal owner。自动化覆盖 typed sink ownership/invalid identity、
  Open/Create origin、manifest 消失、同路径身份替换、首次内容状态回写及 related save failure；未进入或
  修改 Workspace UI。MSVC 全量 non-benchmark suite 的 2478/2478 个启用测试通过（57 个 GPU 测试按
  preset disabled），clang-cl B4 聚焦测试 58/58 通过，Python 工具测试 133/133 通过；include boundary、
  error policy、ArchMap/generated ArchMap 和 diff check 通过。UI boundary checker 仍只报告 B2 已登记的
  两处测试内 native ImGui 访问，本批未新增。WSL 双编译器门禁已尝试，但本机 WSL 在启动 g++ 前因
  `execvpe(bash) failed: No such file or directory` 终止，属于 host environment blocker，不能据此声明
  Linux 通过或代码失败。

### PM4-R11 — 项目名和路径预览在 surface 重复 domain 规则

- **原则**：SSOT、DRY、跨平台。
- **位置**：
  - `engine/ui/editor_surfaces/project_manager_surface.cpp:378-401`
  - `engine/ui/editor_surfaces/project_manager_surface.cpp:876-883`
  - `engine/ui/editor_surfaces/project_manager_surface.cpp:1009-1025`
  - `engine/tools/editor_project/project_template.cpp:58-85`
- **问题**：surface 只拒绝空值/非法字符，domain 还拒绝 `.`, `..`、设备名、首尾空格和尾点；UI 因此会
  错误启用 Create。surface 还用 `\` 拼预览，Linux 显示路径与实际 `filesystem::path / name` 不一致。
- **修复**：把纯函数 `ValidateProjectName()` 作为 editor-project 的权威 API；app/session 将 typed validation
  和 display path 投影给 surface。surface 不复制 filesystem 规则，不自行拼 OS 路径。表驱动测试同时
  验证 domain result、UI capability 和 Windows/Linux display projection。
- **D2 执行状态（2026-07-17）**：已完成。`ValidateProjectName()` 现为 editor-project 公开 UTF-8
  portable contract，创建事务仍重新校验，并通过 Core path codec 构造 native project root 和 manifest
  path。formal/preview 共用 route 为精确草稿快照投影 typed field state、native display path 和 Create
  capability；surface 只比较快照一致性并消费投影，不再复制项目名规则或手写 `\`。自动化覆盖 domain
  表、Unicode 创建、capability、stale snapshot、native separator 和 forged intent。MSVC 聚焦
  `124/124`、全量 non-benchmark `2509/2509` 个启用测试通过（57 个 GPU 测试按 preset disabled）；
  D2 touched objects 的 clang-cl `-Werror` 编译通过。clang-cl 全量仍被 D1 已提交 Win32 chrome 文件的
  4 个 missing-field initializer warning 阻断；WSL 在编译前因缺少 `cmake` / `ninja` / `g++` 阻断，
  因此未声明 Linux 运行验证通过。include boundary 和 error policy 通过；UI boundary checker 仍只报告
  已登记的两处测试内 native ImGui 访问，本批未新增。

### PM4-R12 — Capability 聚合默认 true，扩展会静默启用功能

- **原则**：安全缺省、扩展性、YAGNI。
- **位置**：
  - `engine/ui/editor_surfaces/project_manager_surface_model.h:81-95`
  - `editor-app/app/manager/project_manager/product/project_manager_product_content.cpp:201-216`
  - preview/mock catalog 的 `ProjectManagerContentView` aggregate 初始化点
- **问题**：正式 content 显式关闭 unsupported action，但 capability struct 每个字段默认 true。未来新增字段
  时，旧 aggregate initializer 会自动启用尚未接线的行为；preview 也依赖隐式全开。
- **修复**：默认全部 false；formal 和 preview fixture 必须逐项 opt-in。增加 capability completeness 测试，
  每个 visible action 都要明确声明 supported/unavailable。该改动是 fail-closed，不是功能删除。

### PM4-R13 — Session/surface 已成为长期维护热点

- **原则**：单一职责、结构清晰度、函数规模。
- **位置**：
  - `editor-app/app/manager/project_manager/product/project_manager_product_session.cpp:75-220`
  - `engine/ui/editor_surfaces/project_manager_surface.cpp`（2465 行）
  - `engine/ui/editor_surfaces/project_manager_surface_controls.cpp`（1808 行）
- **问题**：`HandleFinalizedIntent()` 同时做授权、domain dispatch、index error policy、反馈、launch；surface
  集中所有页面、modal、校验和布局 glue。后续修一个 150% modal 已容易影响其他页面。
- **行为保持型重构**：
  1. session 按 typed handler 拆成 Open/Create/Index/Dialog/Filesystem action 私有单元；
  2. surface 按 Projects/Templates/Settings/NewProject/Confirmation/Feedback 分 TU；
  3. 保持唯一 public renderer、现有 model/intent、geometry token 和 draw order；
  4. 重构前先建立可信 baseline/semantic interaction gate，每次拆分要求 byte/geometry 不漂移；
  5. 不提取无 invariant 的 generic widget wrapper。
- **E1 执行状态（2026-07-18）**：已完成。Product Session 已按 finalized action、native dialog 和
  asynchronous scan 拆为私有实现单元；surface 已按 Projects/Templates/Settings/NewProject/
  SaveTemplate/Confirmation/Feedback/Shell 拆分，controls 已按 Projects/Templates/Shell 拆分。唯一
  public `DrawProjectManagerSurface()`、typed intent/model、geometry token、draw/modal order 和正式
  `route -> finalized action queue -> ProductSession -> Controller/NativeDialog/Scan/WorkspaceTransition`
  入口保持不变。MSVC 聚焦测试 `140/140`、clang-cl surface/layout 目标、Python 门禁 `68/68`、include
  boundary 与 diff check 均通过；100% restored exact 通过，150% window/interaction 由用户人工复验通过。
  未修改或提升视觉 baseline。100% maximized-none 的批准图残留 row hover，而当前 capture harness 会将
  pointer 停到 client 外；该 oracle 污染已登记给 E3 收口，不作为 E1 绘制漂移证据。

### PM4-R14 — Launch transaction 在依赖预校验前改变 sink

- **原则**：状态事务、无效状态不可表示。
- **位置**：
  - `editor-app/app/manager/project_manager_surface_route.cpp:121-155`
  - `editor-app/app/manager/project_manager/product/project_manager_product_session.cpp:142-178`
- **问题**：session 可先写 one-shot launch sink，route 随后才检查 `engine.applicationControl`。正常 app 应提供该
  依赖，但 invariant 失败时函数返回 Err，sink 已经不可逆改变。
- **修复**：在执行任何 launch-capable intent 前预校验完整 transition context；更佳做法是向 session 注入
  已验证的 `WorkspaceTransitionCoordinator`/capability，而不是分别暴露 sink 和 application control。
  测试必须证明依赖缺失时 sink 未改变。
- **D3 执行状态（2026-07-17）**：已完成。capability 默认全部 false，formal 与 preview fixture 对当前
  13 个 visible action 逐项声明 supported/unavailable；preview 显式保留原 approved capability，不改变
  受保护 renderer。formal route 以 `PreviewMode | FormalMode` 使 launch sink 只存在于正式模式，product
  session 不再持有 sink；Open/Create 在任何 scan invalidation、project IO 或 index mutation 前要求
  validated workspace-transition port。route 在注入前预校验 `IApplicationControl` 与 one-shot sink，
  coordinator 先提交 owned typed request、成功后才请求退出。自动化覆盖缺 application control、已占用
  sink、直接绕过 route 缺 transition port 均保持 sink/index/filesystem/quit 零副作用，以及成功 launch
  exactly-once 并停止剩余 intents。MSVC 聚焦 `133/133`、全量 non-benchmark `2515/2515` 个启用测试
  通过（57 个 GPU/集成测试按 preset disabled），全量 MSVC Ninja build 成功，Python 工具测试
  `151/151` 通过；include boundary、error policy 和 diff check 通过。UI boundary checker 仍只报告已登记的
  两处测试内 native ImGui 访问，本批未新增。clang-cl 聚焦 build 在到达 D3 touched objects 前仍被 D1
  已提交 Win32 chrome 文件的 4 个 missing-field initializer `-Werror` 阻断；WSL 在编译前因缺少
  `cmake`、`ninja`、`g++` 阻断，因此未声明 clang-cl 全量或 Linux 验证通过。

### PM4-R15 — v1 兼容只靠当前 round-trip，没有历史 fixture

- **原则**：向后兼容、持久化版本、回归证据。
- **位置**：
  - `engine/tools/editor_project/project_index.h:33-35`
  - `engine/tools/editor_project/project_index.cpp:356-363`
  - `engine/core/config/project_config.cpp:18`
  - `tests/data/project_compat/v1/`
  - `tests/unit/editor_project/test_project_index.cpp`
  - `tests/unit/core/test_project_config.cpp`
  - `tests/unit/editor_app/test_project_manager.cpp`
- **问题**：代码仍严格使用 ProjectIndex v1/manifest v1，这是正确的；但测试主要由当前 writer 生成后再由
  当前 reader 读取，不能证明真实 pre-PM4 文件继续工作。
- **修复**：提交只读 golden fixtures：至少包含正常 v1、Missing/Corrupt recent 状态、非 ASCII 路径、字段
  顺序变化和已知错误样本。测试从 fixture 读取、执行 PM4 操作、验证未要求 mutation 时字节不重写；未来
  v2 必须先写 explicit migration/read-old-write-new 计划。
- **执行状态（2026-07-18）**：已完成。ProjectIndex v1 fixture 追溯到 `186e6cac`，`.ductproj` v1
  fixture 追溯到 `9df3ccd6`；合同变体覆盖 Missing/Corrupt、UTF-8 路径和字段乱序，负向 fixture
  覆盖 duplicate ProjectId、unknown key 与 unsupported version。fixture 由 `.gitattributes` 锁定 LF，
  测试锁定 SHA-256、语义结果和只读路径字节不变；正式 `ProjectManagerController` 初始化历史 index、
  打开历史 manifest 并写回当前 v1 的路径也已覆盖。三个定向 target 构建成功，相关 CTest `81/81`
  通过；未发现 reader 回归，因此没有修改生产源码或持久化 schema。

### PM4-R16 — 文档生命周期和分支门禁与 HEAD 不一致

- **原则**：项目规范、真实 SSOT、变更纪律。
- **位置**：
  - `docs/archive/plans/batch-pm4-project-manager-workflow-closure-spec.md`
  - `docs/archive/plans/batch-pm4-project-manager-workflow-closure-handoff.md`
- **问题**：HEAD 已包含 Unit 3/4 和 DPI 后续修复，活跃 spec/handoff 仍声称“下一步只做 Unit 3”；spec 自身
  要求完成后归档却仍在 `docs/plans/`。`git diff --check 8ca86011..HEAD` 还在 handoff 第 3/4 行失败。
- **修复**：先完成本整改规范；随后写最终 closure record、更新真实验证证据、移除测试豁免、执行
  branch-range diff check，再把 PM4 spec/handoff 移到 `docs/archive/plans/` 并重接所有引用。
- **闭合（2026-07-18）**：最终 closure record 已按第 11.4 节写入，三份 PM4 文档已归档，
  活跃文档引用与 branch-range diff check 已复核。

## 6. P3 清理项

### PM4-R17 — 只写不读状态和未接生产 helper

- **原则**：YAGNI、结构清晰度。
- **位置**：
  - `project_manager_product_session.h:108`
  - `project_manager_product_session.cpp:419-426`
  - `project_manager_dialogs.h:9-19`
  - `project_manager_dialogs.cpp:32-60`
- **问题**：`lastUnavailableIntent_` 只赋值不读取；`BuildCreateProjectParentDialogDesc()` 只有测试调用；
  `BuildOpenProjectDialogDesc()` 目前主要作为 Import builder 的内部中间层。
- **修复**：删除只写状态；将确属内部的 builder 收窄到 `.cpp`，或给出真实生产 owner。不要为了测试保留
  public-ish API。`RefreshProjectStatus/ToggleFavorite/MarkMissing` 属于已有 domain seam，应先核对架构计划，
  不能仅因当前 UI 未调用就盲删。
- **E2 执行状态（2026-07-18）**：已完成。删除只写不读的 `lastUnavailableIntent_`，并将固定 unavailable
  feedback helper 收窄为无 payload 的 private session 方法；删除无生产 owner 的
  `BuildCreateProjectParentDialogDesc()`，将仅作为 Import 中间层的 `BuildOpenProjectDialogDesc()` 从 header
  和实现中移除，Import 直接拥有 filter/title/initial-directory descriptor。Import/Scan/Browse builders
  及其正式异步 owner 保留。`RefreshProjectStatus()`、`ToggleFavorite()`、`MarkMissing()` 继续保留：前两者
  是 architecture truth 明确登记的后续 surface contract，三者均拥有稳定 ProjectId/ProjectIndex
  持久化语义，不以当前 UI 未调用为删除证据。MSVC 聚焦 `84/84` 通过，E2 改动对象经 clang-cl 编译通过；
  clang-cl 完整 target 仍被已登记的 Win32 chrome 4 个 missing-field initializer 阻断。include boundary、
  diff check 通过，UI boundary checker 仍仅报告 2 条既有 test-only native inspection。

### PM4-R18 — Workbench 相邻修复移交 Editor 重做阶段

- **原则**：任务聚焦、可追踪性。
- **位置**：`editor-app/app/workbench/editor_workbench.cpp:665-724` 附近的 PM4 range diff。
- **问题**：Unit 3 handoff commit 同时移除了 Initialize 阶段的 service validation。该修复可能是 Workspace
  handoff 能启动的必要条件，但不属于 Project Manager surface，且没有专门测试解释为何 validation 必须延后。
- **范围处置（2026-07-16）**：不在当前整改中修改或补测 Workbench UI 生命周期。当前只保留
  Manager-owned launch request、Manager 完整 teardown、manifest revalidation 和 Workspace Application
  创建请求之间的接口合同；`EditorWorkbench` 内部 service/theme/frame 初始化顺序移交 Editor 重做阶段。

## 7. Clean Code 七维审查

| 维度 | 结论 | 主要证据 | 处理 |
|---|---|---|---|
| 命名 | 中等偏好 | typed intent/effect/launch sink 清晰；部分 helper 名称掩盖实际兼容语义 | 保留 typed naming，收窄 dialog helper |
| 函数规模/SRP | 高风险 | 146 行 action dispatcher、2465/1808 行 surface TU | 按 feature/handler 行为保持型拆分 |
| 重复/DRY | 中风险 | UI/domain 两套项目名校验、path projection 重复 | editor-project validator + app projection SSOT |
| 过度设计/YAGNI | 中风险 | 只写状态、测试专用 builder、未接能力 seam | 删除确认无 owner 的代码，不建通用事务/任务框架 |
| 魔法数字 | 中风险 | `260` path buffer、visual interaction offsets | 动态路径；语义 anchor；批准的 layout token 不随意改 |
| 结构清晰度 | 高风险 | platform/app/surface 的 path/launch transaction 边界分散 | typed transition/path contracts |
| 项目规范 | 中高风险 | silent cleanup、文档陈旧、branch diff check 失败、flake 豁免 | Result error chain、无豁免门禁、最终归档 |

## 8. 必须保留的正确设计

- `ProjectManagerFinalizedActionQueue` 用显式 Idle/Collecting/Finalized 状态阻止 draw 阶段真实 IO；
- formal/preview 共用唯一 renderer 和 composition path；
- `ProjectManagerProductContent` 先拥有字符串/数组，再构造单 draw 借用 view；
- recent list 以 ProjectId 而不是路径作为稳定身份；
- corrupt index 必须显式 Reset，普通操作不覆盖恢复文件；
- launch sink stack-owned、one-shot、拥有 path，Manager Application 作用域结束后才返回 outcome；
- bootstrap 在 Workspace 前重新加载 manifest，runtime fatal error 不 fallback 回 Manager；
- unsupported product actions 当前大多是 disabled/显式 unavailable，而不是伪成功；
- ProjectIndex/manifest 继续使用明确的 version 1，并对未知/不支持版本显式失败。

这些设计是整改的保护边界。不得以“简化代码”为理由退回 mock fallback、同步 blocking dialog、path hash、
optional path + bool、跨帧 string_view、draw-time IO 或重试判绿。

## 9. 向后兼容矩阵

| 合同 | 当前 | 整改后的兼容策略 | 禁止事项 |
|---|---|---|---|
| `.ductproj` | v1 | reader/writer 继续 v1；增加 pre-PM4 fixture | 本批次升 v2、自动重写 |
| `recent_projects.toml` | ProjectIndex v1 | 保持 schema/ProjectId；只在成功 mutation 后 atomic save | path hash、损坏时自动清空 |
| `LoadProject(const char*)` | 窄字符入口 | 增加 path 主入口；旧入口按 UTF-8 adapter 保留一个周期 | `.string()` 继续扩散 |
| Create target | 允许不存在或空目录 | 显式 target policy；legacy 行为有诊断，严格事务为推荐 | 删除调用方非自有目录 |
| MouseButton event | 新 x/y 默认 0 | `hasPosition=false` 保留旧 producer；SDL 显式 true | 把 `(0,0)` 当“无位置”猜测 |
| launch outcome | 只带 path | typed ProjectId + path + origin；保留 path-only adapter 过渡 | 丢 identity 后按路径猜 entry |
| capability aggregate | 默认 true | 默认 false，producer 显式 opt-in | 新字段自动启用 |
| Windows chrome | PM4 client maximize | 恢复 `HTMAXBUTTON` 和 Snap；自绘只管视觉 | 为去 overlay 降级系统语义 |
| visual manifest | v3、坐标语义错误 | 新版本声明 logical/semantic anchor；旧版显式迁移/拒绝 | 静默解释旧 offset |
| baseline | 单个历史 PNG | hash 锁定的 repo asset 或不可变 artifact source | CaptureOnly 冒充 compare pass |
| CLI | `--project` 等现有 flags | 原样保留；preview flags 仍 dev-only | 用新 flag 绕过正式入口 |

兼容原则：读旧、写当前；不因“修复”静默迁移持久化文件；source adapter 有明确弃用周期；runtime-only
handle 可直接加强 generation；视觉测试格式可以升版，但旧版本必须 fail loud。

## 10. 执行批次与提交边界

### Batch A — 生命周期与数据完整性（必须最先）

1. [x] A1：NativeDialog 完整拥有 filters/strings/properties/callback lifetime；补 descriptor-death
   测试，并为 Project Manager pending dialog 建立 close-defer/input guard。
2. [x] A2：Create staging + verify + atomic commit；补故障注入和 cleanup related-error。
3. [移交] A3：DGUI dock generation identity 属于 Editor UI 重做阶段，不在当前批实现或验收。

建议提交：

- `fix(platform): own async native dialog filter storage`
- `fix(editor-project): make project creation transactional`

### Batch B — 路径与兼容合同

1. B1（已完成）：建立 native path / UTF-8 codec 和 `LoadProject(path)` 主入口；保留旧 adapter。
2. B2（已完成）：surface 动态路径状态，移除 260 字节限制；非 ASCII/长路径测试。
3. B3（已完成）：MouseButton position validity；旧 producer 兼容测试；更新 platform 架构文档。
4. B4（已完成）：typed launch request 带 ProjectId/recovery context。

建议提交：

- `fix(core): preserve native project paths across project handoff`
- `fix(platform): preserve button-only event compatibility`
- `fix(editor-app): carry project identity across workspace handoff`

### Batch C — Windows 交互与视觉证据

1. C1（已完成，`1220d9c2`）：恢复 Project Manager 的 `HTMAXBUTTON`，在 platform adapter
   解决视觉/hover 协作；不得修改 `editor_framework` 或现有 Editor UI。
2. C2（已完成，`56cf1061` + C3 follow-up）：visual manifest 使用 semantic target，验证真实
   命中结果。
3. C3（已完成）：`f0ddc2a8` 建立 completeness checker/candidate pipeline，`fe3b8dd7` 修复候选
   审查发现的高 DPI modal 溢字；最终 65-case corpus 从 committed source `96114103` 在 Windows
   build 26200、Vulkan、`NVIDIA GeForce RTX 5060 Ti` 环境重拍并于 2026-07-18 人工批准。100% 为
   33 case；150% 为 32 case，并使用 3620x2036 显示模式保证 2040x1470 restored client 全部在屏内。
4. C4（已完成）：window-owned 65-case corpus 在真实 100%/150%、restored/maximized 环境零容差
   exact 通过；2026-07-18 用户在相同 100%/150% 环境完成人工 window/interaction 验收并明确批准。

建议提交：

- `fix(project-manager): preserve native maximize and snap semantics`
- `test(project-manager): make dpi interactions semantic`
- `test(project-manager): establish approved visual baselines`

### Batch D — 响应性与产品语义

1. [x] D1：可取消 Scan job/state machine；主线程原子发布结果。
2. [x] D2：项目名 validator SSOT、跨平台 display path。
3. [x] D3：capability fail-closed、transition dependency preflight。

建议提交：

- `refactor(project-manager): make project discovery cancellable`
- `refactor(project-manager): centralize project creation validation`
- `fix(project-manager): fail closed on unavailable project capabilities`

### Batch E — 维护性重构与最终收口

1. E1（已完成）：先有可信视觉/交互门禁，再按 feature 拆 session/surface TU。
2. E2（已完成）：删除 Project Manager 内已确认废旧状态/helper；不处理 Workbench lifecycle。
3. E3（已完成）：运行验证、更新 truth docs，并形成不涂绿转交项的 closure record。
4. E4（已完成）：归档 PM4 spec/handoff 和本整改 spec，重接引用并完成
   branch-range diff check。

PM4-R15 的 pre-PM4 ProjectIndex/manifest v1 golden fixture 门禁已在进入 E1 前闭合。PM4-R17 由 E2
显式验收；PM4-R16 的活跃文档 truth 与归档引用由 E3/E4 闭合。
PM4-R07 与 PM4-R18 已移交 Editor UI 重做阶段，不属于本分支的 E 批实现或判绿手段。

E3 最终执行证据（2026-07-18）：Win32 chrome native structs、Project Manager/bootstrap
aggregates 与 DGUI test-only inspection seam 的可移植性问题已由 `4c3a46e4`、`b37ab519`、
`6327dd1a` 闭合。MSVC/clang-cl Ninja product build、PM4 定向测试、Python tools/build-test suite
`159/159`、include boundary、UI architecture boundary 与 branch-range diff check 均通过。Linux GCC
在最终窗口修复后重新链接 `duct_editor` 成功；E3 期间 GCC/Clang 都取得过 product-target
编译/链接覆盖。Windows 100%/150% 与 Linux Wayland 的窗口、全屏、resize、custom chrome 和
交互均由用户人工验收通过。

完整 suite 仍保留三个未判绿 finding：MSVC 的 DGUI generation 用例曾在全量顺序下失败一次后
单独复跑通过；clang-cl 的 rendering integration frame-retirement 用例稳定失败；WSL GCC
全量编译被 `test_culling_system.cpp` 的 dangling-reference `-Werror` warning 阻断。三者均不经过
PM4 产品路径，分别转交 Editor UI 重做、rendering lifecycle 和 Linux 可移植性独立任务。
受批准的 matrix-v4 仍是 65-case corpus（33 个 100%，32 个 150%）；后续一次全黑 capture
已被 fail-closed harness 拒绝且未提升，本归档不宣称新的 current-source recapture。

每个 Batch 独立构建、测试、提交；不得把全部整改压成一个大提交，也不得在文档归档提交里混生产代码。

## 11. 验证矩阵

### 11.1 自动化

```powershell
.\tools\with_msvc_env.ps1 cmake --preset debug-msvc-vcpkg-ninja
.\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja
.\tools\run_with_watchdog.ps1 -- `
    .\tools\with_msvc_env.ps1 ctest --preset debug-msvc-ninja-no-benchmark --output-on-failure

.\tools\with_msvc_env.ps1 cmake --preset debug-clangcl-vcpkg
.\tools\with_msvc_env.ps1 cmake --build --preset debug-clangcl-vcpkg
.\tools\with_msvc_env.ps1 ctest --preset debug-clangcl --output-on-failure

.\tools\run_wsl_linux_verification.ps1 -Compiler both

python tools/check_include_boundaries.py
python tools/check_ui_architecture_boundaries.py
python -m pytest tools/tests tools/build_test/tests -q
git diff --check 8ca86011..HEAD
```

必须额外执行：

- NativeDialog descriptor/filter 在 callback 前销毁的 lifetime test；
- Create 每个 failure point 的 fault-injection/rollback test；
- DGUI stale handle 用例 `--repeat until-fail:200`，不得失败后重跑判绿；
- ProjectIndex v1/manifest v1 pre-PM4 fixture；
- Windows Unicode、emoji、260+ 路径；Linux 路径 round-trip；
- button-only event 不改变位置，positioned event 才更新位置；
- Scan cancel、过期 generation 不回写、新 scan supersede old scan；
- handoff revalidation failure 更新正确 ProjectId，index-save failure 进入 related error；
- visual baseline completeness/hash verification。

### 11.2 Windows 人工门禁

在真实 100% 和 150% DPI 各执行 restored/maximized：

1. Minimize、Maximize/Restore、Close 都单击生效，不需要双击；
2. maximize hover 显示 Snap Layout，点击仍由唯一 owner 处理；
3. 标题栏拖动、双击、八方向 resize 正确，普通按钮区域不出现 resize cursor；
4. Projects/Templates/Settings/New Project/Remove confirmation 不越界、不溢字、不被桌面截断；
5. search、sort、dropdown、scrollbar、modal close/cancel/create/remove 均命中正确控件；
6. 中文路径、长路径 Create/Open/Import/Scan/Reopen 成功；
7. Scan 中窗口持续响应，可取消，关闭窗口不产生迟到回调；
8. Create 故障后磁盘无半成品，重试语义明确；
9. Open/Create 产生 owned one-shot launch request，Manager 完整 teardown 后 bootstrap 才重新校验项目；
   验收止于 Workspace Application 创建接口，不进入或操作现有 Workspace UI；
10. visual harness 记录的 semantic target 与真实 hit region 一致，再进行截图比较。

结果（2026-07-18）：用户在真实 100% 和 150% DPI 下完成 restored/maximized 验收；窗口按钮、
Snap Layout、标题栏拖动/双击、八方向 resize、search/sort/dropdown/scrollbar 和 modal 控件均命中正确，
未发现裁切、溢字或错误 resize cursor。C4 人工 window/interaction gate 通过。

### 11.3 当前审查证据

| 检查 | 结果 | 解读 |
|---|---|---|
| E3 PM/native/bootstrap/editor-project/chrome 定向 CTest | MSVC/clang-cl 目标与聚焦套件通过 | 本轮 portability 和 PM4 路径有编译/行为覆盖 |
| full `debug-msvc-ninja-no-benchmark` | 2577 个注册测试中 DGUI generation 失败 1 次；单独复跑通过 | 不以 retry 判绿；finding 保持未判绿并转交 Editor UI 重做 / PM4-R07 |
| full `debug-clangcl` | 2595 个测试中 rendering integration 失败 1 次；单独复跑仍失败 | PM4 路径通过；failure 保持未判绿并转交 rendering lifecycle 任务 |
| UI architecture boundary | 零违规 | test-only native ImGui inspection 已归 DGUI seam，无 checker 豁免 |
| include boundary | 通过 | labs/production include 边界正常 |
| Python tools/build-test suite | 159/159 通过 | 包含 visual matrix/baseline 与边界工具测试 |
| tracked matrix baseline | 65-case v4 approved corpus 存在；E3 一次 100% 重拍为全黑并作废 | harness 已 fail-closed；不宣称有新的 current-source candidate |
| Linux product target | 最终修复后 GCC `duct_editor` 链接通过；E3 期间 GCC/Clang 均有 product-target 编译/链接覆盖 | 跨平台 product path 有构建证据 |
| WSL Linux full gate | GCC 在 `test_culling_system.cpp` 因 dangling-reference `-Werror` warning 阻断 | 未判绿；不经过 PM4 路径，转交 Linux 可移植性任务 |
| `git diff --check 8ca86011..HEAD` | 通过 | 当前 branch-range 无 whitespace error |

### 11.4 2026-07-18 最终范围化裁定

原 stop gate 在整改执行期间有效，也成功防止了把 retry 或无效全黑 capture 写成通过。
最终证据证明 PM4 受影响路径、product build、boundary 和人工交互门禁已闭合，而上表三项
full-gate finding 不经过 PM4 路径。用户因此明确批准一次性、命名的范围化转交：

1. DGUI generation finding 转交 Editor UI 重做 / PM4-R07；
2. `SceneRendererIntegration.RendersScenePreviewFrames` 与
   `RenderFrameLifecycle: no in-flight frame for retired serial 1` 转交 rendering lifecycle 任务；
3. `test_culling_system.cpp` 的 GCC dangling-reference `-Werror` warning 转交 Linux 可移植性任务。

三项均保持为未判绿记录。该裁定不是通用 waiver；未来任何失败都不得引用本次归档
跳过门禁，必须重新证明路径、列明测试/错误/转交 owner 并获得显式裁定。

## 12. Stop gates

出现下列任一情况必须停止当前 Batch，不得局部绕过：

1. 需要改变 ProjectIndex/manifest schema 才能修复：先单独设计 versioned migration；
2. Windows Snap 与自绘视觉无法在现有 adapter 同时满足：先提交 platform contract 方案评审；
3. path codec 会改变旧 `const char*` 的编码解释：先锁定兼容期和调用方清单；
4. Create 无法在目标文件系统上提供 rename commit：明确降级合同和恢复 journal，不宣称 atomic；
5. scan job 需要新的全局 scheduler 或跨 Application singleton：停止，改用现有 jobs/局部 owner；
6. visual exact-RGBA 受环境不确定性影响：固定 reference lane 或改为分层 oracle，不调大 tolerance 掩盖；
7. PM4 受影响 suite 仍需排除/重跑才绿：不得归档。只有证明不经过 PM4 路径、
   列明测试/错误/转交 owner 并获得用户显式裁定的 finding 可做范围化转交；
   它必须保持为未判绿记录，不得写成 suite 通过；
8. 行为保持型拆分导致任何批准 geometry/interaction 漂移：回退该拆分并缩小提交。

## 13. Definition of Done

PM4 范围化闭合必须同时满足以下条件：

- 7 个 P1 全部关闭，并有针对触发条件的自动化证据；
- P2 中的 scan、事件兼容、ProjectId recovery、validation SSOT、capability、docs truth 全部关闭；
- `.ductproj` v1、ProjectIndex v1 和现有 CLI flags 向后兼容；
- Unicode/长路径在 Windows 正式入口通过，Linux 路径显示与真实创建路径一致；
- Windows 100%/150% restored/maximized 的单击、resize、Snap、modal 全部人工通过；
- visual matrix 的坐标语义可信，baseline 来源可从 clean clone 获取并验证；
- PM4 受影响 suite 不额外排除用例、无 retry-as-success；命名的非 PM4 full-gate
  finding 必须保持未判绿、记录错误和 owner，并经用户显式转交；
- `git diff --check`、boundary、tools tests、MSVC/clang-cl product build 与 Linux product-target
  编译/链接证据通过；WSL full gate 的命名非 PM4 阻断不得冒充通过；
- README、CODEBASE_REALITY、editor-app/editor-project/platform 架构文档与代码一致；
- PM4 spec/handoff、本整改 spec 完成后移入 `docs/archive/plans/`；
- 最终提交按 Batch 分开，生产代码、测试、文档证据可追踪。

最终结果：上述 PM4 范围条件已闭合，三项命名 finding 按第 11.4 节保持未判绿并转交，
因此 PM4 文档可归档。这不等于声明整个仓库的 full suite 全绿，也不取代分支后续的
常规集成审查。Editor UI、rendering 和 Linux 可移植性转交任务仍在 PM4 之外保持开放。
