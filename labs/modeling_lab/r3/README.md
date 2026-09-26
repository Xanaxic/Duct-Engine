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

1. 打开页面，未选中物体时悬停 Hollow：tooltip 应是 `Hollow: select one or more boxes`；点击后状态栏显示同文案。
2. 按 `B` 建一个盒体，选中它并点击 Hollow。把鼠标从按钮移到视口各处，厚度保持 `0.16 m`，外壳半透明，内壳白色虚线可见。
3. 找到靠近盒体顶边的橙色圆形手柄，拖动并松开。厚度应随拖动改变，松开后仍是预览；点视口空白处才确认。
4. 撤销 Hollow，把鼠标停在视口内按 `H`，向右移动 100 px。厚度应为 `0.64 m`；按 `Esc`，盒体恢复实心。
5. 再点 Hollow，在 LAST OPERATION 的 Thickness 框输入 `0.32`。预览和手柄标签应立即变成 `0.32 m`；按 `Enter` 才确认。
6. 确认后在视口空白处拖动，不应再生成盒体；撤销一次应显示可编辑的 Block 操作，再撤销一次，LAST OPERATION 应隐藏。

## Known limits

Only the abilities in R3 §1 are active. Other tools stay visible and disabled with the tooltip `Not in R3`.
This is a lab prototype; it does not integrate with the editor or engine. See `ISSUES.md` for unspecified cases and choices.
