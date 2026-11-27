# 输入预算与来源约束加固计划

| 项目 | 约定 |
|---|---|
| 状态 | 2026-10-03：已按批准方案施工并完成针对性验证；H11 保留用户人工验收，未提交 |
| 文档角色 | 本专题唯一活跃计划。不另建平行的加固框架、清单或账本 |
| 来源 | 2026-10-02 的仓库复核。原始导出在本计划外，不作为合同 |
| 修订 | 按用户要求以「不影响正常用户」为前提重写方案：修正优先级、去掉会误伤正常输入或与自身矛盾的做法 |
| 角色 | 执行者按项施工并给出实际 diff 与验证结果；产品决定交回用户 |
| 基本冻结 | 正常输入下的现有行为、错误码含义、磁盘格式与公共 API 不因加固而改变 |
| 提交 | 未授权。不提交、不推送，除非用户另行要求 |

## 0. 判据与边界

这 11 项是同一类问题：**当前实现对「正常来源、正常规模」成立，但没有显式上限，也没有把来源约束写进代码。** 这不等于现在有缺陷；缺的是规模或来源超出预期时的确定行为。本文只补这一层，不借加固之名补功能，现有能力范围保持不变。

### 不影响用户的约束

每项方案必须同时满足：

1. **上限远高于真实规模。** 取值写成具名常量，旁边注明依据（真实数据量级或仓库已有先例），不凭感觉给数。
2. **只让超限的那一项失败。** 扫描里一个坏项目只产生一条诊断；不因单项超限让整次操作失败。
3. **能保留的结果就保留。** 扫描里坏项目不影响其他项目入库；取消前已扫到的结果按现有流程处理。
4. **现有调用方默认不变。** 公共函数新增的上限参数默认不限制，只有明确需要的调用点传值。
5. **复用现有错误码和界面反馈。** 不新增 `ErrorCode`，不新增 UI；诊断说清是哪个限制、限值多少、实际多少。
6. **测试覆盖超限路径和正常路径。** 做不到具名常量、明确诊断、测试三条的，不做。

### 不做

- 不引入通用资源预算框架、全局配额管理器或统一限流设施。
- 不改渲染算法、UI 视觉与交互、持久格式、身份模型、资源与线程合同。
- 不为未来猜想加参数或限制；没有真实入口的读取点（如 `VFS::ReadText`，当前无调用方）不动。
- 不用「再检查一次」冒充检查与使用之间的原子性（H3 因此单独处理）。

## 1. 已定的决定

用户授权由执行者参照成熟引擎的做法拍板（2026-10-02）。判断标准：成熟编辑器在同类场景下是否设限、怎么失败；不设限的地方我们也不设，只补会崩溃、会损坏数据或会无界膨胀的点。

| 决定 | 结论 | 依据 | 影响项 |
|---|---|---|---|
| **D1** 扫描规模 | **不设条目上限**，靠现有取消；只给诊断列表封顶（100 条 + 「另有 N 条」计数） | Godot 项目管理器的递归扫描（`ProjectList::_scan_folder_recursive`）同样无条目上限，只有取消标志。用户自己选的目录，扫多大由用户决定；硬上限反而会让大目录用户莫名漏项目。真正无界的是诊断文本，它会被拼进一个反馈框 | H7 |
| **D2** 场景文件上限 | **512 MiB**，并把引用扫描的 64 MiB 场景上限统一到同一常量 | 主流编辑器打开场景不设很低的文件大小上限。512 MiB 与仓库现有 `ReadReferenceFile`、`kMaxFileBytes` 一致，远超真实场景，只拦误选的超大文件。统一后消除「64–512 MiB 场景能打开却无法做删除前引用检查」的不一致 | H5 |
| **D3** DXC 来源 | **随构建部署固定版本到 exe 旁，按完整路径加载，不留 PATH 回退** | Unreal 等引擎随发行版自带 `dxcompiler.dll`，不依赖系统环境。回退会让「哪个版本在编译 shader」重新变得不确定，开发机与用户机行为不一致，正是要修的问题 | H2 |
| **D4** 层级深度 | **不按深度拒绝**，只修判环复杂度和删除时的递归 | 成熟引擎不限制节点层级深度。拒绝会让已有深层级场景打不开 | H4 |
| **D5** 原子写刷盘 | **刷盘**：替换前对临时文件 `FlushFileBuffers`/`fsync` | 不刷盘时断电可能出现「重命名已落盘、数据没落盘」，好文件被替换成空文件，丢的是用户的场景和项目设置。代价是每次保存一次同步落盘；施工时量一次批量资产导入前后耗时，确认可接受 | H1 |
| **H3** 检查与使用窗口 | **登记为已知限制**，不做句柄级改造 | 主流编辑器都不防御本机已有项目目录写权限的攻击者；真改需要重写 `ApplyFile` 与恢复路径，代价与收益不成比例 | H3 |
| **H8** shader 清单 | **不做** | 清单随产品发布并有 sha256 校验，真实规模约 9 KiB；加上限没有真实收益 | H8 |
| **H10** icon atlas | **不做**，只修 startup assets | icon atlas 源已限制在类别目录内，输出路径由开发者通过 CLI 显式给出，现有测试也合法输出到仓库外 | H10 |

## 2. 事实核对

本节记录施工前基点 `2a096e55` 的事实；施工后的状态和验证见 §5。

对照 `2a096e55`。位置以函数为准，行号会随其他任务移动。

| ID | 现状 | 证据位置 |
|---|---|---|
| H1 | 临时名为 `<目标>.tmp-<PID>-<进程内计数>`，用 `std::ofstream(binary\|trunc)` 打开——同名文件已存在时会被截断复用；替换用 `MoveFileExW(REPLACE_EXISTING\|WRITE_THROUGH)` / `rename`，数据本身未刷盘。调用方：外部场景保存、项目配置/模板/索引、编辑器设置、工作区、资产数据库 meta 与写会话暂存。`test_editor_scene_file_io.cpp` 断言不残留 `scene.bin.tmp-` 兄弟文件 | `engine/core/io/atomic_file.cpp` 的 `MakeAtomicTempPath`、`ReplaceWithTempFile`、`WriteBinaryFileAtomic` |
| H2 | 每次反射都按裸名 `LoadLibraryA("dxcompiler.dll")`，走默认 DLL 搜索顺序（含 PATH）；`ShaderModule::Create` 总会反射。`vcpkg.json` 无 DXC；`DuctRuntimeDlls.cmake` 只部署 vcpkg 运行时依赖与 Agility（Agility 已是「拷到 exe 旁固定子目录 + 已知路径加载」）。产品没有 `install()`/CPack，「部署」即构建树里 exe 旁。测试 `IsMissingDxCompiler` 按消息含 `dxcompiler.dll` 判定跳过。默认后端是 Vulkan，只影响选 D3D12 的用户 | `engine/rendering/d3d12/d3d12_shader.cpp` 的 `DxcLibrary::Load`、`ReflectDxil`；`cmake/DuctRuntimeDlls.cmake`；`tests/unit/rendering/d3d12/test_d3d12_shader.cpp` |
| H3 | 逐段查 `symlink_status` 并比内容哈希，随后按路径名重新打开、创建、删除、替换 | `tools/asset_database/project_asset_write_session.cpp` 的 `ContainedPath`、`ReadOptional`、`ApplyFile` |
| H4 | `IsAncestor` 每次构造 `vector` 并 `std::find`，单次 O(d²)；反序列化对每条父边调 `SetParent`，加载整体 O(n·d²)。遇环返回 false。另：`compute_world_transforms` 深度超 256 降级为单位矩阵并记日志；`scene_subtree_snapshot.cpp` 的 `VisitSubtree` 无界递归，删除实体时会走 | `engine/scene/scene_world.cpp` 的 `IsAncestor`、`SetParentInternal`；`engine/scene/scene_serializer.cpp`；`engine/scene/scene_subtree_snapshot.cpp` 的 `VisitSubtree` |
| H5 | `VFS::ReadBinary` 按 `tellg()` 整体分配，唯一上限是 `streamsize`。场景有两条读入口：编辑器打开场景走 `editor_scene_file_io.cpp` 的 `ReadBinaryFile`；启动时项目默认场景走 `editor_scene_binding.cpp` 的 `VFS::ReadBinary`。runtime-app 不加载场景。已有先例（未具名字面量）：`editor_asset_references.cpp` 单文件 512 MiB、聚合 1 GiB、场景引用扫描 64 MiB；`editor_asset_placement.cpp` manifest 64 MiB | `engine/core/io/vfs.cpp` 的 `ReadBinary`；`editor-app/app/workbench/document/editor_scene_file_io.cpp`；`editor-app/app/workbench/document/editor_scene_binding.cpp`；`editor-app/app/product/editor_asset_references.cpp` |
| H6 | `LoadProject` 打开文件后逐行 `getline`，无文件大小上限；`ParseProjectManifest(bytes)` 由 asset_importer 调用，字节已经过上游预算。真实 `.ductproj` 约 200 B | `engine/core/config/project_config.cpp` 的 `ParseProjectFields`、`LoadProject`、`ParseProjectManifest` |
| H7 | `recursive_directory_iterator`（`skip_permission_denied`，逐条检查取消）无条目上限；诊断 `vector` 无上限。默认选项不跟随目录符号链接与 junction（MSVC 实测），不会成环。界面只在 `failedProjects > 0` 或 `indexWarning` 非空时显示「Completed with Issues」，详情把所有诊断拼成一段文本 | `editor-app/app/manager/project_manager/product/project_manager_scan_operation.cpp` 的 `ExecuteScan`；`project_manager_product_session_scan.cpp` 的 `CompleteProjectScan` |
| H8 | 清单逐行读取，每行读产物并算 sha256。仓库清单 8988 B、28 行、**无重复路径**；最大产物 14944 B，合计约 114 KiB。产品随包发布清单，项目配置只能改 `shader_dir` | `engine/rendering/shader_system/shader_library.cpp` 的 `LoadFromPackageRoot`、`ReadBinaryFile`；`shaders/shader_packages.ductshader` |
| H9 | `TraverseNode` 递归遍历 `mChildren`；已有 `maxVertices`/`maxIndices`/`maxWarnings`。Assimp 之前的 `RunGltfPreflight` 只做 16 MiB 大小与 JSON 结构检查，不解析节点图。Assimp 自身的 glTF 导入与 `ValidateDataStructure` 也递归，**本侧加深度检查是否来得及未验证**。编辑器导入资产会走这条路径 | `tools/asset_importer/assimp_mesh_import.cpp` 的 `TraverseNode`；`tools/asset_importer/mesh_import.h`；`tools/asset_importer/gltf_preflight.cpp` |
| H10 | `build_editor_startup_assets.py` 的 `_resolve` 直接拼接，在写文件前使用，校验在写之后。同目录 `check_editor_startup_assets.py` 已有带测试的 `_resolve_repo_path`（POSIX 相对、无 `..`、仍在仓库内），构建脚本尚未导入该函数。icon atlas 的源已限制在类别目录内；输出来自 manifest `output` 或 `--output-atlas`，现有测试传仓库外的绝对临时路径 | `tools/startup_assets/build_editor_startup_assets.py` 的 `_resolve`；`tools/startup_assets/check_editor_startup_assets.py` 的 `_resolve_repo_path`；`tools/ui_icon_atlas/build_editor_icon_atlas.py` |
| H11 | studio 把对象名、文件名插进 `innerHTML`：`panels.js` 大纲与检视器、`chrome.js` 的 `toast(html)`、`files.js` 两处 toast、`app.js` 读数与 HUD；`panels.js` 还直接插入对象 ID 到 `data-obj`/`data-vis` 属性、材质名和 UV 模式到文本位置。数据来自打开/拖入的 `.duct.json` 与 localStorage 自动存档，解析器只检查 ID 是字符串，未限制其 HTML 字符。r3 的名字是内部生成（`Block_NN`），无文件导入。两个开发服务器同步调用 `decodeURIComponent`，非法编码会抛 `URIError` 终止进程 | `labs/modeling_lab/studio/src/ui/{panels,chrome,files}.js`、`studio/src/app.js`、`studio/src/io.js`；`labs/modeling_lab/studio/serve.cjs`、`labs/modeling_lab/r3/serve.cjs` |

## 3. 逐项方案

### H2 — D3D12 DXC 固定版本部署（P1）

真实部署缺口：选 D3D12 的用户能否编译 shader，取决于 PATH 上碰巧有哪个 `dxcompiler.dll`（当前开发机靠 VulkanSDK）。没有就失败，有就可能是任意版本，甚至被同名 DLL 劫持。

**改：**

- `vcpkg.json` 加 `directx-dxc`（`platform: windows`）。
- `cmake/DuctRuntimeDlls.cmake` 的 `duct_copy_runtime_dlls` 与测试路径 `duct_configure_test_runtime_dlls` 把 `dxcompiler.dll`、`dxil.dll` 拷到 exe 旁；`dxil.dll` 按显式路径拷贝（上游 port 的 `Microsoft::DXIL` Release 属性名拼错为 `IMPORTED_LOCATION_RELASE`，不能用 `$<TARGET_FILE>`）。
- `DxcLibrary::Load` 取 exe 目录，用 `LoadLibraryExW(<exe 目录>\dxcompiler.dll, nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32)` 加载；失败消息写出期望的完整路径。按 D3 不留 PATH 回退。随包 DXC 是必需依赖，移除 `test_d3d12_shader.cpp` 中按 `IsMissingDxCompiler` 跳过的逻辑，缺失或加载失败必须令正常反射用例失败。
- 顺带改为进程内加载一次并缓存，不每次反射重复加载。

**不做：** 不调用进程级的 `SetDefaultDllDirectories`——它会改变其他 DLL 的加载，影响面远超本项。

**允许修改：** `vcpkg.json`、`cmake/DuctRuntimeDlls.cmake`、`engine/rendering/d3d12/d3d12_shader.cpp`、`tests/unit/rendering/d3d12/test_d3d12_shader.cpp`。

**验证：** 在 `debug-msvc-vcpkg-ninja-gpu` 上构建并运行 `duct_test_d3d12_shader`，确认 DXC 1.9.2602 的反射结果与现有用例一致，反射用例不得跳过。使用任务自有临时部署目录与独立进程验证：移除该进程 PATH 中的外部 DXC 后，随包 DLL 仍能完成反射；临时目录中缺少 `dxcompiler.dll` 时，即使 PATH 有外部 DXC，也必须明确失败并报告期望路径，不回退、不跳过。各场景用新进程，避免进程内加载缓存掩盖缺失；不移动正在使用的产品 DLL。editor 以 D3D12 后端启动一次。未跑就写「未跑」。

**用户影响：** 选 D3D12 的用户从「看环境碰运气」变为「随构建固定可用」；Vulkan 用户无变化。

### H1 — 原子写：独占创建与刷盘（P2）

**改：**

- 保留 `<目标>.tmp-<PID>-<计数>` 命名（现有测试依赖这个前缀，不需要随机后缀）。
- 用独占创建替代截断打开：Win32 `CreateFileW(CREATE_NEW)`，POSIX `open(O_CREAT | O_EXCL)`。
- 已存在就递增计数重试，次数有具名上限；耗尽后按现有风格返回 `PlatformFailure`，诊断带最后尝试的路径。
- 按 D5，写完数据、替换之前对临时文件句柄 `FlushFileBuffers`（POSIX `fsync`），失败按现有风格返回并删除临时文件。独占创建拿到的就是原生句柄，刷盘直接用它，不再经 `std::ofstream`。
- 目标替换语义不变。本轮仅保证替换前临时文件的数据刷新成功，不新增目录刷盘，也不承诺完整断电持久性；Linux 目录项持久化还需要目录 `fsync`。同步 core 原子写与编辑器文件 IO 的接口注释，准确区分数据刷新和目录项持久化。
- 经后续审查确认并由用户授权：移除资产写会话中没有消费者的 `after` 暂存副本；保留 `before` 备份、journal、最终目标的刷盘和 journal 内的 `afterHash`。按相同输入比较前后耗时，并分项记录原子写成本；不以哈希校验替代恢复所需的旧字节。

**允许修改：** `engine/core/io/atomic_file.{h,cpp}`、`editor-app/app/workbench/document/editor_scene_file_io.h` 的原子写接口注释、`tools/asset_database/project_asset_write_session.cpp` 中的 `after` 副本写入及相关合同；新增测试需在 `tests/unit/core/CMakeLists.txt` 注册。

**验证：** 新增 `tests/unit/core/test_atomic_file.cpp`：

- 预置若干 `<目标>.tmp-<当前 PID>-<n>` 文件后写入仍成功，目标内容正确，预置文件未被改动。
- 正常写入原子替换、不残留临时文件。
- 现有 `test_editor_scene_file_io` 与资产写会话用例保持通过。
- 量一次批量资产导入（写会话暂存会多次调用原子写）前后的耗时，写进交付；明显变慢时报告，不自行取消刷盘。

**用户影响：** 替换前先确认临时文件数据刷新成功，降低数据尚未落盘就替换目标的风险；不将其等同于完整断电恢复保证。同步刷盘的保存与导入耗时影响以实测为准，不预先承诺日常无感。

### H4 — 场景层级判环与子树遍历（P2）

**改：**

- `IsAncestor` 沿 Parent 链直接上行，步数上限取 `world.GetEntityCount()`；找到目标返回 true，`SetParentInternal` 据此拒绝新建环；超出上限说明父链已有环但未找到目标，返回 false，保持现有的有界终止行为。返回 false 不表示调用方拒绝已损坏的父链，本轮不新增该拒绝合同。无分配，单次 O(d)，加载整体 O(n·d)。不改 `SetParent` 的合同、错误码与校验顺序。
- `VisitSubtree` 改为显式栈迭代，访问顺序保持与现在的递归一致（快照内容和撤销数据依赖顺序）。消除删除深层级实体时的栈溢出。

**不做：** 按 D4，不把 256 变成加载或 `SetParent` 的拒绝条件。

**允许修改：** `engine/scene/scene_world.cpp`、`engine/scene/scene_subtree_snapshot.cpp`。

**验证：** `tests/unit/scene/test_scene_world.cpp`、`test_scene_hierarchy_order.cpp` 现有用例通过；`test_scene_serializer.cpp` 补一条深链（如 10000 层）加载用例，确认成功且耗时可接受；新建环用例保持拒绝；`test_scene_subtree_snapshot.cpp` 补深链捕获/删除用例，并确认现有用例的快照顺序不变。

**用户影响：** 加载更快；深层级删除不再崩溃。

### H5 — 场景文件读取上限（P2）

**改：**

- `VFS::ReadBinary` 加可选 `maxBytes` 参数，默认不限制；超限在分配前返回 `InvalidData`，诊断带虚拟路径、限值与实际大小。
- 场景侧定义具名常量 512 MiB（D2）。编辑器 `ReadBinaryFile` 同样增加可选 `maxBytes` 参数，默认不限制，分配前检查上限；`editor_scene_document_controller.cpp` 的 `OpenScene` 调用它时显式传入场景常量，`editor_scene_binding.cpp` 的启动默认场景读取也向 `VFS::ReadBinary` 显式传入该常量。
- `editor_asset_references.cpp` 的场景引用扫描上限从 64 MiB 改用同一常量；该文件的单文件 512 MiB、聚合 1 GiB 两个字面量顺带具名，取值不变。
- 其他 `ReadBinary` 调用方（资源注册表、manifest 挂载、资产放置）不传参，行为不变。

常量只在已有的 `editor-app/app/workbench/document/editor_scene_file_io.h` 中定义，由打开场景、启动默认场景和场景引用扫描共同引用；不复制同值常量，不靠注释互指维持一致，也不为一个常量新建共享头。

**允许修改：** `engine/core/io/vfs.h`、`engine/core/io/vfs.cpp`、`editor-app/app/workbench/document/editor_scene_file_io.{h,cpp}`、`editor-app/app/workbench/document/editor_scene_document_controller.cpp`、`editor-app/app/workbench/document/editor_scene_binding.cpp`、`editor-app/app/product/editor_asset_references.cpp`。

**验证：** `tests/unit/core/test_vfs_read_errors.cpp` 与 `tests/unit/editor_app/scene/test_editor_scene_file_io.cpp` 均显式传入小上限，覆盖恰好等于上限、超过一字节及不传上限的回归；不写 512 MiB 文件。核对两个产品读取调用点显式传入同一个场景常量，引用扫描也消费该定义，避免只有底层测试设限、产品漏传。

**用户影响：** 只有超过 512 MiB 的场景被拒绝，并收到说明大小的错误，不再尝试整块分配；64–512 MiB 的场景从此也能做删除前引用检查。

### H6 — 项目清单大小上限（P2）

**改：** 具名常量 1 MiB（真实清单约 200 B）。`LoadProject` 只打开一次文件，以二进制方式有界读取，最多读取上限加一字节；确认未超限后，才将实际读到的内容交给现有字段解析器，不能只靠打开前的 `file_size` 检查。`ParseProjectManifest` 在复制字节或构造解析流前检查 `bytes.size()`。两入口超限均返回 `FileCorrupted`（与本文件其他解析错误一致），诊断带路径、限值和已知大小；有界读取只知道下界时写明「至少上限加一字节」，不为取得精确总大小继续读。这样文件在检查后增长也不能突破读取预算，无需另加行长上限；打开与读取失败仍保留既有错误语义。

不依赖 D1：超大清单本身就是一个无效项目，扫描里自然成为一条单项目诊断，不影响其他项目。

**允许修改：** `engine/core/config/project_config.cpp`。

**验证：** `tests/unit/core/test_project_config.cpp` 补两个入口恰好 1 MiB、超过一字节与超长单行用例，确认超限在字段解析前失败；核对文件入口实际读取量最多为上限加一字节。现有兼容样例（含换行处理）保持通过。

**用户影响：** 无。

### H7 — 项目文件夹扫描诊断封顶（P2）

**改（按 D1）：**

- 存储的诊断最多 100 条（具名常量），之后只计数；`ScanResult` 加一个省略计数，`CompleteProjectScan` 在详情末尾追加「另有 N 条未列出」。
- 不设条目上限、深度上限：大目录由用户用现有取消结束；默认迭代不跟随目录链接，不会成环。
- 不新增界面，不改取消、阶段与提交流程。

**不做：** 整次失败；为测试给扫描加可注入的上限参数（诊断上限用真实常量构造 101 个坏项目即可覆盖）。

**允许修改：** `editor-app/app/manager/project_manager/product/project_manager_scan_operation.{h,cpp}`、`project_manager_product_session_scan.cpp`。

**验证：** `tests/unit/editor_app/project_manager/test_project_manager.cpp` 补用例：101 个以上坏 `.ductproj` 时诊断封顶、省略计数正确、有效项目照常导入、`failedProjects` 仍是全部失败数。现有扫描用例保持通过。

**用户影响：** 正常目录无变化；大量坏项目时反馈详情不再无限长。

### H10 — 启动资产工具路径校验（P2）

**改：** `build_editor_startup_assets.py` 从 `check_editor_startup_assets.py` 补充导入 `_resolve_repo_path`，删掉 `_resolve`，所有写前解析改用该函数并传入对应字段标签，越界在写文件前失败并指出那个值。

icon atlas 按 §1 不做。

**允许修改：** `tools/startup_assets/build_editor_startup_assets.py`。

**验证：** `tools/tests/test_editor_startup_assets.py` 补越界用例并确认现有生成结果不变。

**用户影响：** 无；仅影响仓库维护者手改 manifest 写错路径的情况。

### H3 — 资产发布：检查与使用（已知限制）

**处置：** 在 `project_asset_write_session.cpp` 文件头写清「路径名在检查与使用之间可被替换；触发需本机已有项目目录写权限；真消除需要句柄级改造」。**不做半套**：把 `symlink_status` 挪近不会缩小窗口，只会让代码看起来更安全。

**将来若要真做：** 校验后保持目录/文件句柄，创建、删除、替换都经句柄完成，`ApplyFile` 与恢复路径成对改；另立专项。

**验证：** 现有 `tests/unit/tools/test_project_asset_write_session.cpp` 保持通过。

### H8 — shader 包清单（不做）

原方案的「同一产物复用」前提不成立（清单无重复路径）。清单随产品发布并有 sha256 校验，真实规模约 9 KiB、单产物最大约 15 KiB；按 §1 不加上限，代码不动。

### H9 — Assimp 深层级（P3，先实验）

**先实验：** 构造一条深链 glTF（如 10 万层节点）走编辑器导入路径，确认崩在 Assimp 内部还是 `TraverseNode`。

**再按结果改：**

- 崩在 Assimp 内部：在 `RunGltfPreflight` 里用节点 `children` 计算最大深度，超过具名上限返回 `InvalidData`。
- 只崩在本侧：`TraverseNode` 改显式栈迭代，并加具名深度上限。

取值先量现有 glTF/GLB 资产的最深链，留足余量。

**允许修改：** 实验已确定崩在 Assimp 内部，修改 `tools/asset_importer/gltf_preflight.cpp`。后续审查返工经用户授权：复用 `tools/asset_manifest_io/gltf_source_description.{h,cpp}` 的 JSON 实现归属，直接在 DOM 上迭代校验环、索引与最长路径，导入器持有 256 层策略；拒绝 `nodes` / `children` 重复键；GLB JSON chunk 与 `.gltf` 共用 16 MiB 预算，BIN 不受此预算限制；同类解析歧义的重复 JSON chunk 也须拒绝。恢复 Draco 扫描器原行为，删除 importer CMake 中无消费者的 nlohmann 直接依赖，不放宽包含门禁。

**验证：** `tests/unit/tools/test_mesh_import_core.cpp` 补深链用例；现有导入用例保持通过。

### H11 — Modeling Lab 输入处理（P3）

**改：**

- studio 加一个 `escapeHtml`，覆盖所有流入 `innerHTML` 文本和带引号属性位置的外来字符串，包括对象名、文件名、对象 ID（`data-obj`/`data-vis`）、材质名、UV 模式及外来错误文本；统一处理 `&`、`<`、`>`、双引号和单引号，不能只保护显示名称。`toast` 调用方转义插值部分，保留自身固定标记；持久化值不改成转义后的文本，属性读取仍应得到原 ID。
- 两个 `serve.cjs` 把 `decodeURIComponent` 包进 `try/catch`，失败返回 400。
- r3 名字为内部生成，不改。

**允许修改：** `labs/modeling_lab/studio/src/ui/{panels,chrome,files}.js`、`studio/src/app.js`、`labs/modeling_lab/studio/serve.cjs`、`labs/modeling_lab/r3/serve.cjs`。

**验证：** 手工：通过导入和自动存档恢复，分别验证对象名、文件名、材质名、UV 模式中的 HTML 片段与对象 ID 中的引号/标签片段只作为文本或属性值保留，不生成额外元素或事件属性；原 ID 的选择、显隐仍可用，正常名称与 toast 固定标记显示不变。请求 `/%E0%A4%A` 返回 400 且服务器存活。labs 无自动化门禁，需写明验收人。

## 4. 构建与验证

- 日常构建 `debug-msvc-vcpkg-ninja` → `build/debug-msvc-ninja`；CTest 用 `debug-msvc-ninja-no-benchmark`。
- H2 的 D3D12 门禁用 `debug-msvc-vcpkg-ninja-gpu`，未跑就写「未跑」。
- 相关检查：`python tools/check_clang_format.py`、`python tools/check_error_policy.py`（新增错误路径必过）、`python tools/check_include_boundaries.py`（新增跨模块包含时）；文档改动跑 `seiso check`。
- 长构建与测试用 `tools/run_with_watchdog.ps1`，不重叠启动同一构建树的 Ninja 构建。
- 提交按 Conventional Commits，且需用户授权。

## 5. 进度

施工基点为 `2a096e55`，实际验证对象为当前未提交工作树；未提交、未推送。后续审查授权的 H1、H9 返工范围已合入对应条目，其余决定不变。

| ID | 项 | 优先级 | 状态 | 验证 / 待闭合 |
|---|---|---|---|---|
| H2 | D3D12 DXC 固定版本部署 | P1 | 完成 | GPU 预设 5/5 shader 测试，无跳过；独立进程正反部署验证通过；Editor D3D12 启动及有序退出通过 |
| H1 | 原子写：独占创建与刷盘 | P2 | 完成 | Windows、WSL Ubuntu 24.04 各 3/3；编辑器文件 IO 8/8；移除 after 后写会话 27 项及发布边界恢复 4 项通过；导入耗时见下 |
| H4 | 场景层级判环与子树遍历 | P2 | 完成 | 10000 层加载 481 ms；4096 层捕获/删除、既有顺序及判环回归通过 |
| H5 | 场景文件读取上限 | P2 | 完成 | 等于上限、超一字节、默认不限均通过；两个产品读取入口及引用扫描消费同一常量 |
| H6 | 项目清单大小上限 | P2 | 完成 | 文件/字节入口的 1 MiB 边界、超长单行、显式 CRLF 及兼容样例通过 |
| H7 | 项目文件夹扫描诊断封顶 | P2 | 完成 | 103 个坏项目 + 1 个有效项目；保留 100 条、省略 3 条；产品反馈显示省略计数 |
| H10 | 启动资产工具路径校验 | P2 | 完成 | 16/16 Python 测试；7 类路径越界均在写入前拒绝，正常产物字节不变 |
| H3 | 资产发布：检查与使用 | 已知限制 | 按方案完成 | 文件头记录限制；资产写会话回归通过；未宣称消除路径替换窗口 |
| H9 | Assimp 深层级 | P3 | 完成 | 确认 Assimp 内部栈溢出，预检按 256 层设限；19/19 导入用例通过，含重复键、重复 JSON chunk 与 JSON 预算；真实发布入口拒绝 10 万层而不崩溃 |
| H11 | Modeling Lab 输入处理 | P3 | 实现与技术验证完成，待人工验收 | Chrome 实际拖入、保存、恢复、原 ID 选择/显隐通过；两个服务器非法编码返回 400 后仍可访问；人工验收人：用户（待签核） |
| H8 | shader 包清单 | — | 按决定不做 | icon atlas 输出规则也保持原合同 |

验证摘要（2026-10-02 至 2026-10-03）：

- 日常预设按相关具名目标构建通过，包括 `duct_editor`、`duct_asset_importer` 和对应测试。VFS、项目配置、场景、项目管理器与编辑器文件 IO 的作用域回归为 213/213；最后补充的产品反馈检查单独通过。没有用全仓测试替代作用域验证。
- 审查返工后的相关回归分段完成：项目配置 25、子树快照 31、资产数据库/写会话 84、导入工作流集成 64、导入核心 19，共 223 个不同用例通过。首次组合运行在 H9 的回调性能问题处被 watchdog 停止，未把该次整轮报告为通过；修正后重跑受影响导入集成及核心用例。最后补充的 GLB 重复 chunk 回归先复现失败，再与全部 19 项导入核心用例一起通过。
- H1 初次刷盘改动的同输入比较为 **0.884 s → 2.042 s（+131%）**。返工前重测当前基线为 1.910 s；分项计时暴露明显磁盘波动，普通顺序复测不足以稳定估计收益。因此另用同一版 H9、仅 `after` 写入不同的两个构建，按 `有、无、无、有` 顺序循环 3 次，每批 12 个相同最小 GLB、每批新项目，各运行 6 批且不重叠构建/测试。中位数为 **2.087 s → 1.494 s（减少 28.4%）**；有副本原始值 `[3.202, 2.315, 3.392, 1.860, 1.834, 1.819]`，无副本 `[1.375, 1.731, 2.116, 1.352, 1.583, 1.405]` 秒。所有观测保留，没有筛掉慢批次；本机小文件样本不能外推所有资产，也不能与最早 0.884 s 跨阶段推算最终增幅。
- H1 的临时计时覆盖每次原子写的完整过程（创建、写入、刷盘、替换，不是单独的刷盘时间），测完已从生产代码移除。每批原子写调用由 167 次降至 107 次，删除的 60 次全部为 `after`，每批减少约 115 KiB 冗余数据。剩余写入仍保留数据刷新；分项中位数与波动范围见下表。
- H4 的 10000 层测试完整用例为 43.129 s，包含构造与保存；`Serializer::Load` 单独记录为 **481 ms**，不将完整用例耗时误报成加载时间。既有世界校验仍会沿父链检查，本轮未扩展为另一套层级验证算法。
- H9 在编辑器与 CLI 共用的 `ImportProjectAsset` 路径上，以 CDB 捕获 10 万层输入的 `0xC00000FD`，栈位于 Assimp `glTF2::Node::Read` / `LazyDict<Node>::Retrieve`。量得本机既有 Assimp glTF2 测试资产 52 个有效图，最深 20 层；128、256 层实际导入成功。返工后 JSON 解析归 `asset_manifest_io`，Draco 扫描器恢复原样，importer 删除 nlohmann 直接依赖。库的普通 DOM 回调在节点结束时扫描父数组，10 万节点实验触发超时；现逐节点移动 `children` 数组并丢弃临时节点 DOM，避免累积扫描，保持一次 JSON 解析和迭代图校验。深链测试约 3.26 s；实际项目发布入口以 `InvalidData` 拒绝 10 万层，未创建产物。
- H9 重复键已运行复现：`nodes` / `children` 均出现 nlohmann 选择浅根而 Assimp 读 257 层，交换重复键顺序后结果交换。新回归覆盖两种顺序及转义键名，在进入 Assimp 前拒绝；环、索引、宽而浅的图、无关 metadata 保持覆盖。GLB JSON chunk 16 MiB 上限在分配前检查，等于上限可读，大 BIN 配小 JSON 可读。自查还确认预检曾取最后一个 JSON chunk、Assimp 取第一个；已拒绝重复 JSON chunk，避免检查和导入选中不同图。
- H2 隔离进程验证：随包 DXC 存在且 PATH 只有系统目录时，3 项反射通过；随包 DXC 缺失但 PATH 有外部 DXC 时，3 项均按预期失败并报告完整路径。Editor 运行日志确认 D3D12 后端和 UI 初始化；进程模块表确认加载 exe 旁 DXC，退出报告 GPU runtime healthy。
- H11 技术验证由 Codex 执行：真实文件拖入与 localStorage 恢复均保留原值，未生成注入元素/事件属性；保存仍写原始字符串，toast 固定标记保留，浏览器脚本错误为 0。已查看导入与恢复截图；这不是用户人工签核。
- `clang-format 22.1.4` 对改动 C++ 文件检查通过；错误策略检查（1137 个生产源文件）、包含边界检查（1629 个源文件）、相关文档 `seiso check`、`git diff --check` 通过。本次只统一改动文件的换行。因 importer CMake 去掉直接 JSON 依赖，已运行 archmap check、generate、check --generated，生成物无差异；工具测试 13/13 通过。

原子写分项（每批 12 个新资产，毫秒；有副本 3 批，无副本 6 批）：

| 类别 | 每批调用数：有 → 无 | 有副本中位数 | 无副本中位数 | 无副本观测范围 |
|---|---|---|---|---|
| 源包输入暂存 | 12 → 12 | 107 | 294 | 101–674 |
| before 备份 | 11 → 11 | 66 | 214 | 66–449 |
| after 副本 | 60 → 0 | 490 | 0 | 0 |
| journal | 24 → 24 | 149 | 150 | 140–152 |
| 最终目标 | 60 → 60 | 468 | 461 | 456–1548 |

这些分项显示 `after` 是可直接删除的工作；其他类别存在明显抖动，不能据此归因操作系统或磁盘原因。中位数来自不同批次，不应相加当作某一批总耗时。

原始日志、深链输入、导入计时、浏览器检查脚本与截图均在忽略目录 `build/verification/engine-hardening/`。关键文件为 `import-timing-{before,after}.json`、`deep-scene-final.xml`、`gltf-depth-survey.json`、`deep-import-cdb.log`、`dxc-shader-final.xml`、`dxc-isolation/result-final.json`、`editor-d3d12/{stdout-final.log,loaded-dxc.json}`、`studio-verification.json`。这些是本次运行材料，不是新的产品工具或长期合同。

返工证据另见同目录的 `import-timing-paired.json`、`write-timing-summary.json`、`write-timing-profile-*.json`、`duplicate-key-probe/result.log`、`import-rework-product-entry.json`、`mesh-rework-final.xml` 及 `rework-tests/`、`import-rework-final-tests/` 日志。`import-timing-rework-after.json` 曾与写会话测试并行，不用于性能结论；随后隔离复测仍有抖动，最终结论使用完整交错测量。

**摩擦/缺口：** 冗余副本已移除，必要刷盘仍有成本，分项观测存在明显磁盘耗时波动；H3 路径检查/使用窗口仍是已知限制；H11 尚需用户人工验收。深层快照的既有全世界父链校验成本未在本轮扩展处理。任务自有 `build/debug-msvc-ninja-gpu/` 的递归清理此前被自动审批拦截（仅返回 `blocked by policy`），目录保留，本轮未绕过重试。
