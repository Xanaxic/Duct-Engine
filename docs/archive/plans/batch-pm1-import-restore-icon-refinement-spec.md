# PM1 Import / Restore Icon Refinement Spec

## Status

Completed and archived (2026-07-26). The approved SVG geometry is present in both source assets,
the generated atlas is current, and the existing semantic roles remain on the product path.

## Objective

Replace the Project Manager Import icon and custom-window Restore icon with clearer 20 px
regular-line glyphs that follow the Duct functional-icon standard. The semantic roles, manifest
entries, atlas ordering, and runtime drawing APIs remain unchanged.

## Scope

- Update `resources/source/design/icons/20/icon-import-20-regular.svg`.
- Update `resources/source/design/icons/20/icon-window-restore-20-regular.svg`.
- Regenerate the editor icon atlas and provenance through the existing generator.
- Rebuild and launch the Project Manager visual preview for manual comparison.

No other icon, widget layout, window metric, color token, role, or runtime interface changes are in
scope.

## Shared Visual Contract

- Canvas and view box: `20 x 20`.
- Style: regular outline, not filled.
- Source color: neutral white `#FFFFFF`; runtime tint remains authoritative.
- Main stroke: `1.5 px` with round caps and round joins.
- Background: fully transparent.
- Geometry stays inside the Duct 20 px safe area and remains readable at 1x rasterization.

## Import Icon

The current right-pointing arrow resembles Export. Replace it with a centered downward arrow
entering a rounded rectangular container:

- the arrow stem is vertically centered on `x = 10`;
- the arrow tip terminates inside the container rather than below it;
- the container top edge is split around the arrow stem so overlapping strokes do not create a
  bright knot;
- left/right padding and the arrow head are optically balanced at 20 px.

This preserves the user's supplied import reference while translating it to Duct's regular-line
language.

## Restore Icon

Keep the front/back-window metaphor but redraw it as two offset regular-line windows:

- the front window is the dominant complete rounded rectangle;
- the rear window shows only its unobscured top, right, and short edge segments;
- rear-segment centerlines stop at least `2.5 px` before the nearest front-window centerline,
  leaving a nominal `1 px` transparent gap between the two `1.5 px` strokes;
- the two silhouettes remain recognizably offset without merged corners or doubled-bright strokes.

The filled reference is used only for geometry and spacing; Restore remains consistent with the
existing Minimize, Maximize, and Close outline controls.

## Asset Flow And Failure Behavior

The real path remains:

`source SVG -> editor icon generator -> generated PNG/provenance -> ImGui backend atlas upload ->`
`UiIconRegistry semantic role -> Project Manager / window chrome draw`.

Generator or build failures remain explicit. No fallback glyph, hard-coded UV, or product-local
replacement path is introduced.

## Verification

1. Run the editor icon generator and `--check` mode.
2. Run the generator unit tests.
3. Confirm the generated atlas retains the same semantic entries and atlas dimensions.
4. Build the editor and relevant UI tests with the MSVC + Ninja preset.
5. Run the relevant icon/runtime/widget tests.
6. Launch `duct_editor.exe --pm-visual-preview` and manually inspect Import and Restore at normal
   scale, including the Restore separation and Import arrow/container alignment.
