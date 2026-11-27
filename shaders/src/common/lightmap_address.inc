#ifndef DUCT_LIGHTMAP_ADDRESS_INC
#define DUCT_LIGHTMAP_ADDRESS_INC

// The vertex stage interpolates receiver coordinates across the entire triangle.
// The fragment chooses a physical page only after that interpolation.
DUCT_LM_F3 LightmapPlaneAddress(DUCT_LM_F2 v, DUCT_LM_U4 grid, DUCT_LM_F2 extent) {
    if (grid.y == 1u && grid.z == 1u)
        return DUCT_LM_F3(v, float(2u * grid.x));
    const DUCT_LM_F2 interior = extent - 2.0;
    const DUCT_LM_F2 count = DUCT_LM_F2(grid.yz);
    const DUCT_LM_F2 coord = v * (count * interior);
    const DUCT_LM_F2 tile = clamp(floor(coord / interior), DUCT_LM_F2(0.0, 0.0), count - 1.0);
    const uint page = grid.x + uint(tile.y) * grid.y + uint(tile.x);
    return DUCT_LM_F3((coord - tile * interior + 1.0) / extent, float(2u * page));
}

#endif
