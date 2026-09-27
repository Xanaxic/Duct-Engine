# Modeling Lab R3 · Story 1

This standalone browser prototype implements the room with a door from story 1. It does not load R2 code.

## Run

```powershell
cd labs/modeling_lab/r3
npm install
npx playwright install chromium
node serve.cjs
```

Open `http://localhost:4390`. The server uses only local files and the installed Three.js package.

## Automated checks

```powershell
node tests/geometry.mjs
node tests/story1.cjs
node tests/shell-parity.cjs
node tests/viewport-look.cjs
node tests/hollow-feel.cjs
node tests/overlay-follow.cjs
node tests/arrange.cjs
node tests/isolation.cjs
node tests/components.cjs
node tests/usability.cjs
```

The browser check starts its own server, uses mouse and keyboard input, and writes screenshots to `test-output/`.

## Manual story 1 checklist

Run this checklist yourself; automated checks are separate from visual acceptance.

1. Press `B`. Drag a base in the viewport, release, then enter `3.2`, `Tab`, `4`, `Tab`, `6.4`, `Enter`.
   Confirm `Block_01` appears with dimensions `4.00 × 6.40 × 3.20 m`.
2. Click `Hollow`; inspect the dashed inner shell preview and confirm with `Enter`. Check `Faces 12`.
3. Click `Opening`. Hover the visible front wall and drag upward from its bottom edge. Check that the status says `door`.
4. Confirm. Change Width to `1.12` and Height to `2.24` in LAST OPERATION. Check the opening and `Status Valid`.
5. Drag `Concrete` from Materials onto one wall face. Check only that face changes.
6. Press `Ctrl+Z` three times and check the solid six-face block. Press it once more and check the empty scene.
7. Press `Ctrl+Y` four times and check the door and material return. Also try `Ctrl+Shift+Z` for redo.
8. Try `Tab` to enter Modeling, `3` for Face, `Shift+click` and `Ctrl+A` for selection, and `F` to frame it.
9. Toggle `Tris`. Hold right mouse and use WASD/QE to fly; use Shift to accelerate, right mouse plus wheel to change speed,
   middle mouse to orbit, Shift+middle to pan, and the wheel alone to dolly. Repeat while a verb is active;
   `Esc` should cancel the preview.
10. Compare the shell region by region with `../prototype/duct_modeling_r2_preview.png`: title, project, mode,
    rail, toolbox, viewport header, right panel, asset dock, and status bar.

## Hollow 人工检查清单

1. 未选中物体时悬停 Hollow，检查 tooltip 为 `Hollow: select one or more boxes`；点按钮后状态栏显示同样原因。
2. 按 `B` 建一个盒体并选中，点 Hollow。检查初始厚度 `0.16 m`、半透明外壳、白色虚线内壳、16 px 橙色跟随点、标签和按钮 `.active`。
3. 首次移入视口应保持 `0.16 m`；沿测量线移动约 20 px 后厚度应缓慢变化，不应立刻撞到上限。按住 `Ctrl` 再移动，检查临时取消吸附；移出并重新进入视口不应跳变。
4. 输入 `0.64`，再在视口移动鼠标，检查厚度不再跟随；按 `Esc` 应取消，盒体仍为实心。把鼠标放在 Toolbox 上按 `H`，再进视口，检查与点按钮相同。
5. 再次进入 Hollow，视口内左键按下或按 `Enter` 确认。检查外壳不透明、内壳虚线保留、按钮不再 `.active`、12 px 橙色手柄与 `Hollow applied` 状态栏。
6. 按住右键飞行并用 `Shift` + 中键平移，检查手柄和尺寸标签紧跟盒体。小幅拖动手柄时厚度应缓慢变化；松开后检查 LAST OPERATION 同步更新且没有新增历史步。
7. 再拖动手柄时按 `Esc`，检查厚度回到本次拖动前；随后在视口别处左键按下，检查手柄和内壳虚线消失，结果保留。
8. 撤销、重做或启动新动词，检查已完成态结束。悬停已 Hollow 盒子的 Hollow 按钮，检查 tooltip 指出 `Block_01 is not a solid box`。

## P1 人工检查清单

1. 按 `B` 建两个分开的盒体。点第一个，`Shift` 点第二个，再 `Shift` 点第一个；检查多选和主对象亮橙描边。
2. 从空白处拖框选两个盒体，点空白清空；再点一次空白，撤销历史不应新增。按 `Ctrl+A` 全选。
3. 按 `W`，拖 X 箭头和平面方块；检查吸附到网格。拖动时按 `Ctrl` 取消吸附、按 `Shift` 精细移动、按 `Esc` 恢复。
4. 按 `E` 拖圆环，检查 15° 吸附；按 `R` 拖单轴方头和中心方块，检查单轴与等比缩放。切 World / Local 看轴向。
5. 在 Inspector 输入 Position、Rotation、Scale 数字，检查实时变化；`Enter` 提交、`Esc` 撤销、拖 X/Y/Z 标签连续调值。
6. 按 `Ctrl+D` 复制多选，检查副本沿 X 偏移且编号顺延；按 `Delete` 或 `X` 删除副本，再用撤销 / 重做恢复。
7. 选中一个盒体按 `/`，检查 Hide；顶栏切 Ghost，检查其他盒体灰色半透明且不能点中。中键拖动绕专注集合转、滚轮推拉，再按 `/` 退出。
8. 选中盒体按 `F` 对准；空选区按 `F` 或 `/` 时，检查相机不跳动且 `/` 给出状态提示。
9. 在 Inspector 旋转盒体后做 Hollow，移动另一盒体后做 Opening；动词调整中按 `W`，检查工具和物体都不变。

## Known limits

Only the abilities through P2 are active. Later tools stay visible and disabled with the tooltip `Not in R3`.
This is a lab prototype; it does not integrate with the editor or engine. See `ISSUES.md` for unspecified cases and choices.

## P2 人工检查清单

1. 空场景按 `Tab`，检查仍在 Object，状态栏提示 `Modeling · select a mesh first`。
2. 建两个盒体，只选一个。Object 下点它的面、按 `1/2/3`，检查没有组件高亮；按 `Tab`，另一盒体变灰且不可选。
3. Modeling 下点顶面、`Shift` 点侧面；按 `2` 检查选中 7 条边，按 `1` 检查 6 个点。`Tab` 往返后选区仍在。
4. 在空白处拖框，检查只选可见组件；悬停点、边、面时检查黄色预高亮。试 `Alt` 点边、`Ctrl+Alt` 点边、`L` 与 `Ctrl+A/I`。
5. 选顶面，按 `G`、`Z`，输入 `0.32`、`Enter`。检查顶面升高，回 Object 后撤销应自动回 Modeling。
6. 选一组组件，试 `W/E` 的三维手柄与左侧 Scale 竖条按钮；按 `R` 检查进入模态旋转，`Esc` 取消。
7. 选顶面按 `X`，选 Faces，检查开口；撤销后选顶边按 `X`、Dissolve Edges，检查不共面时给出 skipped 提示。
8. Object 下拖 Concrete 到单个面，检查只改悬停面；Modeling 下选多面后拖材质，检查只改所选面。
9. 选中盒体按 `/`，在专注时用滚轮和中键导航，按 `Tab` 往返，按 `/` 退出后检查普通绕转中心恢复。

## Modeling 可用性复查

1. 建盒体后按 `Tab`、`2`：未选择时也应看到边；按 `1` 应看到顶点。悬停为黄色，选中为橙色。
2. 点一条边，移开鼠标后点 Toolbox 的 Linked；选区应扩展到连通部分，不依赖鼠标留在模型上。
3. 选一个面，按 `G Z 0.32`；在选区附近看到轴、数值和单位。点模式栏不能中途切换；`Esc` 恢复原形。
4. 按 `W` 拖 XY 方块，观察移动只在 XY 平面；旋转物体后切 Local，检查箭头方向和实际位移一致。
5. 点左侧 Scale，拖中心手柄一小段，模型应逐渐缩放；拖动中按 `Esc`，松鼠标后仍保持原状。
6. 移动预览中用右键、中键或滚轮导航，结束导航后应保持预览；按住右键时 `Esc` 仍能取消。
7. 按 `X` 打开删除菜单，点其他控件只关闭菜单；再点一次才操作该控件。

`usability.cjs` 在 1920×1040 和 1366×768 用真实鼠标键盘检查这些路径，并保存视口截图。
