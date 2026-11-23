---
id: error-policy
layer: 0
title: Error Policy
status: v0
group: infrastructure
cmake_targets: []
depends_on: [core]
standards:
  layer-discipline: implements
  result-error-handling: implements
  stable-guid-identity: n/a
  versioned-persistent-format: n/a
  components-pure-data: n/a
---

# Error Policy — 统一错误处理、传播与致命失败策略

## 职责

本文档是 Duct Engine 可恢复错误、程序员错误、设备丢失、致命失败和日志错误边界的权威合约。在 API 允许的输入和状态下可能发生的运行时失败使用 `duct::Result<T>` / `Result<void>`；模块文档声明各自的输入域和具体错误，不另建传播模型。正常缺失、内部前置条件与运行时失败按下节区分。

实现入口：

- `engine/core/error/error_code.h` — 稳定错误分类。
- `engine/core/error/error.h` — 拥有型结构化 `Error`、上下文链和 related errors。
- `engine/core/error/result.h` — `std::variant` 式成功/失败存储。
- `engine/core/error/result_macros.h` — `DUCT_TRY` / `DUCT_TRY_ASSIGN`。
- `engine/core/error/assert.h` — `Fatal`、assert、verify。

## 依赖

- `02-core-foundation.md` — Core 与 Logging 所有权。
- `foundation-lifetime.md` — 显式 shutdown/flush/unload 失败边界。
- `../../engineering/agent-coding-guidelines.md` — 全仓编码约束。

## 被依赖

- 所有 engine、editor、runtime、tool 和 test 模块。

---

## 1. 三类失败必须分开

| 类别 | 例子 | 表达方式 | 处理原则 |
|---|---|---|---|
| Programmer error | 对 `Ok` 调 `GetError()`、对 `Err` 调 `Unwrap()`、内部不变量损坏 | `DUCT_ASSERT` / `Fatal` | 不伪装成可恢复运行时失败 |
| Runtime failure | 文件、配置、序列化、资源、平台或后端调用失败 | `Result<T>::Err(Error)` | 保留根因并向真实调用路径传播 |
| Device loss | Vulkan/D3D12 明确报告设备移除或丢失 | `ErrorCode::DeviceLost` | 不降级成普通 backend error，不静默重建或继续提交 |

`SwapchainOutOfDate` 是可辨识的 surface 生命周期状态，不等同于 `DeviceLost`。公共 API 合同中的初始化/状态拒绝使用 `NotInitialized` / `InvalidState`；不得用 `Unknown` 代替已知状态。

### 输入域与检查位置

- 正常缺失可以用 `optional` 或既有明确可空查找接口；谓词返回 bool。读取失败、损坏数据等不能混成“未找到”。
- 已满足前置条件的内部计算直接返回值。校验放在真正接收未验证输入或可能失效状态的入口，保证在调用链内持续成立时不重复检查。
- 数学/布局不是豁免类别：矩阵不可逆、未验证用户输入等是否为正常失败，取决于该 API 的输入域。自己计算出来的数据也不自动保证有限或不溢出。
- 程序员不变量违反按断言/Fatal 处理；发布版必须终止的情形不能只依赖 Debug 断言。已有公共 API 的拒绝、状态与清理语义仍是合同，调整它需要相应范围的实现和回归，不能局部把 Result 改 void。
- 默认值必须是明确允许的业务结果。例如配置项正常缺失可用约定默认，配置解析损坏和 GPU 故障仍应传播。任何默认值操作都必须保留需要报告的失败，不能用“可恢复”解释成无条件吞错。

## 2. `Error` 合约

一个失败由拥有型 `duct::Error` 表达：

```cpp
class Error {
public:
    ErrorCode Code() const noexcept;
    std::string_view Message() const noexcept;
    ErrorSubsystem Subsystem() const noexcept;
    std::optional<NativeErrorCode> NativeCode() const noexcept;
    const std::source_location& Origin() const noexcept;
    std::span<const ErrorContext> Contexts() const noexcept;
    std::span<const Error> RelatedErrors() const noexcept;

    Error WithContext(std::string message, std::source_location location) &&;
    Error WithRelated(Error related) &&;
};
```

硬约束：

1. `message` 描述最底层失败；上层不得把旧 message 拼进新 message。
2. 上层语义使用 `WithContext()`，每层同时记录 `source_location`。
3. 回滚、清理、通知等次级失败使用 `WithRelated()`；主操作错误保持为主错误。
4. Vulkan、HRESULT、Win32 或 errno 数值若可得，写入 `NativeErrorCode`，不要只格式化进字符串。
5. `ErrorSubsystem` 表达错误最初归属；传播时不覆盖根因 subsystem。
6. `FormatErrorSummary()` 用于界面短提示和日志主行：最外层有效上下文、根因消息、
   `[Subsystem/Code]` 与可用的 native 错误码。保持一行，不拼入绝对路径、调用点或编译器函数签名。
   `FormatErrorDetail()` 保留完整上下文与 related 错误链，位置使用相对 `file:line`。
   `FormatError()` 保留完整原格式，供崩溃报告及依赖原格式的诊断使用。

## 3. `ErrorCode` 分类规则

| 场景 | 代码 |
|---|---|
| 调用发生在对象/子系统初始化之前 | `NotInitialized` |
| 生命周期、重入或状态机顺序非法 | `InvalidState` |
| API 合同要求拒绝的输入、描述或持久数据非法 | `InvalidData` 或更具体 schema/resource code |
| SDL、Win32、文件系统等平台调用失败 | `PlatformFailure` |
| Vulkan/D3D12/驱动调用失败且不是更具体错误 | `BackendFailure` |
| 明确的 GPU 设备移除/丢失 | `DeviceLost` |

具体到 rendering 状态机：`FrameLifecycle` 的非法 transition、过期 token、错误 phase，
以及 D3D12 frame/command-list 的调用顺序错误使用 `InvalidState`；外来 token、无效
serial/slot、非法 desc/handle/尺寸/格式继续使用 `InvalidData`。
| swapchain acquire/present 明确过期 | `SwapchainOutOfDate` |

`Unknown` 只保留为历史数值兼容项。新生产错误不得构造 `ErrorCode::Unknown`；“尚无错误”必须用 `std::optional` 或独立状态表达。

## 4. `Result<T>` 存储与访问

`Result<T>` 使用 `std::variant<T, Error, ConsumedResultState>`；`Result<void>` 使用
`std::variant<std::monostate, Error, ConsumedResultState>`。`ConsumedResultState` 是不可由调用方
构造或观察的内部状态；成功状态不构造 `Error`、错误字符串或错误容器。

```cpp
auto Ok(T value) -> Result<T>;
auto Err(Error&& error) -> Result<T>;
auto Err(ErrorCode code, std::string message,
         ErrorSubsystem subsystem) -> Result<T>;

auto IsOk() const noexcept -> bool;
auto IsErr() const noexcept -> bool;
auto Unwrap() & / const& / && -> ...;
auto GetError() const -> const Error&;
auto TakeError() && -> Error;
auto Map(F&& transform) && -> Result<U>;
auto AndThen(F&& next) && -> Result<U>;
auto UnwrapOr(T fallback) && -> T;
```

`Err(Error)` 与 `PropagateError(Error)` 只接受 rvalue；普通传播必须消费失败
`Result`，不得通过 `GetError()` 隐式复制。`Error` 本身仍可复制，供
`Health` 快照、持久失败记录等确有独立所有权的场景显式复制。

`TakeError()` 仅能对 rvalue `Result` 调用。它先移出拥有型 `Error`，再立即把源对象切换为
`ConsumedResultState`。提取错误后的 `Result` 只允许销毁或重新赋值；再次调用 `IsOk()`、
`IsErr()`、bool conversion、`GetError()`、`Unwrap()` 或再次提取都会进入 `Fatal()`。重新赋值
`Ok` 或 `Err` 后恢复为正常可访问状态。

`Map` 将成功值转换为拥有型结果；`AndThen` 的回调返回另一个 `Result<U>`，不形成嵌套。
两者在失败时不执行回调，原样移动完整错误，不添加传播帧。需要领域上下文时使用下面的传播宏。
`Result<void>` 对应回调不接收参数；两者均支持返回 `Result<void>`。回调通过 `std::invoke`
调用，支持 move-only callable。`Map` 不接受引用返回，借用外部对象用 `std::reference_wrapper`；
回调不得返回指向被消费成功值的引用或视图。

这些组合方法只接受非 const 右值。临时结果可直接链式调用，具名结果必须显式 `std::move`。
成功与失败分支都会消费源结果，之后只允许销毁或重新赋值，与 `TakeError` 的误用检查一致。
回调开始前源已消费；回调抛出的 C++ 异常照常传播，不自动转成 `Error`。
既有 `Unwrap() &&` 仍只提供右值引用，其原有语义不变。

`UnwrapOr` 只适用于所有可能错误均允许同一个默认值的操作，参数会在调用前求值；
成功时返回原值，失败时销毁错误并返回默认值，支持 move-only 值。它不区分错误分类。
查找正常缺失优先 `optional::value_or`；有读取/解析/GPU 故障时先显式分类和传播，
不得直接套用 `UnwrapOr`。当前消费者是序列化拒绝落盘时的诊断类型名：缺失显示 `unknown`，
序列化错误仍然返回。

```cpp
return ParseGuid(text).Map([](Guid guid) { return AssetId(guid); });
return SerializeProjectManifest(project).AndThen([&](auto content) {
    return io::WriteTextFileAtomic(manifestPath, content, "WriteProjectManifestAtomic");
});
```

接口参考 [Rust Result](https://doc.rust-lang.org/std/result/enum.Result.html) 的消费与短路语义，
以及 [tl::expected](https://github.com/TartanLlama/expected/blob/master/include/tl/expected.hpp) 的 C++ 组合接口。
当前保留 Duct 的固定 `Error`、Fatal 和消费态合同，自行实现上述小范围能力，未引入第三方依赖或复制其源码。

当前实现未提供以下 API/存储形态：

- code-only `GetError()`；调用方使用 `result.GetError().Code()`。
- `GetMessage()`；消息属于 `Error`。
- `UnwrapOrElse`、`MapError`、`OrElse`；没有当前需求时不预置扩展。
- 始终存在的 `ErrorInfo` 或独立 last-error 缓存。

`Unwrap()` 只允许在成功已经由控制流或硬不变量证明时使用。误用会进入带调用点和完整错误链的 `Fatal()`。

直接构造 `Error` 或使用 code/message `Err` 重载时必须显式传入错误起源的
`ErrorSubsystem`。`Unspecified` 只保留为稳定数值兼容项，不得用于生产错误构造。

模块内不要为固定的 `ErrorCode`/`ErrorSubsystem` 再包一层同形 helper（R08.1 裁定）；调用点直接走
`Result<T>::Err` / `Error`，只有承担 native code、上下文字段拼接或分类职责的 helper 才保留。

## 5. 标准传播

两个宏均支持可选上下文，旧调用保持有效：

```cpp
DUCT_TRY(WriteHeader(), "writing scene header");
DUCT_TRY_ASSIGN(auto asset, LoadAsset(id), "loading scene asset");
```

上下文表达式只在失败时求值一次；每次失败追加一帧，位置指向宏调用行。
省略上下文时仍追加原有的空文本位置帧。需要清理、状态更新或聚合次级错误时保留显式分支，
不要把这些动作藏进上下文表达式。

### 无值传播

```cpp
auto Save() -> Result<void> {
    DUCT_TRY(WriteHeader());
    DUCT_TRY(WritePayload());
    return Result<void>::Ok();
}
```

`DUCT_TRY` 只接受 `Result<void>`，表达式只求值一次。可选第二个参数提供领域上下文。

### 取值传播

```cpp
auto Load() -> Result<Resource> {
    DUCT_TRY_ASSIGN(auto bytes, ReadBytes());
    DUCT_TRY_ASSIGN(auto resource, Decode(bytes));
    return Result<Resource>::Ok(std::move(resource));
}
```

`DUCT_TRY_ASSIGN(lhs, expression)` 可用于声明或赋值，必须作为带花括号作用域中的独立语句。

### 添加领域上下文并跨 `Result` 类型传播

```cpp
auto decoded = Decode(bytes);
if (decoded.IsErr()) {
    return duct::PropagateError(std::move(decoded).TakeError(),
                                "decoding material resource " + path);
}
```

无附加语义的纯传播使用 `DUCT_TRY` / `DUCT_TRY_ASSIGN`；只有分支里还要做清理、日志或聚合次级错误时
才显式写 `Result<T>::Err(std::move(child).TakeError())`；需要跨 `Result`
类型或增加语义时使用 `PropagateError(std::move(child).TakeError(), "operation phrase")`。
context 必须是无尾随冒号、无旧错误消息复制的操作短语，例如 `loading project`、
`creating RHI device`。禁止重新构造 `Err(old.Code(), "prefix: " + old.Message())`。

## 6. 多失败与清理

主操作失败后，回滚也可能失败。不得覆盖主因，也不得把两个错误压成一条动态字符串：

```cpp
auto error = std::move(submit).TakeError().WithContext("submitting frame");
if (cleanup.IsErr()) {
    error = std::move(error).WithRelated(
        std::move(cleanup).TakeError().WithContext("rolling back submission"));
}
return Result<void>::Err(std::move(error));
```

析构函数不得承担可失败清理。可失败释放必须在显式 `Shutdown` / `Flush` / `Unload` / frame lifecycle API 中返回 `Result`，或在不可返回的边界形成可观测错误。

## 7. Fatal、assert 与 verify

- `Fatal(module, message, source_location)`：将错误和调用点写入日志及 stderr，尝试 `log::EmergencyFlush()`，然后 `abort()`；断言失败也遵循先记录再 flush/abort 的顺序。
- `Fatal(module, error, source_location)`：先用 `FormatError()` 输出完整根因、上下文和 related errors。
- `DUCT_ASSERT`：程序员不变量，只在 Debug/Development 构建生效。
- `DUCT_VERIFY`：表达应成立但调用方仍继续的诊断；不可替代 `Result`。

Debug 断言和 Release 返回错误不得表达同一个公共合同内的可达运行时分支，否则构建变体会产生不同行为。此类状态机拒绝统一返回 `InvalidState` / `NotInitialized`；仅违反内部前置条件的程序错误按 §1 处理。

## 8. Logging 边界

Logging 的 sink failure 以完整 `Error` 保存并返回；`Health::firstError/lastError`
保存完整错误快照，不再拆成 code/message/boolean 三套状态。首个 sink failure 是返回错误的
root，后续 failure 按发生顺序进入 `related`。结构化错误日志通过 `WriteErrorAt` /
`DUCT_LOG_ERROR_OBJECT` 同时写入 `message` 摘要、`detail` 完整错误链和日志调用点。文本 Sink 输出两者。
Fatal 路径同步记录诊断再 emergency flush。

Backend terminal/cleanup 边界若因 `void` / `noexcept` 无法把失败返回给调用方，Error 级日志必须
使用 `DUCT_LOG_ERROR_OBJECT`；可恢复错误发 Warn 时使用 `WriteErrorAt(Level::Warn, ...)`。
不要把 `FormatError()` 或编译器签名拼进主行，也不要只记录 `Error::Message()` 而丢掉结构化诊断。

逐对象创建等底层跟踪使用 `Verbose`，仅在显式放开日志级别时交给 Sink，始终不占 Editor 的
2,048 条内存历史。预期状态变化（例如编辑导致 Lightmap 正常过期）不发 Warn。按帧重复检查的
故障在业务入口按实际故障身份去重；Output Log 的 Collapse 只合并显示，不代替发射端去重。

## 9. 验证门槛

错误模型变更至少验证：

1. `duct_test_result`：variant 状态、move-only value、误用 death tests、完整数值矩阵、
   source location、深层 context/related 和重新赋值。
2. `duct_test_result_macros_compile`：带花括号的 `if/else`、声明式/赋值式 lhs、
   单次求值和连续宏展开编译契约。
3. 全仓编译：确保没有旧 code/message 转发签名残留。
4. 全量非 benchmark 测试。
5. MSVC 与 clang-cl 编译；涉及平台公共头或模板时执行 Linux GCC/Clang 验证。
6. `duct_bench_core_error_result`：记录复制/移动传播、深 context、related tree 和
   `FormatError()` 成本；benchmark 不进入默认测试流，也不擅自新增性能阈值。

`python tools/check_error_policy.py --root .` 是生产代码门禁：禁止
`Err/PropagateError(GetError())`、冒号结尾 context、显式 `Unknown/Unspecified`，以及未加
花括号控制流中的 `DUCT_TRY_ASSIGN`。检查器忽略注释、普通字符串、字符字面量和形式正确的
raw string，并把 `1'000` / `0xFFFF'FFFF` 这类数字分隔符留在代码里；支持多行调用。它不是
完整 C++ 词法分析器。

建议静态审计：

```powershell
rg "GetMessage\(|GetStructuredError|UnwrapOr|UnwrapElse" engine editor-app runtime-app tools labs tests
rg "ErrorCode::Unknown" engine editor-app runtime-app tools labs
rg -U "Result<.*::Err\(.*GetError\(\)\.Code\(\).*GetError\(\)\.Message" engine editor-app runtime-app tools labs tests
```
