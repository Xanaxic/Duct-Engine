add_library(duct_platform STATIC
    platform.cpp
    platform.h
    sdl3/sdl3_platform.h
)

target_include_directories(duct_platform PUBLIC
    ${PROJECT_SOURCE_DIR}
)

target_compile_features(duct_platform PUBLIC cxx_std_20)
target_link_libraries(duct_platform PUBLIC duct_core)

duct_set_target_warnings(duct_platform)

source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES
    platform.cpp
    platform.h
    sdl3/sdl3_platform.h
)
