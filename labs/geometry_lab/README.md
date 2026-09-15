# Geometry Studio 原型回归

这是单文件 HTML 的独立浏览器测试，不依赖或构建 Duct 引擎。

## 运行

```powershell
node labs/geometry_lab/run.cjs
```

需要 Node、Playwright 与本机 Edge。默认读取当前机器的 Codex bundled Node modules；
其他机器通过 `GEOMETRY_NODE_MODULES` 指向包含 `playwright` 的 `node_modules` 目录。
如需换浏览器，修改 runner 的 `channel`，不改变引擎依赖。

runner 启动临时本地 HTTP 服务和全新无头浏览器上下文，完成后关闭两者；
另建 file:// 页面验证离线及软件回退，不读取用户日常浏览器会话。
证据默认写到系统临时目录 `duct-geometry-tests`：

- `results.json`：每项结果与异常。
- `studio.png`：默认 WebGL 场景。
- `modeling.png`：连续操作后的状态。
- `software.png`：主动禁用 WebGL 后的软件绘制。

可用 `GEOMETRY_TEST_OUTPUT` 指定其他输出目录。测试失败退出码为 1。
文件生成仅发生在专用证据目录，不修改仓库场景或后端修复任务。

## 覆盖与证据性质

- 基础体有效性、法线朝向，独立 Euler/成对有向边/单位法线断言。
- 立方体单边、相邻边、全部边倒角，1/2/4 段；多独立分量；L 形局部边。
- 圆柱 4/8/16/32 段 × 三种端盖，封闭端盖周界倒角；三角扇区域周界排除辐射内边。
- 细分源不变；Solidify → Subdivision → Array、Mirror → Subdivision；硬边与折痕传播。
- 真实浏览器鼠标平面正/负挤出，撤销/重做；Ctrl+B 预览、取消和提交；Alt 选边与导航分离。
- UI 平滑/修改器/UV 参数；修改器旋转；应用前缀和撤销；无效参数与坏文件保持源场景。
- JSON 往返、OBJ 求值面和角点法线、MTL 引用完整性；Prefab 存源、编辑、保存、解包。
- WebGL 启动、file:// 离线软件回退及未捕获页面异常。
- `interaction_checks.cjs`：倒角手柄方向、取消、快捷键水平调值、超限数值不提交、限制后反向拖动立即响应，以及重复错误过期和主动消息记录。
- `mesh_edit_checks.cjs`：平滑和 Relax、软影响连通性、法线偏移保存/撤销、F 范围取消、无效参数回退、多个 Mesh 范围隔离、球面倒角角部，以及相机旋转复用求值/GPU 缓冲。

直接诊断接口只用于确定性夹具和算法读取；标作真实输入的项目使用 Playwright 鼠标/键盘。
通过不代表任意凹角倒角、全局自交、全部原型旧工具组合或大场景性能都已验证。
无头浏览器可能采用软件 GPU，不能据此声称独立物理显卡测试。
执行者截图检查不是用户人工验收或独立审查，更不是 Duct 渲染 GPU gate。
