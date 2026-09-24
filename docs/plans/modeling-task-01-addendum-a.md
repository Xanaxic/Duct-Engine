# 任务 01 补充 A：验收结论与裁定（2026-09-24）

本文是 `modeling-task-01-selection-and-operations.md` 的补充，与原文冲突时以本文为准。
只做本文列出的事，不做其他改动。所有改动限于 `labs/modeling_workspace/`。不提交、不 reset。

## 验收结论（PM 在 4387 上的实测）

已通过，不要再改：§1、§2、§4、§5、§6（Extrude 与 Bevel 直接拖动）、Sew、Bridge 单环失败提示
（`Bridge needs 2 or more boundary loops`）、失败后选区与历史不变、Delete、控制台无报错。
Target Weld 入口移除：接受。

未验收：§3 的 Bridge 成功路径（3c、3d、3f）。原因是自测 3 的场景本身退化，不是 Bridge 算法的错，见裁定 1。

---

## 裁定 1：Bridge 自测场景更换，算法与 `validatePolygon` 不许改

原场景中 Step 01 紧贴 Loading platform，两个开口相距太近，桥接四边形必然自交，被拒绝是正确行为。

修改 `task01_acceptance.cjs` 自测 3 的准备步骤，其他步骤保持原样：

1. 重新载入页面，进入 Object 模式。
2. 用真实鼠标在 Hierarchy 中点击 `Step 01`。在 Inspector 的 Position X 输入框中输入 `-5.6` 并按 Enter。
3. 断言 `modelingProbe.state` 里 Step 01 的 position[0] === -5.6，不满足就判失败，不要继续。
4. 点击 Frame all，进入 Modeling 模式，然后按原自测 3(a) 删除 Step 01 face 3（+X 面）和 Loading platform face 5（-X 面）。
5. 删除前必须断言：被选中面的四个顶点（局部坐标）x 全部等于该面应有的值（platform 为 -1.8，Step 01 为 +0.725）。
   如果点中的是顶面或其他面，调整相机，让该侧面正对相机后再点，再断言一次。不许用 probe 直接写选区。
6. 之后照原文执行 3(b)–(f)。

期望：
- 3c：Bridge 成功，对象数减 1，历史 +1，工具不变，Last operation 显示，选区为合并后对象上的 8 条边。
- 3d：Ctrl+Z 后恢复为 2 个对象、8 条边分属两个对象；重做后恢复为 3c 的状态。
- 3f：照原文执行。

**裁定 1b（E1 第 3 条补充）：被拆分的边，其全部子段都算存活元素。**
配对重采样时，被拆成几段的原选中边，映射为拆出来的全部子段，这些子段全部保持选中。
- 子段必须由拆分代码自己记录（哪条原边拆出了哪些新边），通过操作的映射结果返回。不许按索引猜，也不许事后按几何共线反推。
- 此规则适用于所有会拆分选中边的操作，不只 Bridge。
- 3c 期望改为：两个开口的全部边段（未拆分的 4 条 + 被拆边的全部子段）都在合并后的对象上保持选中。
  断言写"选区覆盖两个原开口的全部边段"，不写死 8。
- 3d 不变：撤销后恢复原来的 8 条边，分属两个对象。

如果换场景后 Bridge 仍然报 `The result crosses itself`：不要改算法。在交付说明中写出两个开口各自四个顶点的世界坐标，
以及 `pairedPaths` 给出的配对结果（哪个点对哪个点）。PM 会据此裁定。

---

## 裁定 2：Loop Cut 切到 Edge 域时，其他对象的选区怎么处理（E1 第 2 条的例外）

Loop Cut 成功后，域切为 Edge（E1 第 5 条已允许）。域是全局的，所以其他对象的选区也必须变成 Edge 域：

1. 参与 Loop Cut 的对象：选区 = 全部新环边（按 E1 第 5 条）。
2. 未参与的对象：选区转换规则与用户手动按 `2` 键从当前域切到 Edge 域时完全相同。
   直接调用按 `2` 走的同一个函数，不许另写一套转换逻辑。
3. 如果按 `2` 的现有逻辑是清空选区，就清空，行为保持一致即可。
4. 撤销：恢复 Loop Cut 前的域和全部对象的选区（E1 第 8 条）。
5. E1 第 2 条"未参与对象 components 不动"在此处的唯一例外就是上面第 2、3 条。其他操作仍然不许动未参与对象。

在交付说明中写一行：按 `2` 切到 Edge 时，Face 选区和 Vertex 选区分别变成了什么。

---

## 裁定 3：E1 缺映射清空列表，全部接受

以下 5 种情况按 E1 第 4 条清空该对象的选区，接受：
- Bevel 的边/点选区
- Bevel 缺少面映射时的面选区
- Dissolve 的非边域选区
- Separate 涉及的对象
- 跨域修改 Extrude 的 Last operation 时受影响的对象

本轮不要求补映射。保持现状，不要改。

---

## 裁定 4：迁移 11 个旧验收脚本

按你在交付说明中列出的旧断言 → 新断言迁移。以下全部批准：

| 脚本 | 新断言 |
|---|---|
| bevel、editing、extrusion、workspace | 拖动或模态提交后只出现 Last operation；不存在 Current operation 和底部输入条 |
| bridge、bridge_targets、mesh_operations | 先选区，点击即执行一次；没有持续预览，不需要再次确认；没有 Target Weld 入口 |
| loop_cut | 点击提交后显示 Last operation；没有底部条 |
| multi_object | 复制后原选区保留（R1），不自动切换选区 |
| topology | Ctrl+Alt 环选 = 减选（§1） |

**bridge_targets（3 个对象）：不加执行前的参数入口。改为由输入决定默认方式（代码改动，已授权）。**
- 执行 Bridge 时，如果边界环数量为 2 或偶数，默认 Pairwise；如果为 3 个或以上的奇数，默认 Sequence。
- 执行成功后，Last operation 中的方式下拉框显示实际使用的方式，用户可以改为 Pairwise。
  改为 Pairwise 后环数为奇数则失败，走原有的失败提示，选区与历史保持不变。
- 用例断言：3 个对象执行 Bridge 后，一次成功，历史 +1，Last operation 的方式为 Sequence。

规则：
- 只改断言，使其与新合同一致。不许删掉用例，也不许为了通过而降低检查强度。
- **join（单选时 Ctrl+J 不产生编辑）**：先查原因再动手。
  - 如果是新代码把单对象 Ctrl+J 也执行了，这是 bug，修代码，断言不改。
    期望：只选中 1 个对象时，Ctrl+J 不执行、历史不变，`#status-hint` 显示 `Join needs 2 or more objects`。
  - 如果是断言本身写错，改断言，并在交付说明中写明原因。

---

## 交付

1. 重跑 `task01_acceptance.cjs` 和全部 `*_acceptance.cjs`、`*_checks.mjs`，报告通过数和失败数，每个失败给出一行原因。
2. 交付说明每条裁定写一行：完成、部分完成（缺什么）或未做（原因）。列出所有改动的文件。
3. 截图最多 5 张：3c 提交后、3d 撤销后、Loop Cut 后多对象选区、join 失败提示。

---

## 裁定 5：带参数的操作，默认参数不适用时怎么办（解除 4 个阻塞用例，授权代码改动）

原则：不加执行前参数入口。先执行，再在 Last operation 里修改。按输入推导默认值，推导规则写死在下面：

| 情况 | 行为 |
|---|---|
| Extrude，选中的面构成封闭外壳（区域没有边界） | 默认方式自动用 Individual；Last operation 的方式下拉显示 Individual，可改回 Region（改回后失败，走原失败提示） |
| Dissolve，默认方式因输入失败，而 planar 能成功 | 默认方式自动用 planar，其余同上 |
| Merge By distance，默认阈值下 0 个点可焊 | **不算失败**：提交一条历史，显示 Last operation，`#status-hint` 显示 `Merged 0 vertices · raise Distance in Last operation`；用户在 Last 里调大阈值后重新执行（历史条数不变，E1 第 8 条） |

- 推导只看输入几何，不看上一次用过的参数。
- 其他操作不自动推导。默认参数失败时，仍然走原来的失败路径：选区和历史不变，并显示失败提示。
- 4 个用例的断言改为：执行一次 → 按上表得到的方式或阈值 → 在 Last 中修改为原用例要验证的值 → 检查原有的几何结果。检查强度保持不变。
