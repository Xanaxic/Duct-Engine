---
id: localization
layer: 12
title: Localization
status: planned
group: infrastructure
cmake_targets: []
depends_on: [resource, runtime-ui]
standards:
  layer-discipline: implements
  result-error-handling: implements
  stable-guid-identity: n/a
  versioned-persistent-format: n/a
  components-pure-data: n/a
---

# L12: Localization (i18n)

## 职责

提供多语言支持：文本翻译、字体回退、区域格式（日期/数字/货币）、资产本地化。**设计为可选模块**——单语言项目零开销。

本地化不只是"翻译文字"——它是横跨字符串管理、字体渲染、文本排版、翻译工具链、构建管线的横切关注点。一个合格的本地化系统需要同时处理语言学复杂度（复数规则、语法性别、上下文依赖）、排版差异（双向文本、垂直书写、连字）、以及工程效率（热重载、伪本地化、翻译记忆库集成）。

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

BCP 47 标签由以下组件构成：`language[-script][-region][-variant]`。引擎内部解析标签为结构化数据：

```
BCP47Tag:
  language: string       // ISO 639-1/2, 如 "zh", "en", "ja"
  script: string?        // ISO 15924, 如 "Hans", "Hant"
  region: string?        // ISO 3166-1, 如 "CN", "US", "JP"
  variant: string?       // 子变体, 如 "pinyin"

// 解析示例
"zh-Hans-CN" → { language="zh", script="Hans", region="CN" }
"en-US"      → { language="en", region="US" }
"ja-JP"      → { language="ja", region="JP" }
```

**语言标签匹配规则**（RFC 4647 Lookup 算法）：
1. 精确匹配：`zh-Hans-CN` vs `zh-Hans-CN`
2. 前缀匹配：`zh-Hans-CN` → `zh-Hans` → `zh`
3. 回退到引擎默认语言（`en-US`）
4. 最终回退：返回 Key 本身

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

**回退链的完整优先级**：

```
Lookup 优先级（从高到低）:
  1. 当前 locale 精确匹配 (zh-Hans-CN)
  2. 当前 locale 前缀匹配 (zh-Hans)
  3. 当前 locale 语言匹配 (zh)
  4. 显式配置的回退 locale (如 zh-TW → zh-Hans 回退)
  5. 引擎默认 en-US
  6. 返回原始 Key（如 "quest.dialog.rare_npc"）

回退链配置（engine.toml）:
  [localization]
  default_locale = "en-US"
  fallback_chain = [
    "zh-Hans-CN",   # 项目源语言
    "en-US",        # 最终回退
  ]
```

### String Key Convention（字符串 Key 约定）

字符串 Key 是本地化系统的骨干——混乱的 Key 命名会导致翻译人员困惑、重复翻译和难以维护。

#### 层级 Key 命名

采用点分隔的层级命名，反映 UI 结构或功能归属：

```
Key 命名规则:
  <section>.<subsection>.<element>[.<detail>]

合法示例:
  ui.main_menu.start                  // UI → 主菜单 → 开始
  ui.main_menu.settings               // UI → 主菜单 → 设置
  ui.hud.health.label                 // UI → HUD → 生命 → 标签
  ui.hud.mana.label                   // UI → HUD → 法力 → 标签
  combat.damage_dealt                 // 战斗 → 造成的伤害
  combat.damage_taken                 // 战斗 → 受到的伤害
  quest.m01.intro.title               // 任务 → 主线01 → 开场 → 标题
  quest.m01.intro.description         // 任务 → 主线01 → 开场 → 描述
  dialog.npc_blacksmith.greeting_01   // 对话 → NPC铁匠 → 问候语1
  item.potion_health.name             // 物品 → 生命药水 → 名称
  item.potion_health.description      // 物品 → 生命药水 → 描述

非法示例:
  start_game                          // 无层级，无法判断归属
  UI_MainMenu_Start                   // 禁止 PascalCase
  ui.mainMenu.start                   // 禁止 camelCase
  ui.main_menu.1                      // 禁止数字作为段名
```

**Key 段名规范**：
- 全部小写，单词用下划线分隔（`snake_case`）
- 每个段有意义，避免缩写（用 `settings` 不是 `set`）
- 最大深度：5 层
- 最大总长度：128 字符

#### Key 自动唯一性

Cook 阶段自动检测重名 Key，构建失败：

```
Key 唯一性检测（Cook 阶段）:
  1. 收集所有 .ductlang 文件中的全部 Key
  2. 构建 keySet: HashSet<string>
  3. 若发现重复 Key：
     Error: Duplicate localization key detected:
       "ui.main_menu.start" defined in:
         - assets/lang/en-US/strings.ductlang:42
         - assets/lang/en-US/dlc_01.ductlang:15
     Cook 失败
  4. 允许同一 Key 在不同 locale 的文件中出现（分别存储各语言翻译）
     检测仅在同 locale 内或全局 namespace 冲突时触发
```

#### Key 废弃管理

当代码中不再使用某个 Key 时，不应立即删除翻译，而是在一段时间后清理：

```
Key 生命周期:
  [Active]        → Key 在代码中被引用，翻译有效
  [Deprecated]    → Key 不再被代码引用，但翻译保留（可恢复）
  [Removed]       → Key 从所有 .ductlang 中删除

废弃流程:
  1. 代码中移除 Key 引用时，在 .ductlang 中标记 [deprecated]:
     [combat.old_skill_name]
     deprecated = true
     deprecated_since = "2026-04-27"
     value = "旧技能名"

  2. Cook 阶段对 deprecated Key 发出警告（非错误）

  3. 超过弃用宽限期（默认 90 天）后，通过 tools/key_cleaner
     自动移除 deprecated Key

  4. 若在宽限期内重新引用 deprecated Key → 自动恢复为 Active

配置（engine.toml）:
  [localization]
  key_deprecation_grace_days = 90
  key_cleaner_enabled = true
```

#### Key 迁移与重命名

当重构导致 Key 名称变化时，提供迁移机制避免翻译丢失：

```
迁移规则文件（key_migrations.toml）:
  [[migration]]
  old_key = "ui.old_menu.start_game"
  new_key = "ui.main_menu.start"
  migrated_at = "2026-04-27"
  reason = "Menu restructure in UI overhaul"

  [[migration]]
  old_key = "combat.damage"
  new_key = "combat.damage_dealt"
  migrated_at = "2026-04-27"

迁移执行（Cook 阶段）:
  1. 读取 key_migrations.toml
  2. 对于每个迁移规则:
     a. 在所有 locale 的 .ductlang 中查找 old_key
     b. 若找到 → 将翻译值复制到 new_key
     c. 标记 old_key 为 deprecated
  3. 若 old_key 无对应翻译 → 跳过（新 locale 可能没有旧 Key 翻译）
  4. 报告迁移摘要:
     Migrated 2 keys across 5 locales:
       "ui.old_menu.start_game" → "ui.main_menu.start" (5/5 locales)
       "combat.damage" → "combat.damage_dealt" (3/5 locales, missing: ja-JP, ko-KR)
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

## Plural Rules（复数规则）

不同语言有不同的复数形式。英语只有单数/复数（1 file, 2 files），但阿拉伯语有 6 种复数形式，俄语有 4 种。硬编码 "N items" 无法覆盖这些语言。

### CLDR 复数规则系统

引擎基于 Unicode CLDR（Common Locale Data Repository）的复数规则实现：

```
CLDR 复数类别（Universal）:
  zero    — 零个（如阿拉伯语 0）
  one     — 单个（如英语 1、俄语 1/21/31...）
  two     — 两个（如阿拉伯语 2、斯洛文尼亚语 2/102...）
  few     — 少数几个（如俄语 2-4/22-24...、阿拉伯语 3-10/103-110...）
  many    — 许多（如阿拉伯语 11-99/111-199...）
  other   — 其他（所有语言的 fallback，必须提供）

各语言的复数规则映射:
  英语 (en):
    one:   n == 1
    other: 所有其他

  俄语 (ru):
    one:   n % 10 == 1 && n % 100 != 11
    few:   n % 10 in [2,3,4] && n % 100 not in [12,13,14]
    many:  n % 10 == 0 || n % 10 in [5,6,7,8,9] || n % 100 in [11,12,13,14]
    other: (不会触发，但作为 fallback 存在)

  阿拉伯语 (ar):
    zero:  n == 0
    one:   n == 1
    two:   n == 2
    few:   n % 100 in [3..10]
    many:  n % 100 in [11..99]
    other: n % 100 in [100..102, 200..202, 300..302, ...]

  中文 (zh):
    other: 所有情况（中文只有一种形式）

  日语 (ja):
    other: 所有情况（日语只有一种形式）

  韩语 (ko):
    other: 所有情况（韩语只有一种形式）
```

### 复数感知的字符串格式

.ductlang 文件中使用 ICU MessageFormat 语法定义复数形式：

```toml
# en-US.ductlang
[inventory]
# 简单复数: 使用 CLDR plural categories
item_count = "{count, plural, one {# item} other {# items}}"
# count=1 → "1 item", count=5 → "5 items"

# 复杂复数: 匹配多个 category
arrow_count = "{count, plural, one {# arrow} other {# arrows}}"

# 俄语翻译需要 3 种形式
[inventory]
item_count = "{count, plural, one {# предмет} few {# предмета} many {# предметов} other {# предметов}}"

# 阿拉伯语需要 6 种形式
[inventory]
item_count = "{count, plural, zero {لا عناصر} one {عنصر #} two {عنصران} few {# عناصر} many {# عنصرًا} other {# عنصر}}"
```

**C++ 使用 API**：

```cpp
// 简单获取带复数字符串
auto text = Localization.FormatPlural("inventory.item_count", 1);
// en-US: "1 item"
// ru: "1 предмет"

auto text = Localization.FormatPlural("inventory.item_count", 5);
// en-US: "5 items"
// ru: "5 предметов"

// 支持多个复数变量
auto text = Localization.FormatPlural("combat.result",
    {{"ally_count", 3}, {"enemy_count", 5}});
```

### 复数规则定义文件

引擎从 CLDR 提取复数规则，编译为紧凑的二进制格式：

```
PluralRules (per-locale):
  rules: PluralRule[]
  
  PluralRule:
    category: PluralCategory   // zero/one/two/few/many/other
    condition: string          // JavaScript-like 表达式，编译为字节码
    examples: int[]            // 满足此规则的示例数（用于测试）

复数规则字节码指令集（简单栈机）:
  PUSH_N     // 将 n 压栈
  PUSH_C <c> // 将常量 c 压栈
  MOD        // a % b
  EQ / NEQ / LT / GT / LTE / GTE
  AND / OR / NOT
  IN_RANGE <lo> <hi>  // a in [lo, hi]
  JMP_IF <offset>     // 条件跳转
  RETURN <category>   // 返回复数类别
```

### 测试复数规则

每个 locale 的复数规则需要验证：

```
复数规则测试数据（来自 CLDR）:
  locale: "ru"
  test_cases:
    - numbers: [1, 21, 31, 41, 51, 61]
      expected: one
    - numbers: [2, 3, 4, 22, 23, 24]
      expected: few
    - numbers: [0, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 25]
      expected: many

// 单元测试
TEST_CASE("PluralRules Russian") {
    auto& rules = PluralRules::Get("ru");
    CHECK(rules.Evaluate(1) == PluralCategory::One);
    CHECK(rules.Evaluate(2) == PluralCategory::Few);
    CHECK(rules.Evaluate(5) == PluralCategory::Many);
    CHECK(rules.Evaluate(21) == PluralCategory::One);
    CHECK(rules.Evaluate(22) == PluralCategory::Few);
}
```

---

## Gender & Context（性别与上下文）

某些语言的翻译依赖于语法性别或使用上下文，同一源字符串可能需要多种翻译。

### 语法性别

法语、德语、俄语等语言中，形容词和动词形式随主语性别变化：

```
场景: NPC 对玩家说话
  英语: "You are wounded" (性别无关)
  法语: 
    对男性玩家: "Vous êtes blessé"
    对女性玩家: "Vous êtes blessée"
  阿拉伯语:
    对男性玩家: "أنت مصاب"
    对女性玩家: "أنت مصابة"
```

**解决方案：性别参数化**

```toml
# en-US.ductlang
[combat]
status_wounded = "{gender, select, male {You are wounded} female {You are wounded} other {You are wounded}}"

# fr-FR.ductlang
[combat]
status_wounded = "{gender, select, male {Vous êtes blessé} female {Vous êtes blessée} other {Vous êtes blessé(e)}}"

# ar-SA.ductlang
[combat]
status_wounded = "{gender, select, male {أنت مصاب} female {أنت مصابة} other {أنت مصاب/مصابة}}"
```

```cpp
// C++ 调用
Gender playerGender = PlayerProfile::GetGender(); // male / female / other
auto text = Localization.Format("combat.status_wounded",
    {{"gender", GenderToString(playerGender)}});
```

**性别参数来源**：
- 玩家档案设置（由玩家自行选择）
- NPC 数据（预设角色性别）
- 脚本逻辑（对话系统根据说话者性别选择）

### 上下文依赖翻译

同一英文单词在不同上下文中需要不同翻译：

```
示例: 英文 "Open"
  - UI 按钮 "Open File" → 中文: "打开文件"
  - 门的状态 "The door is open" → 中文: "门是开着的"
  - 营业状态 "We are open" → 中文: "营业中"
```

**解决方案：上下文标注**

```toml
# zh-CN.ductlang
[ui.file_dialog]
open = "打开"                          # 动作
open_context = "button_action"          # 上下文标注

[door.state]
is_open = "开着的"                      # 状态
is_open_context = "adjective_state"     # 上下文标注

[shop.sign]
open = "营业中"                         # 商业状态
open_context = "business_status"        # 上下文标注
```

上下文标签定义了一套标准化的语义上下文（类似 CLDR 的 `context` 字段）：

```
标准上下文标签:
  button_action        // 按钮动作文本
  label_noun           // 标签/名词
  adjective_state      // 形容词状态
  verb_infinitive      // 动词不定式
  menu_item            // 菜单项
  dialog_npc_speak     // NPC 对话
  tooltip_description  // 工具提示描述
  notification_title   // 通知标题
  notification_body    // 通知正文
  error_message        // 错误消息
```

### 避免字符串表膨胀

每增加一种性别/上下文组合，字符串表可能指数增长。设计约束：

```
约束规则:
  1. 仅当目标语言需要时才提供性别变体
     - 中文、日语不需要（语法无性别）→ 不产生额外条目
     - 英语通常不需要 → 仅保留 one/other 复数 + select other 性别
  
  2. 默认使用 "other" 作为中性回退
     - 所有 select 必须有 other 分支
     - other 在不知道性别的场景下作为默认值

  3. context 标签仅作为翻译提示，不改变 Key
     - 翻译人员根据 context 选择合适译文
     - 运行时查询不涉及 context 匹配
     - context 不消费字符串表索引空间

  4. 统计影响
     - 典型 RPG 项目的性别敏感翻译 ≤ 5%（对话系统最多）
     - UI 文本绝大部分性别无关
     - 总体字符串表增长 < 10%
```

---

## ICU Integration（ICU 集成）

ICU（International Components for Unicode）是 Unicode 联盟维护的 i18n 基础库，提供完整的日期/时间/数字/货币/消息格式化、Unicode 正规化、断行、大小写转换等功能。

### 何时用 ICU vs. 简单格式化器

| 场景 | 方案 | 理由 |
|------|------|------|
| **简单占位符** `{amount}` | 引擎内置 formatter | 无地区差异，无需 ICU |
| **消息格式化** `{count, plural, ...}` | ICU MessageFormat | 需要 CLDR 复数规则 |
| **性别选择** `{gender, select, ...}` | ICU MessageFormat | 需要 select 语法 |
| **数字显示** | ICU NumberFormat | 千分位、小数点、分组规则随 locale 变化 |
| **日期/时间显示** | ICU DateFormat | 年月日顺序、12/24 小时制、星期名、月份名 |
| **货币显示** | ICU NumberFormat (currency) | 货币符号位置、负号格式 |
| **排序/比较** | ICU Collator | 不同语言的字母序不同 |
| **Unicode 正规化** | ICU Normalizer | 字符串比较前标准化（NFC/NFD） |
| **断行** | ICU BreakIterator | 文本换行（CJK 规则与 Latin 不同） |

### ICU 数据打包

ICU 的完整数据包约 28MB（CLDR + 时区 + 字符属性）。游戏通常不需要全部数据：

```
ICU 数据裁剪策略:

  Level 0 - Minimal (< 500KB):
    - 仅 en-US locale 数据
    - 无时区数据（使用 UTC）
    - 适用：单语言英文发布

  Level 1 - Standard (~3MB):
    - 10 种主要语言的数据（en, zh, ja, ko, fr, de, es, pt, ru, ar）
    - 完整时区数据
    - Unicode 字符属性（用于断行、大小写）

  Level 2 - Full (~15MB):
    - 所有 CLDR locale 数据
    - 完整时区历史数据
    - 适用：编辑器和开发构建

  Level 3 - ICU4C Embedded (~8MB):
    - 嵌入动态库，无外部数据文件
    - 适用：需要 ICU 但不想管理数据文件的场景

数据裁剪配置（cook_icu.toml）:
  [[icu_locale]]
  language = "zh"
  include_calendar = true
  include_number_format = true
  include_date_format = true
  include_collation = false     # 不需要排序

  [[icu_locale]]
  language = "en"
  include_calendar = true
  include_number_format = true
  include_date_format = true

  # 全局选项
  [icu_options]
  include_timezone_full = false  # 发布构建：仅 UTC 偏移，无需历史数据
  include_char_names = false     # Unicode 字符名称表，通常不需要
  data_format = "binary"         # "binary" | "assembly" | "file"
```

**Cook 阶段处理**：
1. 读取 `cook_icu.toml` 确定需要哪些 locale 的哪些功能
2. 使用 ICU 的 `genrb` / `pkgdata` 工具裁剪数据
3. 打包到 `.ductbundle` 的 `icu_data` 段
4. 引擎初始化时：`u_setDataDirectory()` 指向 bundle 内数据（或通过内存映射）

### 格式化 API 封装

引擎封装 ICU 调用为统一接口，隐藏 ICU 细节：

```cpp
namespace duct::i18n {

// 数字格式化
class NumberFormatter {
    static std::string Format(double value,
        int minFractionDigits = 0,
        int maxFractionDigits = 2);
    // en-US: "1,234.56"
    // de-DE: "1.234,56"
    // zh-CN: "1,234.56"
    
    static std::string FormatPercent(double value);
    // "75%" or "75 %" (locale-dependent spacing)
    
    static std::string FormatCurrency(double value, const char* currencyCode);
    // en-US: "$1,234.56"
    // de-DE: "1.234,56 €"
    // ja-JP: "￥1,235"
};

// 日期/时间格式化
class DateTimeFormatter {
    static std::string FormatDate(std::chrono::system_clock::time_point time,
        DateStyle style = DateStyle::Medium);
    // Short:  "4/27/26" (en-US) / "26/4/27" (en-GB)
    // Medium: "Apr 27, 2026" (en-US) / "27 Apr 2026" (en-GB)
    // Long:   "April 27, 2026"
    // Full:   "Monday, April 27, 2026"
    
    static std::string FormatTime(std::chrono::system_clock::time_point time,
        TimeStyle style = TimeStyle::Short);
    // Short:  "2:30 PM" (en-US) / "14:30" (de-DE)
    // Medium: "2:30:00 PM"
    // Long:   "2:30:00 PM GMT+8"
    
    static std::string FormatDateTime(time_point, DateStyle, TimeStyle);
    
    static std::string FormatRelativeTime(std::chrono::seconds delta);
    // en-US: "3 minutes ago", "in 5 hours"
    // zh-CN: "3分钟前", "5小时后"
};

} // namespace duct::i18n
```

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

## Font & Text Shaping（字体与文本塑形）

单纯的字体回退只能解决"显示哪个字形"的问题。对于复杂书写系统（阿拉伯语、天城文、泰文）、双向文本、以及 CJK 垂直排版，需要更深入的文本塑形管线。

### HarfBuzz 文本塑形

**HarfBuzz** 是文本塑形引擎，负责将 Unicode 文本转换为正确的字形序列和位置。它不是字体渲染器——输出的是字形 ID 和位置，后续由 FreeType 光栅化和 GPU 渲染。

```
文本渲染管线:
  1. 输入: UTF-8 字符串 + 字体 + 书写方向
  2. HarfBuzz Shape:
     - Unicode → Glyph ID 映射（通过字体 cmap 表）
     - OpenType Layout 应用（GSUB/GPOS 表）
     - 字形替换（连字、上下文替换、草书连接）
     - 字形定位（字距、标记定位、草书附着）
  3. FreeType 光栅化: Glyph ID → 位图/SDF
  4. GPU 渲染: 纹理采样 → 屏幕像素
```

```
为什么需要 HarfBuzz:

  阿拉伯语 "سلام" (Salaam) — 4 个字符:
    独立形式:   س  ل  ا  م
    (Unicode: U+0633 U+0644 U+0627 U+0645)
    
    需要塑形:
    - 每个字符根据位置选择形态:
      س (独立) → ﺳ (词首) → ﺴ (词中) → ﺲ (词尾)
    - 连字: ل + ا → لا (lam-alef ligature)
    - 结果: 4 个 Unicode 字符 → 3 个字形（因为 لا 是连字）
    
    没有 HarfBuzz: 4 个独立字符，不可读的文本
    有 HarfBuzz: 正确的连接书写形式

  天城文 "शब्द" (shabda) — 4 个字符:
    独立: श  +  ब  +  द
    塑形: श 需要与 ् (virama, U+094D) 组合形成下半形式
    没有塑形: 字符碎成独立部件
```

**HarfBuzz 集成接口**：

```cpp
namespace duct::text {

struct ShapingResult {
    std::vector<uint32_t> glyphIds;       // 字形 ID 序列
    std::vector<Vec2>     glyphPositions; // 每个字形的位置偏移
    std::vector<Vec2>     glyphAdvances;  // 每个字形的步进
    uint32_t              clusterCount;   // 原始字符簇数量
    Vec2                  totalAdvance;   // 总步进尺寸
};

class TextShaper {
    // 初始化和配置
    static Result<TextShaper> Create();
    
    // 核心塑形
    ShapingResult Shape(
        std::string_view utf8Text,
        hb_font_t* font,               // HarfBuzz 字体（从 FreeType 创建）
        hb_direction_t direction,      // LTR / RTL / TTB / BTT
        hb_script_t script,            // 书写系统（Arab / Latn / Deva / ...）
        hb_language_t language         // 语言标签
    );
    
    // 塑形 + 断行
    std::vector<ShapeLine> ShapeAndBreak(
        std::string_view utf8Text,
        hb_font_t* font,
        float maxLineWidth,
        const TextLayoutOptions& options
    );
};

} // namespace duct::text
```

### 书写系统特定的 OpenType 特性

不同书写系统需要不同的 OpenType 特性组合：

```
按书写系统的 OpenType 特性激活:

  Latin（拉丁字母）:
    kern       — 字距调整
    liga       — 标准连字 (fi, fl, ffi)
    dlig       — 自选连字 (st, ct)
    calt       — 上下文替换
    case       — 大小写敏感标点
    sups/subs  — 上标/下标

  Arabic（阿拉伯语）:
    init/medi/fina/isol — 位置形式（词首/词中/词尾/独立）
    rlig       — 必要连字 (lam-alef)
    calt       — 上下文替换
    mset       — 标记定位
    curs       — 草书附着

  CJK（中日韩）:
    vert       — 垂直书写替换
    vrt2       — 垂直书写度量
    palt       — 比例替换宽度
    vpal       — 垂直比例替换宽度
    halt       — 半宽替换
    ruby       — 注音/振假名

  Devanagari（天城文）:
    akhn       — Akhand 连字
    rphf       — Reph 形式
    blwf       — Below-base 形式
    half       — 半形式
    pres       — Pre-base 替换
    abvs       — Above-base 替换
```

**特性查询与字体能力检测**：

```cpp
// 查询字体支持的 OpenType 特性
auto features = TextShaper::GetFontFeatures(font, hb_script_t::Arabic);
// → { "init", "medi", "fina", "isol", "rlig", "calt", "curs", ... }

// 检测字体是否适合某个书写系统
bool ok = TextShaper::IsScriptSupported(font, hb_script_t::Devanagari);
// 检查: GSUB 表是否包含 Devanagari 必需的连字
```

### 双向文本 (Bidirectional Text / Bidi)

混合 LTR（英语）和 RTL（阿拉伯语/希伯来语）文本在游戏中常见——物品名称、对话、UI 标签：

```
Bidi 示例:
  "获得了 Golden Sword (سيف ذهبي) x3!"
  ↑ LTR 为主                                ↑ RTL 片段
  
  需要解决:
  1. 段落基线方向（Paragraph Direction）→ 整段以 LTR 还是 RTL 为主
  2. RTL 片段的方向隔离（Directional Isolate）→ RTL 部分独立排版
  3. 数字方向（Numbers in RTL context）→ 123 在 RTL 中仍从左到右
  4. 标点位置（Punctuation mirroring）→ RTL 中使用镜像标点
```

**引擎实现**：使用 FriBidi（轻量级，无 ICU 依赖）或 ICU BiDi 进行双向算法处理：

```
Bidi 处理流程:
  1. 输入: 混合 LTR/RTL 的 UTF-8 字符串
  2. Bidi 分析:
     - 段落方向检测（首个强方向性字符决定）
     - 隐式方向性分配（数字、中性字符）
     - 显式方向性标记解析（U+202A..U+202E / LRE/RLE/LRO/RLO/PDF）
  3. 输出: 字符级别的方向性数组
     [L, L, L, L, L, L, R, R, R, R, R, L, L, L]
  4. HarfBuzz 塑形（分 LTR 和 RTL 段独立塑形）
  5. 字形重排序（RTL 段反向排列）
  6. 合成最终字形序列

Bidi 方向性字符（Unicode 显式标记）:
  U+202A LEFT-TO-RIGHT EMBEDDING (LRE)
  U+202B RIGHT-TO-LEFT EMBEDDING (RLE)
  U+202C POP DIRECTIONAL FORMATTING (PDF)
  U+202D LEFT-TO-RIGHT OVERRIDE (LRO)
  U+202E RIGHT-TO-LEFT OVERRIDE (RLO)
  U+2066 LEFT-TO-RIGHT ISOLATE (LRI)
  U+2067 RIGHT-TO-LEFT ISOLATE (RLI)
  U+2068 FIRST STRONG ISOLATE (FSI)
  U+2069 POP DIRECTIONAL ISOLATE (PDI)
```

**RTL UI 布局镜像**：

Bidi 不仅影响文本渲染，还影响 UI 布局：

```
RTL 布局规则:
  Anchor 镜像:
    TopLeft → TopRight（水平语义互换）
    CenterLeft → CenterRight
    BottomLeft → BottomRight
    
  文本对齐镜像:
    Left → Right
    Start (书写方向相关) → LTR 下为 Left, RTL 下为 Right
    
  列表/树顺序:
    项目顺序在视觉上镜像（第一个项目在右侧）
    
  图标位置:
    文本左侧的图标 → 文本右侧
    箭头方向 → 水平翻转（"前进"始终指向阅读方向）
    
  滑动条/进度条:
    起始端在 RTL 中为右侧
    
  数值输入框:
    数字始终 LTR，但输入框在布局中的位置镜像
```

```
RTL 布局配置:
  [localization]
  rtl_layout_mirroring = true

  // 每个 Canvas Layer 可以设置方向
  UI::BeginCanvas(CanvasType::ScreenSpace, TextDirection::RightToLeft);
  // 此 Canvas 内的所有锚点自动镜像
```

### 垂直文本 (Vertical Text)

CJK（中日韩）文本在某些场景需要垂直排版——对话框、漫画风格 UI、古籍风格：

```
垂直排版模式:
  Vertical-RL: 从上到下，从右到左（中文/日文标准）
  Vertical-LR: 从上到下，从左到右（蒙古文）

字符行为:
  - CJK 字符: 占一个全宽字符高度，正常竖排，不移位
  - 拉丁字符: 3 种策略可选:
    a. 每个字符垂直排列（旋转 0°）
       H → E → L → L → O 在垂直列中
    b. 整词旋转 90°（每词作为一个 block）
       HELLO 侧躺
    c. 保持水平（每词横向排列，适合短词）
  - 数字: 类似拉丁字符的处理
  - 标点: 竖排专用标点位置（CJK 竖排标点位于右上角）
```

```cpp
// 垂直文本渲染
TextLayoutOptions opts;
opts.direction = TextDirection::VerticalRL;
opts.latinInVertical = LatinVerticalStrategy::SingleChar; // 拉丁字符逐字排列
opts.maxColumnHeight = 600.0f;  // 列高（垂直排版的"行宽"）
opts.columnGap = 12.0f;         // 列间距

auto lines = TextShaper::ShapeAndBreak(utf8Text, font, opts);
```

---

## 区域格式

| 格式 | en-US | zh-CN |
|------|-------|-------|
| 数字 | 1,234.56 | 1,234.56 |
| 日期 | 04/24/2026 | 2026-04-24 |
| 时间 | 2:30 PM | 14:30 |
| 货币 | $1,234.56 | ¥1,234.56 |

使用 **ICU** 或操作系统 API 格式化（非关键路径，可先简化为手动格式化）。

### 区域格式与游戏设计的交互

游戏内时间/数值格式需要考虑沉浸感：

```
游戏世界内的区域格式:
  - 游戏世界可能有自己的历法、货币、单位
  - 例如: 魔兽世界的"艾泽拉斯历" vs 现实日历
  - 引擎 Localization 模块只处理"现实世界展示"（UI、设置面板）
  - 游戏内 fiction 格式由 Script 层控制（避免污染 i18n 模块）

现实世界展示 vs 游戏世界数据:
  ✅ Localization 处理: 设置面板的日期显示、性能数值的千分位
  ✅ Script 处理: 游戏世界的日历系统、物品价格单位
  ✅ Localization 处理: 系统通知、保存时间戳
```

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

### 资产本地化的范围

```
资产本地化适用类型:
  ✅ 含文本的纹理（路标、海报、告示牌）
  ✅ 预渲染的字幕/标题纹理
  ✅ 含文本的 UI Sprite 图集
  ✅ 语言特定的音频（配音、旁白）
  ✅ 语言特定的视频/过场动画（带硬字幕的版本）
  ❌ 模型几何（与语言无关）
  ❌ 材质（除非材质内部嵌入了语言文字）
  ❌ 通用纹理（石头、草地、天空）
```

### 纹理本地化的特殊处理

含文本的纹理本地化时，建议在 Import 阶段保持分层：

```
Texture Localization 策略:
  方案 A — 多版本纹理（简单）:
    exit_sign_en.png, exit_sign_zh.png, exit_sign_ja.png
    优点: 直接可用，运行时零开销
    缺点: 存储空间 * locale 数量
    
  方案 B — 分层纹理 + 运行时合成（灵活）:
    exit_sign_base.ducttexture     // 木纹背景（共享）
    exit_sign_text_en.ducttexture  // 英语文本层
    exit_sign_text_zh.ducttexture  // 中文文本层
    运行时: 根据 locale 选择文本层，合成最终纹理
    优点: 背景共享，节省空间；文本易于修改
    缺点: 运行时合成开销（可缓存在 Render-to-Texture）
    
  方案 C — SDF 文字渲染（现代方案）:
    不在纹理中预渲染文字，直接在 3D 标志牌上渲染 SDF 文本
    优点: 零额外纹理，任意语言即时可用
    缺点: 复杂标志排版（多行、特殊字体）实现成本高
```

推荐：方案 B 用于复杂标志牌，方案 C 用于简单标志。

---

## Pseudo-Localization（伪本地化）

伪本地化是一种测试技术——自动生成"假翻译"来模拟各种语言条件下的 UI 表现。用于在开发期间（无需等待真实翻译）发现以下问题：

- 硬编码字符串（未经本地化系统的文本不会变假翻译）
- 布局溢出（某些语言比英语长 30-40%）
- 字符编码问题（非 Latin-1 字符显示）
- 拼接字符串问题（翻译后语序变化）

### 伪本地化引擎

伪本地化提供多种"翻译策略"来测试不同场景：

```
伪本地化模式:

  模式 1 — Accented（重音扩展）:
    规则:
      - 所有 ASCII 字符替换为带注音的 Unicode 等价字符
      - A → ÀÁÂÃÄÅ, E → ÈÉÊË, C → Ç, N → Ñ, ...
      - 保留占位符 {name} 不变
      - 保留格式化语法 {count, plural, ...} 不变
    
    目的:
      - 检测硬编码 Latin-1 字符串（重音字符会破坏未配置的字体）
      - 验证字体回退链是否正确加载重音字符
    
    示例:
      "Start Game" → "[Šţàŕţ Ğàɱé]"
      "Health: {amount}" → "[Ĥéàĺţĥ: {amount}]"

  模式 2 — Expansion（长度扩展）:
    规则:
      - 字符串长度扩展 40%（模拟德语/俄语的平均长度增长）
      - 使用填充字符或重复文本
      - 边界标记 [ 和 ] 包裹每个字符串
    
    目的:
      - 发现布局溢出（文本超出 button/label 边界）
      - 测试 truncation 和 ellipsis 逻辑
      - 验证 wrap 行为
    
    示例:
      "Start Game" → "[Start Game~~~~~~~~~~~~~~~]"
      "Save" → "[Save~~~~~~~~~~~~]"

  模式 3 — CJK Simulation（CJK 模拟）:
    规则:
      - 将每个 ASCII 单词替换为等宽 CJK 字符序列
      - 每个源字符 → 一个 CJK 字符
      - 汉字、假名、韩文混合使用
    
    目的:
      - 测试 CJK 字体回退
      - 验证行高（CJK 通常需要更大行高）
      - 测试 Text Shaping 管线
    
    示例:
      "Start Game" → "[開始遊戲畫面選擇]"
      "Health: 100" → "[体力健值能力：100]"

  模式 4 — RTL Simulation（RTL 模拟）:
    规则:
      - 所有文本强制设置为 RTL 方向
      - LTR 文本视觉反转（mirroring）
      - 测试 RTL 布局镜像
    
    目的:
      - 测试 Bidi 管线
      - 验证 RTL 布局镜像规则
      - 发现硬编码的 LTR 假设
    
    示例:
      "Start Game" → "[emaG tratS]"

  模式 5 — Boundary Stress（边界压力）:
    规则:
      - 使用多种 Unicode 脚本的极端字符
      - 包含 emoji、组合字符、零宽字符、Bidi 覆盖字符
      - 字符串长度 = 1 或 = 512 字符（极短/极长）
    
    目的:
      - 测试字符处理鲁棒性
      - 发现缓冲区溢出
      - 验证极端情况下的渲染管线

  模式 6 — Realistic Mock（真实模拟）:
    规则:
      - 选择一种真实语言的特征来模拟
      - 如"伪德语"：复合长词 + 40% 长度 + Umlaut
      - 如"伪日语"：CJK + 假名混合 + 敬语后缀
```

### 伪本地化配置

```toml
# engine.toml
[localization.pseudo]
enabled = false                     # 仅 Debug/Development 构建可启用
mode = "expansion"                  # accented | expansion | cjk | rtl | stress | mock_german
expansion_ratio = 1.4               # 长度扩展比例
add_brackets = true                 # 是否添加 [] 边界标记
preserve_placeholders = true        # 保留 {param} 占位符
preserve_icu_syntax = true          # 保留 {count, plural, ...} 语法
unicode_test_patterns = [
    "→★♥…",                        # 特殊 Unicode 字符测试
    "﷽",                            # 最长单个 Unicode 字符（Arabic basmala）
    "​",                             # 零宽空格
]
```

### 伪本地化在构建管道中的位置

```
开发工作流:
  1. 开发者用英文写 Key，在代码中引用 LOC("key")
  2. Debug 构建启用 pseudo_localization.mode = "expansion"
  3. 启动游戏 → 所有字符串显示为伪翻译
  4. 快速遍历所有 UI 界面:
     - 检查是否有英文未变化（→ 硬编码字符串！）
     - 检查是否有文本截断/溢出
     - 检查布局是否在 140% 长度下仍正常
  5. 切换 pseudo_localization.mode = "accented"
  6. 遍历 UI 检查是否有方块字符（→ 字体缺失！）
  7. 修复发现问题 → 重复步骤 3-6

CI 集成:
  - CI 中启动 headless 模式，自动截图各 UI 界面
  - 比较 pseudo 和 normal 模式的截图 → 检测布局差异
  - 扫描日志中的 "missing glyph" 警告
```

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

### 扩展 API

```
// 复数格式化
FormatPlural(key, count) → string
// key 的翻译必须包含 {count, plural, ...} 语法

// ICU 格式化
FormatNumber(value, options) → string
FormatDate(timestamp, style) → string
FormatTime(timestamp, style) → string

// 方向查询
GetTextDirection(locale) → TextDirection   // LTR | RTL | TTB
IsRTLLocale(locale) → bool

// 伪本地化
SetPseudoMode(PseudoLocalizationMode)
GetPseudoMode() → PseudoLocalizationMode

// 热重载
ReloadStringTables() → void
OnLocaleChanged(callback) → Subscription  // EventBus 风格
```

### Lua API 扩展

```lua
-- 复数格式化
local text = Loc.FormatPlural("inventory.item_count", 42)

-- 性别感知
local text = Loc.FormatGender("combat.wounded", player.gender)

-- ICU 数字/日期/时间
local num = Loc.FormatNumber(1234.56, { minFraction = 2 })
local date = Loc.FormatDate(os.time(), "long")
local time = Loc.FormatTime(os.time(), "short")

-- 查询当前 locale 元数据
local isRTL = Loc.IsRTL()
local direction = Loc.GetTextDirection()
```

---

## Dynamic String Reloading（动态字符串热重载）

在编辑器开发期间，翻译人员修改 .ductlang 文件后应立即在游戏中看到效果，无需重启引擎。动态字符串热重载是编辑器 i18n 工作流的关键组件。

### 文件变更检测与防抖

```
检测流程:
  1. VFS 文件监控检测到 .ductlang 或 .csv 文件变更
  2. 防抖（debounce）: 500ms 内的同文件多次写入合并
     - 翻译人员打字保存频率高
     - 编辑器自动保存间隔（~3s）
     - 防抖避免重复加载和 UI 闪烁
  3. 防抖窗口过后 → 触发热重载
  4. 解析变更文件 → 更新内存中的 StringTable

防抖配置:
  [localization.hotreload]
  debounce_ms = 500           # 防抖时间
  watch_paths = [             # 监控路径
    "assets/lang/",
    "mods/*/lang/",
  ]
  enabled_in_editor = true    # 编辑器模式下启用
  enabled_in_runtime = false  # 运行时默认关闭
```

### 增量更新 vs. 全量重载

根据变更范围选择更新策略：

```
增量更新（incremental）:
  适用场景: 单个 .ductlang 文件的小变更（翻译人员修改几条文本）
  流程:
    1. 解析变更文件
    2. 比较新旧条目: added / modified / removed
    3. 仅更新变更的条目 → 内存操作 O(Δ)
    4. 标记受影响的 UI widget 为 dirty

全量重载（full reload）:
  适用场景: 
    - 语言集合变更（添加/删除语言）
    - CSV 批量导入（数百条变更）
    - 复数规则或格式语法变更
  流程:
    1. 重新加载该 locale 的所有 .ductlang 文件
    2. 原子替换内存中的 StringTable（swap + RCU）
    3. 通知所有 UI widget 全面刷新

自动选择:
  - 变更文件数 ≤ 3 且变更条目数 ≤ 50 → 增量更新
  - 其他情况 → 全量重载
```

### UI Widget 刷新通知

字符串更新后，UI 系统需要知道哪些 Widget 需要重新获取翻译：

```
通知机制: EventBus

事件类型:
  LocaleChanged { newLocale, oldLocale }
    → 切换语言时触发，所有带 textKey 的 Widget 必须刷新

  StringTableUpdated { locale, changedKeys[] }
    → 热重载后触发，仅刷新引用变更 Key 的 Widget

  FontReloaded { locale }
    → 字体图集重建后触发，所有文本 Widget 重新计算布局

Widget 刷新策略:
  1. 接收 StringTableUpdated(changedKeys)
  2. 遍历活跃的 UI Widget 树:
     - 检查每个 Widget 的 textKey 是否在 changedKeys 中
     - 是 → 标记 Widget 为 dirty_text
     - 否 → 跳过
  3. 下一帧 Render 前:
     - 对 dirty_text Widget 重新调用 Loc.Get(textKey)
     - 重新计算文本的排版尺寸（可能需要重新 layout）
     - 清除 dirty_text 标记

  优化:
    - Widget 注册时建立 textKey → Widget[] 反向索引
    - 收到 StringTableUpdated 时直接 O(1) 定位受影响的 Widget
    - 无需遍历完整 Widget 树
```

### 批量刷新与帧预算保护

热重载可能影响数百个 Widget，需要避免单帧卡顿：

```
批量刷新策略:
  1. 每帧刷新上限: 默认 32 个 Widget/帧
     - 超过上限的 Widget 延迟到后续帧
     - 确保 UI 刷新不会导致帧时间 spike
     - 用户感知: 文本在 0.5-1 秒内逐步更新（自然、可接受）
  
  2. 优先级:
     优先刷新: 当前可见屏幕上的 Widget
     延迟刷新: 不在屏幕内的 Widget（滚动视图外、未激活标签页）
  
  3. 关键路径 Widget 例外:
     准星、HUD 核心数据等标记为 critical
     → 忽略帧预算限制，立即刷新

配置（CVar）:
  ui.loc_reload_per_frame = 32      # 每帧最大刷新 Widget 数
  ui.loc_reload_batch_ms = 2        # 每帧最大刷新时间预算（ms）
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

## Translation Memory & Tooling（翻译记忆与工具链）

翻译不是一次性任务——游戏持续更新，新增文本需要增量翻译，已有翻译需要维护一致性。翻译记忆（Translation Memory, TM）和工具链集成是专业本地化工作流的核心。

### 翻译记忆库 (Translation Memory)

翻译记忆是一个数据库，存储之前翻译过的"源文本 → 译文"对。当出现相同的源文本或相似的源文本时，自动建议之前的翻译：

```
翻译记忆结构:
  TM_Entry:
    source: string                // 源语言文本（en-US）
    target: string                // 目标语言文本（如 zh-CN）
    locale: string                // 目标 locale
    context: string               // 上下文标签
    last_used: timestamp
    usage_count: int
    quality: TM_Quality enum      // Approved / Fuzzy / MachineTranslated
    translator_notes: string

  TM 匹配类型:
    Exact Match (100%):
      源文本完全一致 → 直接复用已有翻译，无需人工审核
    
    Fuzzy Match (70-99%):
      源文本相似 → 建议已有翻译，翻译人员微调
      相似度使用 Levenshtein 距离 + 单词级别的 n-gram 比较
    
    No Match (< 70%):
      全新文本 → 需要从头翻译（或使用机器翻译作为初稿）
```

**翻译记忆库集成流程**：

```
增量翻译工作流:
  1. 新版本添加/修改了 50 个 Key
  2. Key 导出工具扫描源码 → 生成 pending.csv:
     Key, Source (en-US), Context
     quest.m02.desc, "Find the ancient artifact", quest_description
     item.sword_fire.desc, "A blade forged in dragon fire", item_description

  3. 对每个新 Key 查询 TM:
     "Find the ancient artifact" → 无匹配（新文本）
     "A blade forged in dragon fire" → Fuzzy 85% 匹配
       TM 中有: "A sword forged in dragon fire" → "龙火锻造之剑"
       建议: "龙火锻造之刃"
       翻译人员: 接受建议，修改"剑"为"刃"

  4. 统计:
     Exact Matches:    12/50  → 自动填充（0 人力）
     Fuzzy Matches:    18/50  → 建议填充（翻译人员微调）
     New:              20/50  → 需要从头翻译
     预估翻译工作量:   20 + 18*0.3 = ~25.4 等效条目（非 50）
```

### XLIFF 格式支持

XLIFF（XML Localization Interchange File Format）是翻译行业标准交换格式。支持 XLIFF 1.2 和 2.0：

```xml
<!-- XLIFF 2.0 示例 -->
<xliff version="2.0" srcLang="en-US" trgLang="zh-CN"
       xmlns="urn:oasis:names:tc:xliff:document:2.0">
  <file id="ui_main_menu" original="ui/main_menu.ductlang">
    <unit id="ui.main_menu.start">
      <segment>
        <source>Start Game</source>
        <target>开始游戏</target>
      </segment>
      <notes>
        <note category="context">button_action</note>
        <note category="screenshot">ui_main_menu_start.png</note>
        <note category="comment">Main menu primary action button</note>
      </notes>
    </unit>
    <unit id="ui.main_menu.settings">
      <segment>
        <source>Settings</source>
        <target>设置</target>
      </segment>
    </unit>
  </file>
</xliff>
```

**XLIFF 的 note 类别**：
- `context`：语义上下文标签（button_action, menu_item 等）
- `screenshot`：关联的 UI 截图文件名
- `comment`：开发者注释
- `max_length`：文本最大长度限制（字符数或像素宽度）
- `plural`：复数规则信息
- `gender`：性别相关信息

**导入/导出工具**：

```bash
# 导出为 XLIFF（发送给翻译服务商）
duct-tool loc export-xliff \
  --source en-US \
  --target zh-CN,ja-JP,ko-KR \
  --input assets/lang/ \
  --output translations/

# 输出:
#   translations/en-US_zh-CN.xliff
#   translations/en-US_ja-JP.xliff
#   translations/en-US_ko-KR.xliff

# 导入 XLIFF（翻译完成后）
duct-tool loc import-xliff \
  --input translations/en-US_zh-CN.xliff \
  --output assets/lang/zh-CN/

# 检查翻译完整性
duct-tool loc validate \
  --locale zh-CN \
  --check-missing \        # 检查缺失的 Key
  --check-placeholders \   # 验证 {param} 占位符匹配
  --check-plural-syntax \  # 验证 plural 语法正确性
  --check-length           # 检查长度限制
```

### 翻译平台集成

支持与主流翻译管理平台（TMS）的集成：

```
支持的平台与集成方式:

  Crowdin:
    - CLI 工具: crowdin-cli
    - 格式: XLIFF 2.0
    - 自动化: CI 中 crowdin upload sources + crowdin download

  POEditor:
    - API: REST API
    - 格式: XLIFF / PO / CSV
    - 自动化: Webhook → CI 触发构建

  Weblate:
    - API: REST API
    - 格式: XLIFF / TOML
    - 自动化: Git 仓库同步

  Localizely:
    - API: REST API
    - 格式: XLIFF
    - 自动化: CI 集成

集成配置 (translation_platform.toml):
  [translation]
  platform = "crowdin"
  project_id = "duct-engine"
  api_token_env = "CROWDIN_API_TOKEN"    # 从环境变量读取

  [translation.sync]
  push_on_tag = true                      # 打 tag 时自动推送源文件
  pull_on_pr = true                       # PR 时自动拉取最新翻译
  pull_on_nightly = true                  # 每日构建自动拉取
```

### 翻译注释与上下文截图

开发者可以在源代码中为翻译人员提供注释：

```cpp
// C++ 中的翻译注释（编译期提取）
/// @loc_context button_action
/// @loc_max_chars 20
/// @loc_note "Primary button on main menu. Keep short."
auto text = Localization.Get("ui.main_menu.start");

// 提取工具生成 .ductlang 元数据:
// [ui.main_menu.start]
// value = "Start Game"
// context = "button_action"
// max_chars = 20
// comment = "Primary button on main menu. Keep short."
```

```lua
-- Lua 中的翻译注释
--- @loc_context dialog_greeting
--- @loc_gender_sensitive true
--- @loc_note "Blacksmith NPC greeting. Informal tone."
local text = Loc.Get("dialog.npc_blacksmith.greeting_01")
```

**上下文截图**：

与每个 UI Key 关联一张运行时截图，帮助翻译人员理解文本出现的上下文：

```
截图命名约定:
  <key>_<locale>.png
  示例: ui.main_menu.start_en-US.png

截图生成:
  1. 开发者运行 UI 截图工具（Editor 内置）
     duct-tool loc capture-screenshots
  2. 工具自动遍历所有 UI 界面
  3. 对每个 textKey widget 所在区域截图
  4. 保存到 assets/lang/screenshots/

XLIFF 中关联截图:
  <note category="screenshot">ui/main_menu_start_en-US.png</note>
```

---

## Build Integration（构建集成）

本地化数据在 Cook 管道中经过编译、优化和打包，变成高效的运行时格式。

### Cook 管道中的本地化阶段

```
Cook Pipeline — Localization Stage:

  Stage 1: Key Collection（Key 收集）
    Input:  源码扫描（C++, Lua, UI 配置文件）
    Output: all_keys.json（所有引用的 Key 列表）
    工具:   duct-tool loc extract-keys

  Stage 2: Validation（验证）
    Input:  .ductlang 文件 + all_keys.json
    检查:
      a. 所有 all_keys 中的 Key 在 en-US 中是否有翻译
      b. 所有 locale 的 plural 语法是否有效
      c. 占位符在各 locale 间是否一致
      d. 翻译字符串长度是否超过 max_length 约束
    Output:  validation_report.json

  Stage 3: Compilation（编译）
    Input:  .ductlang (TOML) + .csv
    Output: .ductlang_bin（二进制中间格式）
    处理:
      - 解析 TOML/CSV → 结构化数据
      - ICU MessageFormat 预编译（解析为 AST/字节码）
      - Key → Hash 映射构建
      - 去重和索引

  Stage 4: Packing（打包）
    Input:  .ductlang_bin
    Output: local_<locale>.ductbundle
    格式:
      Header + StringTable + PluralRules + Metadata
```

### .ductlang_bin 二进制格式

```
.ductlang_bin 格式:
┌─────────────────────────────────┐
│  Header                         │
│    magic: "DLCB"                │
│    version: uint16              │
│    locale: BCP47Tag (12 bytes)  │
│    entryCount: uint32           │
│    flags: uint16                │
│    pluralRuleOffset: uint32     │
│    stringPoolOffset: uint32     │
│    stringPoolSize: uint32       │
│    hashTableOffset: uint32      │
├─────────────────────────────────┤
│  Plural Rules                   │
│    ruleCount: uint8             │
│    PluralRule[]:                │
│      category: uint8            │
│      bytecodeLen: uint16        │
│      bytecode[]: uint8[]        │
│      exampleCount: uint8        │
│      examples[]: int32[]        │
├─────────────────────────────────┤
│  Hash Table (Key → Entry)       │
│    buckets: uint32[]            │  (open addressing)
│    entries: HashEntry[]:        │
│      keyHash: uint32 (FNV-1a)  │
│      stringOffset: uint32       │
│      flags: uint8               │  deprecated / gender_sensitive / ...
├─────────────────────────────────┤
│  String Pool                    │
│    rawBytes: uint8[]            │  所有字符串连续存储
│    // 每个 StringEntry:         │
│    //   valueLen: uint16        │
│    //   value: char[] (UTF-8)   │
│    //   commentLen: uint16      │
│    //   comment: char[]         │
│    //   icuAstLen: uint16       │  (0 for simple strings)
│    //   icuAst: uint8[]         │  (预编译的 MessageFormat AST)
│    //   context: uint8          │  上下文标签 ID
│    //   maxChars: uint16        │  最大字符数限制
└─────────────────────────────────┘

标志位:
  bit 0: has_plurals           // 此 locale 包含复数规则
  bit 1: has_icu_ast           // 包含预编译的 ICU AST
  bit 2: has_gender_sensitive  // 包含性别敏感的翻译
  bit 3: deprecated            // 此 locale 已废弃
```

### 剥离未使用的 locale

发布构建只打包目标市场需要的语言：

```toml
# cook_release.toml
[localization]
# 发布地区: 北美 + 欧洲 + 亚洲
included_locales = [
    "en-US",
    "fr-FR",
    "de-DE",
    "es-ES",
    "zh-CN",
    "zh-TW",
    "ja-JP",
    "ko-KR",
]

# 排除的 locale 不会包含在 .ductbundle 中
# 减小安装包大小: 每个 locale 约 50KB-500KB（取决于文本量）
# 8 个 locale * 200KB = ~1.6MB（文本部分）
# 字体文件通常比字符串大得多（每个 CJK 字体 5-15MB）
```

### locale 特定的资产 Bundle

对于语言特定的资产（配音、含文本纹理），按 locale 分离 Bundle：

```
Bundle 组织结构:
  assets/
  ├── common/                    # 语言无关的资产
  │   ├── meshes.ductbundle
  │   ├── textures.ductbundle
  │   └── shaders.ductbundle
  ├── lang/                      # 语言特定资产
  │   ├── en-US/
  │   │   ├── strings.ductbundle
  │   │   ├── voice.ductbundle   # 英语配音
  │   │   └── textures.ductbundle # 英语文本纹理
  │   ├── zh-CN/
  │   │   ├── strings.ductbundle
  │   │   ├── voice.ductbundle   # 中文配音
  │   │   └── textures.ductbundle
  │   └── ja-JP/
  │       ├── strings.ductbundle
  │       ├── voice.ductbundle   # 日语配音
  │       └── textures.ductbundle

资源加载策略:
  - 启动时: 加载当前 locale 的 strings + textures bundle
  - 语言切换时:
      加载新 locale 的 voice bundle + textures bundle
      卸载旧 locale 的 voice bundle（保留旧 strings 短暂过渡）
  - 可选 DLC 配音包: 默认只安装一种配音，其他可选下载
```

### 静态字符串引用优化

在 Release 构建中，引擎知道不会切换语言（或只支持单一语言），可以优化掉查表开销：

```
Release 单语言模式（DUCT_RELEASE + single_locale）:
  编译期评估:
    - 所有 LOC("key") → 编译期查表 → 替换为直接字符串字面量
    - 不需要运行时哈希查找
    - 不需要内存中的 StringTable
    - 不需要 ICU MessageFormat（如果目标语言不需要复数）
    - 二进制大小 == 硬编码字符串（零本地化开销）
  
  启用条件:
    - CMake: -DDUCT_SINGLE_LOCALE="en-US"
    - 任何 LOC() 调用在 Cook 阶段预解析
    - 仅当所有翻译在 Cook 时已知且不会变化

Release 多语言模式（DUCT_RELEASE + multi_locale）:
  - 保留运行时 StringTable
  - Locale 切换功能保留
  - 但不包含热重载、伪本地化、Deprecated Key 警告
  - 运行时 StringTable 为只读，线程安全无需锁
```

---

## 设计决策

| 决策 | 理由 |
|------|------|
| Key-based 而非直接文本 | 解耦文本内容、支持翻译工具链 |
| BCP 47 语言标签 | 国际标准 |
| 回退链 | 缺失翻译时优雅降级 |
| TOML + CSV 双格式 | TOML 可读好编辑，CSV 适合翻译软件 |
| 字体回退独立于字符串 | 不同语言字体独立管理 |
| CLDR 复数规则 | Unicode 标准，覆盖 200+ 语言的复数形式。自定义规则会导致翻译服务商不兼容 |
| ICU MessageFormat | 行业标准的本地化消息格式。翻译人员已熟悉该语法。支持复数/性别/选择 |
| 复数规则编译为字节码 | 接近原生性能，无需在运行时解析文本表达式 |
| 性别参数化（select 语法） | 复用 MessageFormat 语法，不引入额外概念。仅对需要的 locale 提供变体 |
| 上下文标签作为注释 | 翻译人员通过上下文选择译文，但不改变 Key 查找，避免字符串表索引膨胀 |
| ICU 数据裁剪 | 完整 ICU 数据约 28MB，游戏只需要 3-15MB。裁剪减少 I/O 和内存 |
| HarfBuzz 文本塑形 | 复杂书写系统必需（阿拉伯语连字、天城文组合、CJK 垂直排版） |
| Bidi 分离处理（FriBidi/ICU BiDi） | 双向文本算法独立于塑形引擎，各司其职 |
| RTL 布局镜像由 UI 层处理 | UI 层比 i18n 层更了解组件语义（哪些元素需要镜像、哪些不需要） |
| 垂直文本支持作为可选项 | 主要服务于 CJK 游戏，西方市场游戏不需要此功能 |
| 伪本地化 6 种模式 | 覆盖长度、编码、字体、布局、Bidi、边界压力等测试维度 |
| 伪本地化仅 Debug/Development 启用 | 避免意外在发布版本中暴露伪翻译；编译期宏控制 |
| 字符串热重载（Editor） | 翻译人员可即时预览翻译效果，大幅提升迭代速度 |
| 增量更新优先 | 仅更新变更条目，避免全量解析和 Widget 树遍历 |
| 批量刷新帧预算保护 | 防止单帧刷新数百 Widget 导致的卡顿 |
| 翻译记忆库 (TM) | 减少重复翻译，保持术语一致性。Fuzzy Match 减少相似文本的翻译量 |
| XLIFF 标准格式 | 翻译行业标准交换格式。所有主流 TMS 和翻译工具都支持 |
| 翻译平台 CI 集成 | 自动化源文件推送和翻译拉取，消除手动导出/导入 |
| 开发注释提取 | 开发者在代码中写的注释直接进入 .ductlang 元数据，翻译人员无需查看源代码 |
| Key 层级命名约定 | 反映 UI/功能结构，帮助翻译人员理解上下文，便于自动分类 |
| Key 废弃宽限期 | 防止意外删除翻译（恢复成本高）。给 mod/DLC 足够时间迁移 |
| Cook 阶段 Key 唯一性检测 | 编译期发现重名，不让运行时承担静默覆盖的风险 |
| locale 特定的资产 Bundle | 配音文件通常比字符串大 100 倍以上。分离 Bundle 允许可选下载 |
| Release 单语言模式编译期内联 | 单语言发布零本地化开销——LOC() 退化为字符串字面量 |
| 本地化模块为可选 | 单语言项目不链接 ICU/HarfBuzz/FriBidi，减小二进制和启动时间 |

---

## 被依赖

- `13-runtime-ui.md` — UI 文本使用 Localization
- `10-scripting.md` — 脚本访问本地化
- `11-editor.md` — 编辑器本地化预览
