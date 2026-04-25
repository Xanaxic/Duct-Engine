# CLI Tools

## 职责

提供命令行工具链，支持资产处理、批量操作、自动化构建。脱离编辑器独立运行，适合 CI/CD 和大型项目批处理。

## 依赖

- `06-resource.md` — Asset Pipeline
- `15-build-system.md` — CMake 构建
- `03a-rendering-rhi.md` — Shader 编译

---

## 工具清单

### 1. Asset Cooker (`duct-cook`)

```
duct-cook
  输入: 源资产目录 (assets/)
  输出: Cooked 资产 Bundle (cooked/)

用法:
  duct-cook --input ./assets --output ./cooked
  duct-cook --input ./assets --output ./cooked --platform windows
  duct-cook --input ./assets --output ./cooked --only-changed  // 增量
  duct-cook --watch   // 监视模式，文件变化自动 cook
```

**处理步骤**：
- `.png/.jpg/.hdr` → BCn 压缩纹理 → `.ducttex`
- `.fbx/.gltf` → 引擎 Mesh 格式 → `.ductmesh`
- `.wav/.ogg` → 引擎音频格式 → `.ductaudio`
- `.ductmat` → 编译 Shader Variant → SPIR-V
- `.ductlang` → 编译字符串表

**增量模式**：对比源文件修改时间，只 cook 变更的资产。

### 2. Shader Compiler (`duct-shaderc`)

```
duct-shaderc
  输入: .glsl / .hlsl 文件
  输出: .spv (SPIR-V 字节码)

用法:
  duct-shaderc --input shaders/pbr.frag --output cooked/shaders/pbr.frag.spv
  duct-shaderc --input shaders/ --output cooked/shaders/ --all-variants
  duct-shaderc --input shaders/ --output cooked/shaders/ --define HAS_NORMAL_MAP
```

**变体生成**：根据 Shader 中 `#ifdef` 标记，自动枚举所有组合并编译。

### 3. Scene Batcher (`duct-scene`)

```
duct-scene
  输入: 场景描述文件 (JSON/TOML)
  输出: 引擎场景文件 (.ductscene)

用法:
  duct-scene --input scene.json --output scenes/level01.ductscene
  duct-scene --validate scenes/   // 验证场景文件完整性
  duct-scene --split-tiles level.ductscene   // 大场景分块
```

**批量操作**：
- 场景格式转换（TOML → 二进制）
- 光照烘焙（预计算光照到 Lightmap，后续集成）
- NavMesh 生成（Recast 离线构建）

### 4. Bundle Packer (`duct-pack`)

```
duct-pack
  输入: Cooked 资产目录
  输出: .ductbundle 文件

用法:
  duct-pack --input cooked/textures/ --output release/textures.bundle
  duct-pack --input cooked/ --output release/game.bundle --split 2GB
  duct-pack --list game.bundle   // 列出 Bundle 内容
  duct-pack --extract game.bundle --output ./unpacked/
```

**功能**：
- 打包为单个 .ductbundle
- 大 Bundle 自动分卷
- zstd 压缩
- 可选加密

### 5. Project Generator (`duct-project`)

```
duct-project
  用法:
    duct-project new MyGame --template fps
    duct-project build --config release
    duct-project package --platform windows
    duct-project clean
```

**功能**：
- 新项目脚手架
- 统一构建入口（封装 CMake）
- 发布打包（可执行文件 + Assets Bundle）

### 6. Localization Tool (`duct-loc`)

```
duct-loc
  用法:
    duct-loc extract --source src/ --output strings.csv     // 提取所有 Key
    duct-loc import --csv strings_translated.csv --locale zh-CN  // 导入翻译
    duct-loc validate --locale zh-CN   // 检查缺失翻译
    duct-loc compare --locale en-US zh-CN   // 对比两种语言缺口
```

---

## 通用设计

### CLI 框架

```
所有工具共享:
  --help          帮助信息
  --verbose       详细输出
  --quiet         静默模式
  --config        配置文件路径
  --platform      目标平台 (windows/linux)
  --log-file      日志文件输出
```

### 错误处理

```
退出码:
  0: 成功
  1: 一般错误（参数错误、文件未找到）
  2: 资产处理错误（格式不支持、损坏）
  3: 平台不支持

错误输出: stderr
进度输出: stdout (可重定向)
```

### 并行处理

Asset Cooker 利用 Job System 并行处理多个资产（每文件一个 Job）。

---

## CI/CD 集成示例

```yaml
# GitHub Actions
- name: Cook Assets
  run: duct-cook --input ./assets --output ./cooked

- name: Compile Shaders
  run: duct-shaderc --input ./shaders --output ./cooked/shaders --all-variants

- name: Pack Bundle
  run: duct-pack --input ./cooked --output ./release/game.bundle

- name: Build Game
  run: duct-project build --config release

- name: Package
  run: duct-project package --platform windows
```

---

## 设计决策

| 决策 | 理由 |
|------|------|
| CLI 工具而非 GUI | CI/CD 友好、可脚本化、可远程执行 |
| 增量 Cook | 大型项目全量 Cook 可能数小时 |
| 统一错误码 | 脚本化判断成功/失败 |
| 独立于编辑器 | 编辑器依赖 CLI，而非反向 |

---

## 被依赖

- `15-build-system.md` — CMake 构建这些 CLI 工具
- `28-testing.md` — CI 使用 CLI 工具
