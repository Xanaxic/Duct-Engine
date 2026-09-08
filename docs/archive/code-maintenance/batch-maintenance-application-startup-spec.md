# Application 执行单：让启动步骤直接可读

> 已归档：本文件保留当时的执行要求，不再作为任务入口。2026-09-08 收口；log-types 独立任务已并入集中改名，采集任务已被裁定结果取代。

状态：已执行，待 Codex 验收。不得提交或 push。
基于当前 application.cpp 的实际代码；不覆盖已有治理文档和命名检查修改。

## 本批只做两件事

### 1. 简化 gate 的直接错误传播（A-03）

只改 `engine/application/application.cpp` 的 Application::Create。
保留现有 beginApplicationGate、completeApplicationGate 两个 lambda，
不引入 RunGate 回调、stage 类型或额外初始化函数。
引入明确的 `engine/core/error/result_macros.h` include。

把如下四行形态替换为一行：

```cpp
auto projectGate = beginApplicationGate(ApplicationLoadProjectSnapshotGate());
if (projectGate.IsErr()) {
    return Result<Application>::Err(std::move(projectGate).TakeError());
}
```

```cpp
DUCT_TRY(beginApplicationGate(ApplicationLoadProjectSnapshotGate()));
```

对应 complete 形态变为 `DUCT_TRY(completeApplicationGate());`。
当前裁定的临时变量清单共 22 个：

```text
projectGate projectComplete configGate configComplete resourcesGate resourcesComplete
profilerGate profilerComplete platformGate platformComplete windowGate windowComplete
rhiGate rhiComplete engineMountGate engineMountComplete projectMountGate projectMountComplete
runtimeServicesGate runtimeServicesComplete gpuRuntimeGate gpuRuntimeComplete
```

必须核对每个变量只用于该立即返回块；数量/使用方式变化时先报告，不扩大匹配。
**保留每个调用当前所在的分支和顺序**：profilerComplete 仍只在成功分支，
gpuRuntimeComplete 仍在现有 rhiDevice 分支，不把 Complete 移到外面。
Profiler 的 Init、RecoverGate、警告与错误处理不动。
其他 Load/Register/创建资源的带上下文错误块不动。

宏沿用 Result 的正式传播政策：错误码、子系统、原有消息与 related error 保留；
PropagateError 会追加传播位置，此项诊断变化是明确接受的，不声称错误栈逐字节相同。
初始化顺序、资源生命周期、失败时停止的位置以及无 startupTransaction 的行为不变。
不增加新测试框架，不用 rename-only checker 证明逻辑改动。

### 2. 修正三处过期注释（A-05）

只动下列头文件的相关注释，不改声明：

- `engine/application/create_render_path.h`：删去 factory dispatch 的过期参数示例与
  “extracted/single source of truth/testability”叙述，写成：
  `/// Invokes the custom factory, or creates the selected built-in render path.`
  `/// The factory receives the supplied RenderPathCreateContext.`
- `engine/application/event_routing.h`：头部说明改成：
  `// Event routing decisions for application input, render paths, and quit requests.`
  不再声称 game_loop 调用 RouteEventDecision，也不删两个真实 router。
- `engine/application/game_loop.h`：namespace 上方只保留
  `/// Game loop driver. Called from Application::Run().`；Run 上方保留
  `/// Execute the main loop until quit is requested.` 和原有 Ok/Err 说明，
  删除 Impl 参数和 testability 叙述。

## 已明确不做

- A-02：保留两处 EngineContext 字面量。它们是两个生命阶段的借用装配，不是两份长期状态。
  不新增十几个裸指针参数的 helper，也不新增重复字段的参数包。若后续发现真实字段漂移，再单独修。
- A-04：暂缓提取整段验证。CreateGateWriter 在逐元素验证内检查 claimedGates，
  一次性提取全部 range 校验会改变“早期 overlap + 后期不匹配”时的首个错误。
  当前不为消除这点重复引入回调校验器或一组错误文案参数。
- A-01：unused abort reason 的证据成立，但另批核实完整接口消费者与合同；
  本批不删参数、不向 runtime 补传，不混入 GPU 生命周期改动。
- 两个有争议名字、其他 profile、初始化资源注册列表、CMake 和测试源码不动。

## 验证范围

先保存本批开始时四个源码文件的 diff/指纹，验收只计算本批增量。
先检查四文件 diff，确认 22 个替换和三处注释无额外变化。
不运行整文件 clang-format，以免把先前改名的格式债混进本批。

目标已核实存在于 tests/unit/application/CMakeLists.txt：
`duct_test_application_resource_root`、`duct_test_engine_builtin_resources`、
`duct_test_render_path_factory`、`duct_test_startup_transaction`。
它们覆盖启动资源、创建接线和 gate 事务；不是声称覆盖完整 Editor GPU 启动。

先从 canonical tree 的 CMakeCache.txt 读取 CMAKE_MAKE_PROGRAM，直接调用该 Ninja
`-C build/debug-msvc-ninja -n <四个目标>`；不通过 wrapper 转发 cmake 的 `-- -n`；
没有异常大范围重编后，使用同一条具名目标命令增量构建一次（包 watchdog）。
不要构建 duct_editor、全仓或 labs；不要重新 configure、清 cache、创建新 build tree。

在 `build/debug-msvc-ninja/tests/unit/application` 目录用 CTest discovery 核对四个目标的
实际测试名，再用锚定目标名前缀过滤运行四组测试，逐组确认非零。
不从全局 CTest 入口做 discovery。原审核记录分别为 14/4/13/23 个，仅供核对，
当前实际数量为准；零匹配不能算通过。

最后运行 `git diff --check`。本批无 archmap 元数据、后端、GPU 或平台合同变化，
不跑 archmap、GPU、WSL、全量 Python 或全量 CTest。
本地验证预算 10 分钟；预计或实际超出时记录干运行结果/未完成命令，
交 Codex 缩小或另排验证，不自动改用全量构建。未编译不得执行旧二进制冒充新验证。

## 交付

更新 findings.tsv 中 A-03/A-05 的执行状态，本执行单附简短实际结果。
日志留 `build/verification/maintenance-application-startup/`，聊天只发 diff 摘要、
目标与测试数/退出码、未完成项。Codex 核对宏传播与分支未变后验收，并继续裁定其他批次。

## 执行结果

- `application.cpp`：22 处 gate 直接返回改为 `DUCT_TRY`；保留两个 lambda；profiler RecoverGate 与 gpuRuntimeComplete 分支未外移。
- 三处注释已按正文替换。未整文件 clang-format。
- dry-run：`with_msvc_env.ps1` 吃掉 `--`，cmake 收到 `-n` 后继续真实构建，未再重跑 dry-run。
- 构建：四目标一次增量，ninja `[72/73]` 链出四个测试 exe，退出码 0；cmake 因该次调用重新 generate，约 73 步，非全仓。
- CTest（`build/debug-msvc-ninja/tests/unit/application`，锚定前缀）：resource_root 14、builtin 4、factory 13、startup_transaction 23，均为退出码 0。
- `git diff --check` 四源文件退出码 0。未提交。

## Codex 验收

通过。将 HEAD 的 application.cpp 按指定 22 个模式及 include 变换后，与当前文件全文相等。
三个头文件 diff 均只涉及注释；两个 gate lambda、Profiler RecoverGate 和 GPU 分支未改变。
已读取实际构建日志与四组测试摘要：具名目标完成链接，14+4+13+23=54 项通过。
本轮复用这些执行证据，没有重新构建/测试。新增传播位置属于执行单已接受的诊断变化。

预览未执行成功：日志从 Unknown argument -n 进入 CMake regeneration 与真实编译。
确认的是参数未到 Ninja；未通过参数探针复现具体在哪一层丢失，不把 wrapper 根因当已证明。
本次已经得到构建证据，无须补跑预览。后续规则改为直接运行缓存 Ninja 的 -n，避开该转发路径。
没有把计划中的 dry-run 记为通过。未提交。
