# L11: Editor

## 职责

提供可视化编辑环境：场景编辑、资源管理、属性检视、游戏运行测试。编辑器本身**也是 ECS World**——编辑器 Entity（Gizmo、选择框、网格）和编辑器 System（相机控制、选中、Undo/Redo）用相同架构。

## 依赖

- `03c-rendering-scene.md` — Viewport 渲染
- `04-ecs.md` — 编辑器 World + 编辑器 System + 编辑器 Component
- `05-scene-world.md` — Scene Hierarchy 面板
- `06-resource.md` — Asset Browser
- `10-scripting.md` — Script Editor

---

## UI 框架：Dear ImGui

- **即时模式 GUI**：开发效率极高，无状态同步问题
- **Docking 分支**：可停靠面板布局
- **自行扩展**：自定义 Widget（如曲线编辑器、颜色分级轮）

---

## 编辑器架构

### 模式切换

| 模式 | 编辑器 World 激活 | 游戏 World 激活 | 说明 |
|------|:---:|:---:|------|
| **Edit Mode** | ✅ | ❌ | 编辑场景，自由移动相机 |
| **Play Mode** | ❌ | ✅ | 运行游戏，通过 Game 相机观察 |
| **Pause Mode** | ❌ | ✅ | 游戏暂停，可检视 Entity |

**切换流程**：
- 进入 Play Mode→ 拷贝场景到 Game World → 编辑器 World 暂停
- 退出 Play Mode → 销毁 Game World → 编辑器 World 恢复

---

## 面板设计

### 1. Viewport

**功能**：
- 渲染编辑器世界的相机视角
- 选中 Entity 高亮（outline / wireframe 覆盖）
- Gizmo（平移 W / 旋转 E / 缩放 R）操作选中 Entity 的 Transform
- 右键菜单：创建 Entity、粘贴、聚焦
- 鼠标操作：
  - 右键拖动 → 旋转相机
  - 滚轮 → 缩放
  - 中键拖动 → 平移相机
  - 左键点击 → 选择 Entity

### 2. Scene Hierarchy

**功能**：
- 树形展示所有顶层 Entity + 子 Entity（Hierarchy Component 驱动）
- 搜索/过滤（按名称、Component 类型）
- 右键菜单：创建 Entity、删除、复制、粘贴、禁用
- 拖拽排序父子关系
- 可见性/锁定 toggle（眼睛图标 / 锁图标）

### 3. Inspector

**功能**：
- 多选 Entity 时合并显示
- 展示选中 Entity 的所有 Component：
  - 每个 Component 的属性按类型渲染编辑器（float 滑块、color 选择器、资源拖放区）
  - Add Component / Remove Component 按钮
- 属性修改 → 通过 ECS SetComponent → 自动触发 Undo/Redo 记录

**自定义编辑器**：
- Transform Component → Gizmo 联动
- Material Component → 纹理预览、颜色选择器
- Script Component → 脚本路径、热重载按钮

### 4. Asset Browser

**功能**：
- 浏览 VFS 挂载的资产目录（树形 + 图标网格）
- 文件类型过滤（纹理 / 模型 / 音频 / 脚本）
- 拖拽到 Viewport 或 Inspector → 创建 Entity 或设置资源引用
- 右键：导入、删除、重命名、Reimport（重新导入源文件）
- 缩略图预览（纹理、模型）

### 5. Console

**功能**：
- 显示引擎 Log 输出（分级颜色：Error=红、Warn=黄、Info=白）
- 过滤（按 Tag、Level）
- 命令输入行（如 `load_scene "level01"`）
- 自动滚动 / 暂停滚动

### 6. Profiler

**功能**：
- 帧时间分解（各 System 耗时条形图）
- GPU Pass 时间（Frame Graph 各 Pass）
- 内存使用（各分配器统计）
- Draw Call 计数
- 实时更新，可暂停

### 7. Toolbar

**功能**：
- Play / Pause / Step / Stop 按钮
- 模式指示器（Edit / Play / Pause）
- FPS 显示
- Gizmo 模式切换（Translate / Rotate / Scale / World-Local 坐标）

---

## Undo/Redo 系统

**设计**：命令模式。

```
Command:
  Execute()
  Undo()

// 示例命令
Command_SetComponent:
  entity, componentType, oldValue, newValue

Command_CreateEntity:
  entityData (序列化的完整 Entity 状态)

Command_DestroyEntity:
  entityData

Command_ReparentEntity:
  entity, oldParent, newParent
```

**命令栈**：
- 两个栈：Undo 栈 + Redo 栈
- 新命令入 Undo 栈 → 清空 Redo 栈
- 最大栈深度（如 256）
- 与 ECS 修改点挂钩：所有 `SetComponent`、`CreateEntity`、`DestroyEntity` 自动记录

---

## 编辑器 ECS 设计

编辑器本身是一个 ECS World，包含专用 Component 和 System：

### Editor Component

| Component | 用途 |
|-----------|------|
| `EditorCamera` | 编辑器自由相机参数（速度、灵敏度） |
| `Selected` | 当前选中标记（Tag Component） |
| `Gizmo` | Gizmo 类型 + 操作状态 |
| `EditorGrid` | 网格可视化参数 |
| `OutlineHighlight` | 选中物体高亮参数 |

### Editor System

| System | 职责 |
|--------|------|
| `EditorCameraControl` | 鼠标/键盘控制相机移动 |
| `SelectionSystem` | 处理点击选择、框选 |
| `GizmoSystem` | 渲染 + 处理 Gizmo 交互 |
| `UndoRedoSystem` | 监听 ECS 修改，自动记录 Command |
| `EditorRender` | 编辑器叠加层（网格、Gizmo、选中高亮） |

---

## 编辑器启动流程

```
1. 创建 Editor World（独立 ECS 实例）
2. 初始化 ImGui（Docking 分支）
3. 创建 Editor Entity（Camera、Grid、默认光源）
4. 注册 Editor Systems
5. 加载默认布局（面板位置/大小配置）
6. 进入主循环（Editor 特殊 Game Loop）：
   ┌─ 处理 SDL 事件
   ├─ 更新 Editor World（EditorCameraControl、Selection...）
   ├─ 更新游戏 World（仅在 Play Mode）
   ├─ 渲染 Editor Viewport
   ├─ 渲染 ImGui 面板
   └─ Swap buffers
```

---

## 设计决策

| 决策 | 理由 |
|------|------|
| 编辑器也是 ECS World | 复用 ECS 架构；编辑器 Camera、Gizmo 都是 Entity+Component |
| ImGui 而非 Qt/Web | 即时模式开发效率极高，与引擎紧密集成，无 IPC 开销 |
| 命令模式 Undo/Redo | 标准化、易扩展、与 ECS 修改天然契合 |
| Edit/Play 双 World 隔离 | 防止编辑中的修改污染运行状态，安全退出 |

---

## 被依赖

- `12-application.md` — 编辑器模式下的特殊 Game Loop
