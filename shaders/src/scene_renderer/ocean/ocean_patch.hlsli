struct OceanPatch {
    // Scalar coordinates keep the structured stride at 20 bytes in DXIL and SPIR-V.
    float originX, originZ;
    float patchSize;
    uint lodLevel;
    uint coarseEdges;
};
