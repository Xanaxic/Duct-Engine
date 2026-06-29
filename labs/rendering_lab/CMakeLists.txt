add_executable(rendering_lab
    main.cpp
    rendering_lab_render_path.h
    rendering_lab_render_path.cpp
    screens/clear_screen.h
    screens/clear_screen.cpp
    screens/pbr_material_spheres.h
    screens/pbr_material_spheres.cpp
    screens/grid_line_pipeline.h
    screens/grid_line_pipeline.cpp
)

target_include_directories(rendering_lab PRIVATE
    ${PROJECT_SOURCE_DIR}
)

target_compile_features(rendering_lab PRIVATE cxx_std_20)

target_link_libraries(rendering_lab
    PRIVATE duct_application
            duct_core
            duct_frame_graph
            duct_rhi
)

duct_set_target_warnings(rendering_lab)
duct_target_precompiled_headers(rendering_lab)
duct_copy_runtime_dlls(rendering_lab)

source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES
    main.cpp
    rendering_lab_render_path.h
    rendering_lab_render_path.cpp
    screens/clear_screen.h
    screens/clear_screen.cpp
    screens/pbr_material_spheres.h
    screens/pbr_material_spheres.cpp
    screens/grid_line_pipeline.h
    screens/grid_line_pipeline.cpp
)
