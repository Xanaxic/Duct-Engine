# L12: Localization (i18n)

## 职责

提供多语言支持：文本翻译、字体回退、区域格式（日期/数字/货币）、资产本地化。**设计为可选模块**——单语言项目零开销。

## 依赖

- `06-resource.md` — 本地化字符串表作为资源
- `13-runtime-ui.md` — UI 文本使用本地化 Key
- `02-core-foundation.md` — File I/O

---

## 核心概念

### String Table

```
StringTable = 资源 (.ductlang):
  locale: "zh-CN" | "en-US" | "ja-JP" | ...
  entries: map<string, LocalizedEntry>

LocalizedEntry:
  key: string (如 "ui.main_menu.start")
  value: string (翻译后文本)
  comment: string (翻译注释)
```

### 语言标识

使用 **BCP 47** 标签：`zh-CN`、`en-US`、`ja-JP`、`ko-KR`、`fr-FR`、`de-DE`...

### 回退链

```
当前语言找不到 → 回退语言 → 引擎默认 (en-US) → Key 本身
```

```
示例: 当前语言 "zh-CN"
  Lookup("ui.main_menu.start"):
    1. 查找 zh-CN StringTable → 找到"开始游戏" ✓
  
  Lookup("quest.dialog.rare_npc"):
    1. 查找 zh-CN → 未找到
    2. 查找 zh (通用中文) → 未找到
    3. 查找 en-US → "Rare NPC" (回退显示)
```

---

## 使用方式

### C++ 端

```
// 获取本地化文本
string text = Localization.Get("ui.main_menu.start");
// → "开始游戏" (zh-CN) 或 "Start Game" (en-US)

// 带参数格式化
string text = Localization.Get("combat.damage_dealt", { {"amount", "42"} });
// → "造成了 42 点伤害" (zh-CN) 或 "Dealt 42 damage" (en-US)
```

### Lua 端

```lua
local text = Loc.Get("ui.main_menu.start")
local damage = Loc.Format("combat.damage_dealt", {amount = 42})
```

### UI 绑定

声明式绑定，自动更新：

```
Text Widget:
  textKey: "ui.main_menu.start"   // 替代硬编码文本
  // 切换语言时自动刷新
```

---

## 字符串表格式

### TOML 格式（人类可编辑）

```toml
# zh-CN.ductlang
[ui.main_menu]
start = "开始游戏"
continue = "继续"
settings = "设置"
quit = "退出"

[ui.hud]
health = "生命"
mana = "法力"

[combat]
damage_dealt = "造成了 {amount} 点伤害"
damage_taken = "受到了 {amount} 点伤害"
```

### CSV 格式（方便翻译工具）

```csv
Key,en-US,zh-CN,ja-JP
ui.main_menu.start,Start Game,开始游戏,スタート
ui.main_menu.quit,Quit,退出,終了
```

引擎同时支持两种导入格式。

---

## 字体回退

不同语言需要不同字体：

```
Locale Font Mapping:
  zh-CN: "NotoSansSC-Regular.otf"
  ja-JP: "NotoSansJP-Regular.otf"
  ko-KR: "NotoSansKR-Regular.otf"
  en-US: "Roboto-Regular.ttf"
```

运行时切换语言 → 重新加载对应字体图集。

---

## 区域格式

| 格式 | en-US | zh-CN |
|------|-------|-------|
| 数字 | 1,234.56 | 1,234.56 |
| 日期 | 04/24/2026 | 2026-04-24 |
| 时间 | 2:30 PM | 14:30 |
| 货币 | $1,234.56 | ¥1,234.56 |

使用 **ICU** 或操作系统 API 格式化（非关键路径，可先简化为手动格式化）。

---

## 资产本地化

某些资产需要按语言替换：

```
Asset Localization:
  en-US: "textures/signs/exit_en.png"
  zh-CN: "textures/signs/exit_zh.png"
  ja-JP: "textures/signs/exit_ja.png"
```

资源加载时自动选择对应 locale 的变体。

---

## API 总结

```
Localization:
  Init(locale)
  SetLocale(locale)                    // 运行时切换语言
  Get(key) → string                    // 简单查询
  Format(key, params) → string         // 带参数
  HasKey(key) → bool
  GetLocales() → string[]              // 已加载的语言列表
  AddStringTable(table)                // 动态添加（Mod、DLC）
```

---

## 本地化工作流

```
开发流程:
  1. 代码/UI 中写 Key (不用硬编码文本)
  2. 导出所有 Key 到 CSV
  3. 翻译人员填写 CSV
  4. 导入 CSV → 编译为 .ductlang
  5. Cook → 打包到 Bundle
  6. 游戏启动时加载对应 .ductlang
```

**导出工具**：CLI 工具扫描项目所有 Key 引用 → 生成待翻译 CSV。

---

## 设计决策

| 决策 | 理由 |
|------|------|
| Key-based 而非直接文本 | 解耦文本内容、支持翻译工具链 |
| BCP 47 语言标签 | 国际标准 |
| 回退链 | 缺失翻译时优雅降级 |
| TOML + CSV 双格式 | TOML 可读好编辑，CSV 适合翻译软件 |
| 字体回退独立于字符串 | 不同语言字体独立管理 |

---

## 被依赖

- `13-runtime-ui.md` — UI 文本使用 Localization
- `10-scripting.md` — 脚本访问本地化
- `11-editor.md` — 编辑器本地化预览
