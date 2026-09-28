# 0005 建模工具的几何库选型

## Status

accepted（选型已定；尚未引入代码。引入时机见「落地顺序」）

## Context

`labs/modeling_lab/studio/` 原型验证了关卡建模工具的交互与产品形态（Hammer 空间观 + Blender 动词语法，
见 `labs/modeling_lab/DECISIONS.md`）。原型里的几何算法全部是手写的 JS，只求"能用"。
维护者明确：原型只验证交互；算法层要在 Duct 引擎里用成熟方案重做。Duct 计划开源。

本 ADR 回答两个问题：哪些几何能力直接用现成库；哪些必须自研（没有可用的现成库）。

选型约束：
- 协议必须允许闭源分发和商用，且不传染引擎：MIT / BSD / Apache-2.0 / ISC / Zlib 可以直接用；
  MPL-2.0 可以用（只要求被修改的那几个文件开源）；**GPL / LGPL 不用**（只能参考思路，不能拷贝代码）。
- vcpkg 有官方 port（Duct 用 vcpkg 管依赖）。
- C++17 或更新，Windows / MSVC 可编译，活跃维护。

版本与协议于 2026-09-28 按 vcpkg 官方 registry（`microsoft/vcpkg` master 分支 `ports/*/vcpkg.json`）
和上游 LICENSE 文件核实。

## Decision

### 直接使用的库

| 能力 | 库 | vcpkg port | 版本 | 协议 | 用在哪 |
|---|---|---|---|---|---|
| 可编辑多边形网格（半边结构，n-gon） | **PMP Library** | `pmp-library` | 3.0.0 | MIT | 编辑网格的源数据结构（D50）。所有建模动词建在它上面 |
| 布尔 / 切割 / Carve | **Manifold** | `manifold` | 3.3.2 | Apache-2.0 | Clip、Hammer 式 Carve、Hollow 的通用版；保证输出封闭流形 |
| 构建时三角化 | **earcut.hpp** | `earcut-hpp` | 2.2.4 | ISC | 编辑网格 → 渲染网格；带洞多边形（开了门的墙），确定性（D52） |
| 约束三角化（需要时） | **CDT** | `cdt` | 1.4.4 | MPL-2.0 | 地形 / 需要约束边的三角化；earcut 不够时再引入 |
| UV 展开、光照贴图 UV | **xatlas** | `xatlas` | 2023-10-25 | MIT | Lightmap UV、自动展开 |
| 减面、LOD、顶点缓存 / overdraw 优化 | **meshoptimizer** | `meshoptimizer` | 0.25 | MIT | Cook / 构建管线 |
| 凸分解（物理碰撞） | **V-HACD** | `v-hacd` | 4.1.0 | BSD-3-Clause | 由关卡网格生成凸碰撞体 |
| 细分曲面（以后要的话） | **OpenSubdiv** | `opensubdiv` | 3.6.1 | Apache-2.0（Pixar 修订版） | 暂不引入，列为备选 |

备选（不作为首选）：
- **OpenMesh**（`openmesh` 11.0.0，BSD-3-Clause）：与 PMP 同类，更老牌。选 PMP 是因为 API 更现代、
  体积小、自带常用算法（平滑、细分、重网格化）。如果 PMP 在 n-gon 编辑上遇到硬伤，OpenMesh 是替补。

### 不用的库

| 库 | 原因 |
|---|---|
| **CGAL** | 算法最全，但大部分包是 GPL（商用需付费授权） |
| **libigl** | 协议是 MPL-2.0（可用），但它是面向三角网格的研究工具箱，不适合做 n-gon 编辑数据结构；个别算法可按需参考 |
| **geogram** | BSD-3，但偏向网格生成与重网格化，和本需求重叠小 |
| **CoACD** | 协议是 MIT，但依赖较重；V-HACD 够用 |
| **Blender BMesh** | GPL。只参考算法思路（倒角、bridge、环切做得最好），不拷贝代码 |
| **Unity ProBuilder** | Unity Companion License，只能在 Unity 里用。最值得参考产品形态（同类：引擎内关卡建模） |

### 必须自研的部分

编辑器层的建模动词**没有**成熟的独立库，所有同类产品（Blender、ProBuilder、Maya、Hammer）都是自己实现的。
在 PMP 的半边结构上，工作量估计如下：

| 功能 | 难度 | 说明 |
|---|---|---|
| 循环选、环选、扩选 / 缩选、选相连 | 低 | 半边上各几十行 |
| 挤出、内插、环切、Bridge、Merge、Weld、Dissolve、Fill、Spin、Sew | 中 | 每个一两百行；难点在边界情况（非流形、n-gon、开放边界），不在数学 |
| Knife（沿视线切任意多边形并吸附） | 中高 | |
| **Bevel** | **高** | Blender 的实现有几千行。先做"只支持被两个面共用的边 + 简单补角"的够用版 |
| Hotspot 匹配 | 低 | 纯规则；数据由美术的 trim sheet 定义 |
| 地形雕刻笔刷 | 低 | 与网格结构无关 |

原型 `labs/modeling_lab/studio/src/geo/` 的 JS 实现可作为行为参考（交互、边界情况），但不移植代码。

## 落地顺序

1. 编辑网格数据层：PMP Library + 自研的撤销快照、选区、校验（D51）。
2. 构建管线：earcut.hpp 三角化 → meshoptimizer → xatlas（lightmap UV）→ V-HACD（碰撞）。
3. 布尔与切割：Manifold（Clip、Carve）。
4. 自研动词：按原型验证过的优先级依次实现，Bevel 放在最后。

每个库引入时单独提交：加 vcpkg 依赖、写 CMake target、加一个最小冒烟测试。版本号在 `vcpkg.json` 中固定。

## Consequences

- 编辑数据与渲染数据分离：PMP 网格是唯一可编辑的源数据，三角网格每次都重新生成（D50、D54）。
- 布尔统一交给 Manifold，不自己写 CSG。
- 协议审查：每引入一个库，都要在 `THIRD_PARTY_NOTICES`（引入第一个库时新建）登记名称、版本、协议和上游地址。
- 未来如果需要 GPL 库的能力，必须重新发起 ADR，不能直接引入。

## Related standards & modules

- standards: layer-discipline, versioned-persistent-format
- modules: resource, editor-app (future modeling module)
- evidence: `labs/modeling_lab/studio/`（交互原型）、`labs/modeling_lab/DECISIONS.md`（D50–D56 网格合法性）
