#labs / — Duct Engine 实验沙盒

> 这里是 * * 沙盒 **,
    不是产品面。规则与 `engine /` / `editor - app /` / `runtime - app /` 不同。 >
        写代码前先读本文件 + 仓库根 `AGENTS.md` 的「labs /
                                 沙盒规则」一节。

                                 ##labs /
                                 是什么

`labs /` 装的是 * * 隔离的实验性可执行程序 **,
    用来在接进产品面之前,
    先把某个引擎子系统的某一块做对、看明白、测过。

        每个 lab 是一个独立的 `add_executable` target,
    有自己的 `main()`、自己的窗口 / 帧循环,
    只链接它要验证的那层引擎库 :

    |
    Lab | 目的 | 依赖 | | -- -- -| -- -- --| -- -- --| | `ui_lab` |
    多窗口 UI certification workspace，把 theme / widget / 按钮 / 图标
        / editor workflow fixture 在隔离环境里做对、测过
    | `engine / ui/*`(+ platform/rhi/application 装配所需) |
| `native_chrome_lab` | 真实 OS/native window chrome 验证：NativeDecorated / CustomEditorChrome、hit-test、窗口命令、dirty close guard 和 DPI diagnostics | `engine/application` + `engine/platform` + `engine/ui/editor_framework` / `editor_widgets` |
| `rendering_lab` | 隔离验证渲染管线地基；当前有 app shell + Clear/PBR/Grid screen registry，PBR/Grid 尚未毕业为真实 GPU 管线 | `engine/application` + `engine/rendering/rhi/frame_graph` 装配所需 |

labs 在概念上是 `editor-app` / `runtime-app` 的**兄弟**(都是 app:有 main + 窗口 + 帧循环),
但目的是实验而非发布,所以单独成顶层目录、默认不参与构建。

`ui_lab` 采用 ImGui demo 风格的独立窗口工作台：Control 窗口负责开关/重置布局与
runtime-only certification 状态，Workspace 窗口提供 Project Manager / Editor Workspace /
Window Chrome 三条产品工作流 fixture，Icon/Button/Toolbar/Panel Shell/Viewport Chrome/Dialog and
Feedback/DGUI Quality Matrix 与 Theme/DGUI Foundation 各自独立显示，Diagnostics 窗口集中暴露
runtime/widget/workspace 错误并支持只看 failing/warn matrix。它用于 UI 类型认证，不作为产品
editor 的一部分。Icon Gallery 使用
[docs/engineering/ui-icon-asset-standards.md](../docs/engineering/ui-icon-asset-standards.md)
作为资产验收口径；toolbar glyph、asset icon 和 brand icon 必须分开验证。

`ui_lab/workspace/` 是 lab-only 工作流 harness：它有自己的 fixture 状态、手工 gate checklist
和 action recorder，可注册替换 Project Manager / Editor Workspace / Window Chrome / viewport /
diagnostics surface。它只能验证产品工作流和 UI 交互形状；任何要进入产品的 widget、controller
或窗口 chrome 逻辑必须先毕业到 `engine/` 或对应产品 app owner，不能从产品代码 include
`labs/**`。

## 三条硬规则(由 `tools/check_include_boundaries.py` 强制,违反则 CI 红)

1. **labs 只能向下依赖 `engine/`。** 不许 include 任何生产 app
   (`editor-app/`、`runtime-app/`)。lab 验证的是引擎库,不是产品胶水。
2. **没有任何生产代码可以依赖 labs。** `engine/`、`editor-app/`、`runtime-app/`、`tests/`
   一律禁止 include `labs/**`。这条保证 labs 永远是「叶子」——删掉任何一个 lab,谁都不疼。
3. **要进产品的组件,必须先「毕业」回 `engine/`。** 在 lab 里试出来的 widget / 工具,
   成型后迁进对应的引擎库(如 `engine/ui/editor_widgets`)并配单测,再由产品面消费。
   lab 里的代码**不是**最终交付物,产品面**不会**直接拿 lab 里的实现。

## 与生产面不同的尺度

- lab 里**允许快速试错**:写死常量、临时布局、demo 代码都可以,因为边界规则保证它污染不到生产。
- 但 lab 仍遵守仓库的**基本规则**:`duct::` 命名、`Result<T>` 错误处理、不引入反向依赖、
  `.clang-format`。沙盒宽松的是「完成度」,不是「卫生」。

## 构建

默认**不构建**(`option(DUCT_BUILD_LABS OFF)`),不拖慢生产 + 测试流程。需要时显式开启:

```powershell
.\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg -DDUCT_BUILD_LABS=ON
.\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg --target ui_lab
.\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg --target native_chrome_lab
.\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg --target rendering_lab
```

注意:`check_include_boundaries.py` 扫描全仓、与构建开关无关——即使 labs 没被编译,
上面三条边界规则照样在 CI 里强制。
