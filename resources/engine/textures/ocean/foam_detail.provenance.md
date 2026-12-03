# Ocean foam detail

- Source: [OpenGL-Engine at `28e730a`](https://github.com/Xanaxic/OpenGL-Engine/blob/28e730ae97c6e1b8dafd016c6c2c207dae632cc2/assets/textures/ocean/foam_detail.png), `assets/textures/ocean/foam_detail.png`.
- `foam_detail.png` is the unchanged 512 × 512 source. Its mean red channel is 0.411347 on the linear UNorm scale; the ocean's variance-preserving sampler uses the source shader's 0.411 constant.
- `foam_detail.ducttex` stores a linear RGBA8 base and ten total mip levels from successive 2 × 2 box averages. Ocean uploads the mip chain on first use.
