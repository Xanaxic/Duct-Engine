---
id: texture-codec
layer: 4
title: Texture Codec
status: v0
path: tools/texture_codec/
group: tooling
cmake_targets: [duct_texture_codec]
depends_on: [core, resource]
standards:
  layer-discipline: implements
  result-error-handling: implements
  stable-guid-identity: n/a
  versioned-persistent-format: n/a
  components-pure-data: n/a
---

# Texture Codec

`duct_texture_codec` 是离线 BC 编码和编辑器 CPU 解码的唯一入口，不属于 engine。
材质导入由 `BuildSidecarOutputs` 调用，Asset Browser 的 `LoadTextureThumbnail` 在现有
后台准备任务中解码后沿原缩放和缓存路径处理；GPU fixture 同样调用此模块。
环境 importer 的 `CompressEnvironment` 复用此入口编码 BC6H；反射发布后续也复用，不能另包一套 SDK。
engine 不依赖本模块。

`EncodeImage` 每次处理一面/一层，接收紧密排列的现有 TextureFormat 字节或线性 RGBA float，
返回 BC 块字节。`DecodeImage` 返回线性 RGBA float，sRGB 转线性包含在解码内；不解释法线语义。
输入是同步借用，返回值独立拥有像素；没有 registry、跨帧状态、隐含线程池或 GPU API。
调用方保留 shared jobs 分派、取消和产物发布职责。CPU API 失败返回带 HRESULT 的 Result。

DirectXTex 固定为 2026-05-07，仅本模块 `.cpp` 包含和调用 SDK；公共头仅用 Duct/标准库类型。
profile 为 BC7 QUICK（UNorm / sRGB），其余格式 CPU DEFAULT quality、alpha threshold 0.5、串行 SDK 调用，不启用
`TEX_COMPRESS_PARALLEL`。`kEncoderProfile` 由 importer 加入 artifact profile；修改编码参数必须
改变该身份。块布局使用 resource 的格式定义，不维护第二份块尺寸表。
