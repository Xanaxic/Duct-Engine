add_library(duct_ui_authoring STATIC
    ui_authoring_document.h
    ui_authoring_document.cpp
)

target_include_directories(duct_ui_authoring PUBLIC
    ${PROJECT_SOURCE_DIR}
)

target_compile_features(duct_ui_authoring PUBLIC cxx_std_20)

target_link_libraries(duct_ui_authoring
    PUBLIC duct_core
)

duct_set_target_warnings(duct_ui_authoring)
duct_target_precompiled_headers(duct_ui_authoring)

source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES
    ui_authoring_document.h
    ui_authoring_document.cpp
)
