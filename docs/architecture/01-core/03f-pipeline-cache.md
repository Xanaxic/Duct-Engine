---
id: pipeline-cache
layer: 2
title: Pipeline Cache
status: v0
group: renderer
path: engine/rendering/shader_system/
cmake_targets: [duct_shader_system]
depends_on: [core, rendering-rhi]
depends_on_planned: [descriptor-bindless, gpu-feature-profile, gpu-runtime]
standards:
  layer-discipline: implements
  result-error-handling: implements
  stable-guid-identity: n/a
  versioned-persistent-format: implements
  components-pure-data: n/a
---

# L2: Pipeline Cache

## 创建仍归各 pass，磁盘只保存驱动数据

Editor、Project Manager 和 Runtime 在创建设备之后、创建第一个 PSO 之前载入缓存；各产品与后端使用独立目录。
通用 Application 默认禁用；测试可传绝对 `Directory`。Windows 使用
`%LOCALAPPDATA%/DuctEngine/PipelineCache/<product>/<backend>/<vendor>-<device>/pipelines.bin`；
Linux 使用 `$XDG_CACHE_HOME/duct-engine/pipeline-cache/…`，未设置绝对路径时使用 `$HOME/.cache`。
没有合法缓存根时，记录原因并按原路径创建 PSO。

各 pass 仍持有和销毁自己的 handle，不按签名全局共享。Vulkan 的 graphics 和 compute
使用同一个设备内 `VkPipelineCache`；D3D12 使用 `ID3D12PipelineLibrary`，按
`G-<sha256>` 或 `C-<sha256>` 读取，且库借用的 seed 字节活到库销毁后。
Vulkan 只把驱动 feedback 中有效的 application-cache hit 计为命中，无效 feedback 计为
`unknown`；文件被接受不等于命中。D3D12 单独统计从磁盘 seed 成功读取的 graphics 和 compute PSO。

## 两层身份：文件能否用，配方是否相同

| 层 | 校验依据 |
|---|---|
| 文件 | 格式 v1、RHI 缓存 ABI 1、配方 schema 3、后端、GPU 厂商/设备、驱动版本、Vulkan `pipelineCacheUUID`（D3D12 为零）、编译能力摘要与 shader manifest 原文 SHA-256。 |
| PSO 配方 | RHI 的统一定宽 LE 编码及 SHA-256：按 stage 记录实际 SPIR-V/DXIL 字节摘要、格式、入口与有无片元阶段；记录有序绑定、push ranges、固定管线状态、附件和顶点输入。后端补齐原生固定状态；D3D12 同时加入序列化 root signature 和解析后的输入语义。调试名、地址、handle、对象 padding、`CachedPSO` 不进入签名。 |

v1 固定头 168 字节，随后是严格升序、无重复的 32 字节配方签名和驱动 blob，最多 65,536 个签名、
128 MiB blob。读入前检查总长；SHA-256 覆盖头部前 136 字节及全部载荷。ShaderLibrary 仍按 manifest
校验每个已提交的 shader artifact；这个文件不是资产、不是跨设备传输格式，也不需要运行时 shader 编译器。

外层校验失败走冷创建；驱动拒绝 seed 时，可用后端尝试空缓存。丢失设备按现有终止路径处理。
只有正常退出且 pass 已销毁、GPU 与退休资源已排空，才由 Application 导出健康且有新增内容的缓存，
通过同目录临时文件原子替换。暖启无新增、启动或运行失败、导出或写盘失败均保留旧文件。
D3D12 对重复名称回读验证；配方不符时停止使用该库并禁止发布，不丢弃已经创建成功的 PSO。

## 暖启动只查四个已见配方

产品 Forward 实例在初始化后尝试基础非阴影 Opaque 颜色、同配方 Depth-Equal、配套 opaque
depth-normal，以及本次明确启用 TAA 时的 resolve compute。只有本次接受的上次目录记录完全相符才
向驱动发起预取，冷启不创建推测 PSO，普通帧不重复预热。各 pass 使用原有的创建路径和缓存槽；
D3D12 暖 Load 未命中交给真实首用，不额外编译。Vulkan 继续使用当前设备启用的能力，不因预热
提高最低配置。统计候选、实际尝试、成功、首次绑定使用与预热耗时；不把既有 eager sky、
tonemap 或 UI 管线计为预热收益。

## 相关合同

- [RHI](03a-rendering-rhi.md) 定义 Graphics/Compute 描述与设备边界。
- [Descriptor Bindless](03e-descriptor-bindless.md) 定义 layout 和 push constant 合同。
- [Shader 工程入口](../../../shaders/README.md) 定义 manifest、反射与离线产物。
