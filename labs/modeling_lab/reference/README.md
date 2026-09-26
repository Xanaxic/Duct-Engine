# reference/ — R2 外观的逐字抽取（唯一的视觉真相）

从 `../prototype/duct_modeling_r2.html` 机械抽取，**没有任何修改**（只加了换行）。
R3 起的所有原型，外观以这里为准，不许重画、不许简化。

| 文件 | 内容 | 用法 |
|---|---|---|
| `r2-icons.js` | R2 全部 97 个图标（`export const ICONS`），24×24 描边 SVG 内层标记 | 原样复制为 `r3/src/icons.js` |
| `r2-style.css` | R2 完整样式表 | 按区域拆进 `r3/style/*.css`，**数值不改** |
| `r2-shell.html` | R2 `<body>` 静态外壳标记（logo 已省略，部分区域运行时由 JS 填充） | 按同样 DOM 层级与 class 重写 `r3/index.html` |
| `duct-logo.png` | 标题栏 logo | 放到 `r3/assets/duct-logo.png`，用 `<img src>` 引用 |

## R2 的图标用法（照做）

```js
// 启动时把全部图标注册成 <symbol>：
document.querySelector('#icon-defs').innerHTML =
  Object.entries(ICONS).map(([k, v]) => `<symbol id="i-${k}" viewBox="0 0 24 24">${v}</symbol>`).join('');
// 使用：
const icon = (name, cls = '') => `<svg class="icon ${cls}" viewBox="0 0 24 24" aria-hidden="true"><use href="#i-${name}"></use></svg>`;
// 静态 HTML 里写 <span data-icon="gear"></span>，启动时替换为 icon('gear')。
```

工具按钮的图标名 = 工具 id（`block` `cylinder` `wedge` `stairs` `arch` `hollow` `clip` `opening` `extrude` `inset`
`bevel` `loopcut` `spin` `bridge` `sew` `merge` `loop` `ring` `linked` `grow` `shrink` `delete` `dissolve`）。
工具按钮结构（R2 原样）：

```html
<button class="tool" data-tool="bevel"><span class="key-tag">⌃ B</span><svg class="icon">…</svg><span class="tool-name">Bevel</span></button>
```
