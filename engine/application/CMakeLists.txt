add_library(duct_application STATIC
    application.cpp
    application.h
    application_internal.h
    game_loop.h
    game_loop.cpp
)

target_include_directories(duct_application PUBLIC
    ${PROJECT_SOURCE_DIR}
)

target_compile_features(duct_application PUBLIC cxx_std_20)

target_link_libraries(duct_application PUBLIC
    duct_core
    duct_platform
    duct_rhi
)

duct_set_target_warnings(duct_application)

source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES
    application.cpp
    application.h
    application_internal.h
    game_loop.h
    game_loop.cpp
)
