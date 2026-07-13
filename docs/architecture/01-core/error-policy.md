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

本文档是 Duct Engine 可恢复错误、程序员错误、设备丢失、致命失败和日志错误边界的权威合约。所有可失败公共操作使用 `duct::Result<T>` / `Result<void>`；模块文档只声明本模块的具体错误，不另建一套传播模型。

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

`SwapchainOutOfDate` 是可辨识的 surface 生命周期状态，不等同于 `DeviceLost`。`NotInitialized` / `InvalidState` 用于已知状态机违规；不得用 `Unknown` 代替已知状态。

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
6. `FormatError()` 是面向日志/诊断的统一格式化入口，不是另一个存储通道。

## 3. `ErrorCode` 分类规则

| 场景 | 代码 |
|---|---|
| 调用发生在对象/子系统初始化之前 | `NotInitialized` |
| 生命周期、重入或状态机顺序非法 | `InvalidState` |
| 输入、描述、持久数据或内部可验证契约非法 | `InvalidData` 或更具体 schema/resource code |
| SDL、Win32、文件系统等平台调用失败 | `PlatformFailure` |
| Vulkan/D3D12/驱动调用失败且不是更具体错误 | `BackendFailure` |
| 明确的 GPU 设备移除/丢失 | `DeviceLost` |

具体到 rendering 状态机：`RenderFrameLifecycle` 的非法 transition、过期 token、错误 phase，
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
```

`Err(Error)` 与 `PropagateError(Error)` 只接受 rvalue；普通传播必须消费失败
`Result`，不得通过 `GetError()` 隐式复制。`Error` 本身仍可复制，供
`LogHealth` 快照、持久失败记录等确有独立所有权的场景显式复制。

`TakeError()` 仅能对 rvalue `Result` 调用。它先移出拥有型 `Error`，再立即把源对象切换为
`ConsumedResultState`。提取错误后的 `Result` 只允许销毁或重新赋值；再次调用 `IsOk()`、
`IsErr()`、bool conversion、`GetError()`、`Unwrap()` 或再次提取都会进入 `Fatal()`。重新赋值
`Ok` 或 `Err` 后恢复为正常可访问状态。

不存在以下 API：

- code-only `GetError()`；调用方使用 `result.GetError().Code()`。
- `GetMessage()`；消息属于 `Error`。
- `UnwrapOr` / `UnwrapOrElse`；引擎核心不把失败隐式变成成功值。
- 始终存在的 `ErrorInfo` 或独立 last-error 缓存。

`Unwrap()` 只允许在成功已经由控制流或硬不变量证明时使用。误用会进入带调用点和完整错误链的 `Fatal()`。

直接构造 `Error` 或使用 code/message `Err` 重载时必须显式传入错误起源的
`ErrorSubsystem`。`Unspecified` 只保留为稳定数值兼容项，不得用于生产错误构造。

## 5. 标准传播

### 无值传播

```cpp
auto Save() -> Result<void> {
    DUCT_TRY(WriteHeader());
    DUCT_TRY(WritePayload());
    return Result<void>::Ok();
}
```

`DUCT_TRY` 只接受 `Result<void>`，表达式只求值一次。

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

无附加语义时使用 `Result<T>::Err(std::move(child).TakeError())`；需要跨 `Result`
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

- `Fatal(module, message, source_location)`：打印调用点、尝试 `log::EmergencyFlush()`，然后 `abort()`。
- `Fatal(module, error, source_location)`：先用 `FormatError()` 输出完整根因、上下文和 related errors。
- `DUCT_ASSERT`：程序员不变量，只在 Debug/Development 构建生效。
- `DUCT_VERIFY`：表达应成立但调用方仍继续的诊断；不可替代 `Result`。

Debug 断言和 Release 返回错误不得表达同一个可达运行时分支，否则构建变体会产生不同行为。可达状态机错误统一返回 `InvalidState` / `NotInitialized`。

## 8. Logging 边界

Logging 的 sink failure 以完整 `Error` 保存并返回；`LogHealth::firstError/lastError`
保存完整错误快照，不再拆成 code/message/boolean 三套状态。首个 sink failure 是返回错误的
root，后续 failure 按发生顺序进入 `related`；结构化错误日志统一通过 `WriteErrorAt` /
`DUCT_LOG_ERROR_OBJECT` 和 `FormatError` 输出。Fatal 路径只进行 emergency flush，不依赖异步
worker 最终成功。

Backend terminal/cleanup 边界若因 `void` / `noexcept` 无法把失败返回给调用方，Error 级日志必须
使用 `DUCT_LOG_ERROR_OBJECT`；可恢复 Warn 级日志必须使用 `FormatError()`。不得只输出
`Error::Message()`，否则 subsystem、native code、origin、contexts 和 related errors 会丢失。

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
花括号控制流中的 `DUCT_TRY_ASSIGN`。检查器忽略注释和字符串并支持多行调用。

建议静态审计：

```powershell
rg "GetMessage\(|GetStructuredError|UnwrapOr|UnwrapElse" engine editor-app runtime-app tools labs tests
rg "ErrorCode::Unknown" engine editor-app runtime-app tools labs
rg -U "Result<.*::Err\(.*GetError\(\)\.Code\(\).*GetError\(\)\.Message" engine editor-app runtime-app tools labs tests
```
