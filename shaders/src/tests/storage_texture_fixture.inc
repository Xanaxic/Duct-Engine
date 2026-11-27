// Pack the five mip images consecutively in row-major order.
uint MipWidth(uint mip) { return 32u >> mip; }

float2 MipUv(uint index, out uint mip) {
    for (mip = 0u; mip < 4u; ++mip) {
        uint width = MipWidth(mip);
        if (index < width * width)
            break;
        index -= width * width;
    }
    uint width = MipWidth(mip);
    return (float2(index % width, index / width) + 0.5) / float(width);
}
