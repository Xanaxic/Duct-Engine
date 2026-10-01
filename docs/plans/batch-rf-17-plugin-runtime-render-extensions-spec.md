# RF-17 静态渲染扩展与 API 毕业合同

> Status: direction anchor；完整扩展 SDK 仍 deferred，不是当前开工任务。
> Authority: [ADR-0004](../adr/0004-asset-publication-and-render-resolution-boundaries.md)。
> Scope boundary: [Rendering 验证合同](../reference/rendering/rendering-verification-contract.md)。

> 本轮只整理第一方内部扩展边界，不执行本文完整 SDK。未来用户另行启动时按实际消费者重基。

## 1. 裁决

Duct 可以扩展 GI、Sky、Shadow、Material 和自定义功能；这些能力不等于运行时动态加载。
保持 OVR-010：runtime rendering 不引入 LoadLibrary/dlopen、第三方 binary hot-unload 或 sandbox。
第一方与第三方高级扩展使用 source/static linking、build/cook registration、明确版本与校验。

窄的实际接口可以提前实现和消费；不需要先建通用 PluginManifest/PluginRegistry/生命周期框架。
也不需要等 Mesh Shader、DDGI、完整 Water 才允许写一个真实 post pass 或第二材质。

## 2. 两级准入

### 领域内接口

同领域至少两个真实实现共同验证 schema、输入/输出、owner、错误、pass/Shader/cook 与适用性。
Disabled、wrapper、测试替身不算第二实现。配置/Shader authoring 不以高级 SDK 全部完成为门槛。

从实际共用字段中提炼 descriptor；不要先规定几十项未使用字段。材质、post、scene processor
和 geometry 有不同 cardinality/lifetime，不以字符串+void pointer 统一全部注册。

### 完整高级扩展包

公开通用 module packaging 与长期 source compatibility 前，需要：两个真实 first-party stacks；
一个覆盖 Scene+material/Shader+graph+tool/cook 的复杂 Feature；领域组合校验、诊断、CPU/GPU
lifetime 与失败证据。只对宣称支持的领域提出相应实现门槛，不强制每个包都包含 Mesh Shader。

Whole-pipeline replacement 保持现有内部 provider seam；另有两个真实完整 pipeline 的消费与
生命周期证据后再讨论公开。共享基础设施不表示任意材质能跨任意 pipeline 自动兼容。

## 3. 静态扩展的最小执行链

```text
source/static module + build/cook descriptors
→ identity/version/dependency validation
→ available variants and compatibility signature
→ device/pipeline policy resolution
→ Scene / pipeline instances
→ per-view graph contribution
→ drain / GPU retirement / destruction
```

build/cook signature 与设备 selection fingerprint 分开。shipping runtime 消费构建后的数据，不
为读取它链接 tool JSON/importer 或动态扫描未知 binaries。

注册在可见实例创建前完成；active frame 不变更结构表。参数变化、每帧物体路由、cache update
不是结构注册。真正结构更换采用验证、预算检查、安全边界切换与旧资源 retirement。
Shader package 热重载是 tooling-owned transaction，不等于 module unload。

## 4. 未来 API 验收

每个可公开领域给出：stable ID/version、支持的 pipeline/view/geometry/material、required/provided
semantics、shared-service scope key、依赖/冲突、fallback policy、cook variant、实例 owner 与销毁
顺序、negative tests。第一方不得以私有后门绕过本应由公共合同保证的语义；不强迫一切内部优化
都变成公共 ABI。

至少验证：duplicate IDs、version mismatch、依赖环、缺 capability/producer、错误 scope、
unsupported pass/material、cook/package mismatch、迟到注册、GPU 在用时卸载、候选失败不半切换。
证据通过 [Rendering 验证合同](../reference/rendering/rendering-verification-contract.md#1-验证范围与测试目标)
的实际目标发现与产品测试给出；本文件不授权创建空 plugin targets。

停止：单一实现先建大框架、将所有窄 API 等待完整 SDK、runtime 动态加载、global callback list、
跨帧裸借用 Editor 指针、模块直接修改 Forward internals、未经过组合/生命周期验证就承诺稳定 ABI。
