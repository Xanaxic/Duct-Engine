set(DUCT_STARTUP_PRESENTATION_SOURCES
    startup_window.cpp
)

set(DUCT_STARTUP_PRESENTATION_HEADERS
    startup_window.h
)

set(DUCT_STARTUP_PRESENTATION_PRIVATE_HEADERS
    startup_window_internal.h
)

add_library(duct_startup_presentation STATIC
    ${DUCT_STARTUP_PRESENTATION_SOURCES}
    ${DUCT_STARTUP_PRESENTATION_HEADERS}
    ${DUCT_STARTUP_PRESENTATION_PRIVATE_HEADERS}
)

target_include_directories(duct_startup_presentation PUBLIC
    ${PROJECT_SOURCE_DIR}
)

target_compile_features(duct_startup_presentation PUBLIC cxx_std_20)
target_link_libraries(duct_startup_presentation PRIVATE duct_core)

duct_set_target_warnings(duct_startup_presentation)
duct_target_precompiled_headers(duct_startup_presentation)

source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES
    ${DUCT_STARTUP_PRESENTATION_SOURCES}
    ${DUCT_STARTUP_PRESENTATION_HEADERS}
    ${DUCT_STARTUP_PRESENTATION_PRIVATE_HEADERS}
)
