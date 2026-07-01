add_library(duct_frame_graph STATIC
    frame_graph.h
    frame_graph.cpp
    frame_graph_compile_plan.h
    frame_graph_compile_plan.cpp
    frame_graph_physicalization_planner.h
    frame_graph_physicalization_planner.cpp
)

target_include_directories(duct_frame_graph PUBLIC
    ${PROJECT_SOURCE_DIR}
)

target_compile_features(duct_frame_graph PUBLIC cxx_std_20)
target_link_libraries(duct_frame_graph PUBLIC duct_core duct_rhi)

duct_set_target_warnings(duct_frame_graph)
duct_target_precompiled_headers(duct_frame_graph)

source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES
    frame_graph.h
    frame_graph.cpp
    frame_graph_compile_plan.h
    frame_graph_compile_plan.cpp
    frame_graph_physicalization_planner.h
    frame_graph_physicalization_planner.cpp
)
