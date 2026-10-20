add_library(duct_render_assets STATIC
    geometry/geometry_asset.cpp
    geometry/geometry_asset.h
    material/standard_pbr_material.cpp
    material/standard_pbr_material.h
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

duct_set_target_warnings(duct_render_assets)
duct_target_precompiled_headers(duct_render_assets)

source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES
    geometry/geometry_asset.cpp
    geometry/geometry_asset.h
    material/standard_pbr_material.cpp
    material/standard_pbr_material.h
    environment/cube_radiance.h
    environment/cube_prefilter.h
    environment/cube_prefilter.cpp
)
