# duct_asset_importer_core — static library for the backend-neutral import logic
# Links: duct_core, duct_resource (PUBLIC), assimp::assimp (PRIVATE), Stb_INCLUDE_DIR (PRIVATE)
add_library(duct_asset_importer_core STATIC
    mesh_import.h
    mesh_import.cpp
    assimp_mesh_import.h
    assimp_mesh_import.cpp
    gltf_preflight.h
    gltf_preflight.cpp
    texture_decode.h
    texture_decode.cpp
    imported_asset_ids.h
    imported_asset_ids.cpp
    material_asset_output.h
    material_asset_output.cpp
)

target_include_directories(duct_asset_importer_core PUBLIC
    ${PROJECT_SOURCE_DIR}
)

# stb_image — importer-private, never link or expose to runtime targets
find_package(Stb REQUIRED)
target_include_directories(duct_asset_importer_core PRIVATE ${Stb_INCLUDE_DIR})

target_link_libraries(duct_asset_importer_core PUBLIC
    duct_core
    duct_resource
)

target_compile_features(duct_asset_importer_core PUBLIC cxx_std_20)

target_compile_definitions(duct_asset_importer_core PUBLIC
    $<$<CONFIG:Debug>:DUCT_DEBUG>
    $<$<CONFIG:RelWithDebInfo>:DUCT_DEVELOPMENT>
    $<$<CONFIG:Release>:DUCT_RELEASE>
)

if(WIN32)
    target_compile_definitions(duct_asset_importer_core PUBLIC DUCT_PLATFORM_WINDOWS)
elseif(UNIX AND NOT APPLE)
    target_compile_definitions(duct_asset_importer_core PUBLIC DUCT_PLATFORM_LINUX)
endif()

duct_set_target_warnings(duct_asset_importer_core)

# Link Assimp privately so public headers don't leak Assimp types
find_package(assimp CONFIG REQUIRED)
target_link_libraries(duct_asset_importer_core PRIVATE assimp::assimp)

source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES
    mesh_import.h
    mesh_import.cpp
    assimp_mesh_import.h
    assimp_mesh_import.cpp
    gltf_preflight.h
    gltf_preflight.cpp
    texture_decode.h
    texture_decode.cpp
    imported_asset_ids.h
    imported_asset_ids.cpp
    material_asset_output.h
    material_asset_output.cpp
)

# duct_asset_importer — CLI executable
add_executable(duct_asset_importer
    main.cpp
)

target_include_directories(duct_asset_importer PRIVATE
    ${PROJECT_SOURCE_DIR}
)

target_link_libraries(duct_asset_importer PRIVATE
    duct_asset_importer_core
)

target_compile_features(duct_asset_importer PRIVATE cxx_std_20)

target_compile_definitions(duct_asset_importer PRIVATE
    $<$<CONFIG:Debug>:DUCT_DEBUG>
    $<$<CONFIG:RelWithDebInfo>:DUCT_DEVELOPMENT>
    $<$<CONFIG:Release>:DUCT_RELEASE>
)

if(WIN32)
    target_compile_definitions(duct_asset_importer PRIVATE DUCT_PLATFORM_WINDOWS)
elseif(UNIX AND NOT APPLE)
    target_compile_definitions(duct_asset_importer PRIVATE DUCT_PLATFORM_LINUX)
endif()

duct_set_target_warnings(duct_asset_importer)

if(WIN32)
    add_custom_command(TARGET duct_asset_importer POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            $<TARGET_RUNTIME_DLLS:duct_asset_importer>
            $<TARGET_FILE_DIR:duct_asset_importer>
        COMMAND_EXPAND_LISTS
    )

    if(DEFINED VCPKG_INSTALLED_DIR AND DEFINED VCPKG_TARGET_TRIPLET)
        set(_duct_vcpkg_release_bin
            "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/bin")
        set(_duct_vcpkg_debug_bin
            "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/debug/bin")
        set(_duct_vcpkg_config_bin
            "$<IF:$<CONFIG:Debug>,${_duct_vcpkg_debug_bin},${_duct_vcpkg_release_bin}>")
        add_custom_command(TARGET duct_asset_importer POST_BUILD
            COMMAND ${CMAKE_COMMAND}
                -D "DUCT_EXECUTABLE=$<TARGET_FILE:duct_asset_importer>"
                -D "DUCT_SEARCH_DIR=${_duct_vcpkg_config_bin}"
                -D "DUCT_DEST_DIR=$<TARGET_FILE_DIR:duct_asset_importer>"
                -P "${PROJECT_SOURCE_DIR}/cmake/copy_vcpkg_runtime_dlls.cmake"
        )
    endif()
endif()

source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES
    main.cpp
)
