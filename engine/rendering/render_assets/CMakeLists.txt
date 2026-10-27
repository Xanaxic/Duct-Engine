add_library(duct_render_assets STATIC
    geometry/geometry_asset.cpp
    geometry/geometry_asset.h
    material/standard_pbr_material.cpp
    material/standard_pbr_material.h
    environment/environment_convolution.h
    environment/environment_convolution.cpp
    environment/irradiance_volume_layout.h
    environment/irradiance_volume_layout.cpp
    environment/irradiance_probe_geometry.h
    environment/irradiance_probe_geometry.cpp
    environment/irradiance_probe_relocation.h
    environment/irradiance_probe_relocation.cpp
    environment/cube_radiance.h
    environment/cube_prefilter.h
    environment/cube_prefilter.cpp
)

target_include_directories(duct_render_assets PUBLIC
    ${PROJECT_SOURCE_DIR}
)

target_compile_features(duct_render_assets PUBLIC cxx_std_20)

target_link_libraries(duct_render_assets PUBLIC
    duct_core
    duct_resource
)

target_link_libraries(duct_render_assets PRIVATE duct_jobs)

duct_set_target_warnings(duct_render_assets)
duct_target_precompiled_headers(duct_render_assets)

source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES
    geometry/geometry_asset.cpp
    geometry/geometry_asset.h
    material/standard_pbr_material.cpp
    material/standard_pbr_material.h
    environment/environment_convolution.h
    environment/environment_convolution.cpp
    environment/irradiance_volume_layout.h
    environment/irradiance_volume_layout.cpp
    environment/irradiance_probe_geometry.h
    environment/irradiance_probe_geometry.cpp
    environment/irradiance_probe_relocation.h
    environment/irradiance_probe_relocation.cpp
    environment/cube_radiance.h
    environment/cube_prefilter.h
    environment/cube_prefilter.cpp
)
