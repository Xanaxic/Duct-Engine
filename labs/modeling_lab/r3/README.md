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
   middle mouse to pan, and the wheel alone to dolly. Repeat while a verb is active; `Esc` should cancel the preview.
10. Compare the shell region by region with `../prototype/duct_modeling_r2_preview.png`: title, project, mode,
    rail, toolbox, viewport header, right panel, asset dock, and status bar.

## Hollow 人工检查清单

1. 未选中物体时悬停 Hollow，检查 tooltip 为 `Hollow: select one or more boxes`；点按钮后状态栏显示同样原因。
2. 按 `B` 建一个盒体并选中，点 Hollow。检查初始厚度 `0.16 m`、半透明外壳、白色虚线内壳、16 px 橙色跟随点、标签和按钮 `.active`。
3. 首次移入视口应保持 `0.16 m`；沿测量线移动约 20 px 后厚度应缓慢变化，不应立刻撞到上限。按住 `Ctrl` 再移动，检查临时取消吸附；移出并重新进入视口不应跳变。
4. 输入 `0.64`，再在视口移动鼠标，检查厚度不再跟随；按 `Esc` 应取消，盒体仍为实心。把鼠标放在 Toolbox 上按 `H`，再进视口，检查与点按钮相同。
5. 再次进入 Hollow，视口内左键按下或按 `Enter` 确认。检查外壳不透明、内壳虚线保留、按钮不再 `.active`、12 px 橙色手柄与 `Hollow applied` 状态栏。
6. 按住右键飞行并用中键平移，检查手柄和尺寸标签紧跟盒体。小幅拖动手柄时厚度应缓慢变化；松开后检查 LAST OPERATION 同步更新且没有新增历史步。
7. 再拖动手柄时按 `Esc`，检查厚度回到本次拖动前；随后在视口别处左键按下，检查手柄和内壳虚线消失，结果保留。
8. 撤销、重做或启动新动词，检查已完成态结束。悬停已 Hollow 盒子的 Hollow 按钮，检查 tooltip 指出 `Block_01 is not a solid box`。

## Known limits

Only the abilities in R3 §1 are active. Other tools stay visible and disabled with the tooltip `Not in R3`.
This is a lab prototype; it does not integrate with the editor or engine. See `ISSUES.md` for unspecified cases and choices.
