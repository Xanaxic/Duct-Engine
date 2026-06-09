add_library(duct_platform STATIC
    platform.cpp
    timer.cpp
    event.cpp
    input.cpp
    sdl3/sdl3_event_converter.cpp
    platform.h
    event.h
    window.h
    timer.h
    input.h
    sdl3/sdl3_platform.h
    sdl3/sdl3_event_converter.h
)

find_package(SDL3 CONFIG REQUIRED)

target_include_directories(duct_platform PUBLIC
    ${PROJECT_SOURCE_DIR}
)

target_compile_features(duct_platform PUBLIC cxx_std_20)
target_link_libraries(duct_platform PUBLIC duct_core)
target_link_libraries(duct_platform PRIVATE SDL3::SDL3)

duct_set_target_warnings(duct_platform)
duct_target_precompiled_headers(duct_platform)

source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES
    platform.cpp
    timer.cpp
    event.cpp
    input.cpp
    sdl3/sdl3_event_converter.cpp
    platform.h
    event.h
    window.h
    timer.h
    input.h
    sdl3/sdl3_platform.h
    sdl3/sdl3_event_converter.h
)
