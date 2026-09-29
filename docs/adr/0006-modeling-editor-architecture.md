# 0006 建模编辑器架构：存储、几何层级与地基顺序

## Status

proposed（三项决定已由维护者同意；图中其余待决项未定）

> **目标架构图**（目标态，不是当前实现）：
> [01 分层与数据流](../reference/modeling-editor/duct-modeling-layers-dataflow.svg) ·
> [02 模式、动词、打断与撤销](../reference/modeling-editor/duct-modeling-interaction.svg) ·
> [03 资产、切片、路线与待决](../reference/modeling-editor/duct-modeling-assets-roadmap.svg) ·
> [04 可编辑网格内部](../reference/modeling-editor/duct-modeling-mesh-internals.svg) ·
> [05 时序、持久化、界面与验证](../reference/modeling-editor/duct-modeling-timing-persistence-ui.svg)

## Context

ADR-0005 选定了几何库（PMP、earcut、CDT 等），但没有规定可编辑网格存在哪、几何代码放在哪一层。
2026-09-28 按源码核实的现状：

- 9 个选定库均未进入 `vcpkg.json`；仓库没有 `engine/geometry`，也没有半边网格代码。
- 场景文件是二进制 `SCN0` v6；组件记录是反射 `BinaryWriter` 文档，反射属性没有字节数组类型。
  场景版本不符直接拒绝；组件版本不符时记录原样进 `UnknownComponentStore`。
- 当前所有场景都是测试内容，没有需要保留的用户数据。
- 现有编辑器本身有几处缺陷，与建模无关也会暴露：保存路径不取消进行中的交互（弹窗路径已调用
  `NotifyModalOpening`）、视口拾取自写一份网格解析（渲染与包围盒已共用 `FindLoadedMeshResource`）、
  场景打开不加载资源、`SceneRenderer` 所有子网格共用一个 `materialRef`、反射不支持数组属性、
  重导入后常驻层没有失效入口。

## Decision

1. **存储：默认内嵌，可转为资产。** `EditableMesh` 数据默认序列化在场景组件里；以后“转为资产”
   使用同一数据格式写成独立文件。组件二进制数据通过给反射序列化增加字节数组属性类型承载，
   不为单个组件另开自定义 payload 格式。
2. **几何层级：`engine/geometry` 放 L3，只依赖 core。** 它只收发自有网格类型，不认识 ECS、
   Resource、Scene；到 `MeshResource` 的转换放在 scene/resource 一侧。第三方几何库头文件用
   `check_include_boundaries.py` 限定在 `engine/geometry` 内部。目录在建模开工时建立，现在只登记决定。
3. **持久格式：不兼容、不迁移。** 格式变化直接升版本号；旧文件不迁移、不保留兼容读取。
   仓库里没有需要重新生成的场景夹具（测试场景都在测试代码里现场构造）。
4. **地基顺序：先修现有编辑器，建模专用能力随 M0 引入。**
   - 地基阶段（有现有消费者），已于 2026-09-29 全部完成：
     1. 所有保存入口先取消进行中的交互；
     2. 视口拾取改用共享网格解析；
     3. 场景打开加载、关闭释放场景引用的资源；
     4. 反射支持数组属性（先只支持资源引用元素），`MeshRenderer` 按材质槽多材质（直接升组件版本），
        拖放放置支持多材质模型；
     5. 重导入后网格刷新与 GPU 记录失效（重导入换绑，见 ADR-0004 §7 修订）。
   - 随 M0 引入（届时才有消费者）：反射字节数组（在第 4 项的数组类型上加 `Uint8` 元素）、`engine/geometry` + PMP/earcut、
     运行时 mesh 注册与替换、子元素选择与拾取、视口点/线绘制、工具接口扩展、撤销字节预算。

## Consequences

- 正面：保存只写一个文件；撤销只管组件数据；M0 不依赖资产链路；geometry 可纯单测，
  运行时/cook 以后都能调用；不写迁移代码。
- 负面：`MeshRenderer` 升版本后，旧场景里的 `MeshRenderer` 记录作为未知组件原样保留（`LoadReport` 报告），
  实体不再渲染，需要重新放置。
- 其余待决项见图 03（15 项，其中 12 已由本 ADR 决定）。

## Related standards & modules

- standards: layer-discipline, components-pure-data, versioned-persistent-format
- modules: scene, resource, serialization, scene-renderer, editor-app (future geometry module)
