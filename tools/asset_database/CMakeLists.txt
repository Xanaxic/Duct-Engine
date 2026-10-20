add_library(duct_asset_database STATIC
    asset_database.h
    asset_database.cpp
    reflection_bake_package.h
    reflection_bake_package.cpp
    project_asset_catalog.h
    project_asset_catalog.cpp
    project_asset_trash.h
    project_asset_trash.cpp
    project_asset_write_session.h
    project_asset_write_session.cpp
)

target_include_directories(duct_asset_database PUBLIC
    ${PROJECT_SOURCE_DIR}
)

find_package(nlohmann_json CONFIG REQUIRED)

target_link_libraries(duct_asset_database PUBLIC
    duct_core
    duct_resource
)

target_link_libraries(duct_asset_database PRIVATE
    nlohmann_json::nlohmann_json
)

target_compile_features(duct_asset_database PUBLIC cxx_std_20)

target_compile_definitions(duct_asset_database PUBLIC
    $<$<CONFIG:Debug>:DUCT_DEBUG>
    $<$<CONFIG:RelWithDebInfo>:DUCT_DEVELOPMENT>
    $<$<CONFIG:Release>:DUCT_RELEASE>
)

if(WIN32)
    target_compile_definitions(duct_asset_database PUBLIC DUCT_PLATFORM_WINDOWS)
elseif(UNIX AND NOT APPLE)
    target_compile_definitions(duct_asset_database PUBLIC DUCT_PLATFORM_LINUX)
endif()

duct_set_target_warnings(duct_asset_database)

source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES
    asset_database.h
    asset_database.cpp
    reflection_bake_package.h
    reflection_bake_package.cpp
    project_asset_catalog.h
    project_asset_catalog.cpp
    project_asset_trash.h
    project_asset_trash.cpp
    project_asset_write_session.h
    project_asset_write_session.cpp
)
