option(DUCT_FETCH_TEST_ASSETS "Download optional external glTF sample assets" OFF)

if(DUCT_FETCH_TEST_ASSETS)
    find_package(Python3 COMPONENTS Interpreter REQUIRED)

    set(DUCT_GLTF_SAMPLE_ASSETS_DIR
        "${CMAKE_BINARY_DIR}/test_data/gltf_samples"
        CACHE PATH "Directory for optional downloaded glTF sample assets"
    )

    add_custom_target(duct_fetch_gltf_samples
        COMMAND ${Python3_EXECUTABLE}
            "${CMAKE_CURRENT_SOURCE_DIR}/fetch_gltf_samples.py"
            --manifest "${CMAKE_CURRENT_SOURCE_DIR}/gltf_samples_manifest.json"
            --output "${DUCT_GLTF_SAMPLE_ASSETS_DIR}"
        COMMENT "Fetching optional Khronos glTF sample assets"
        VERBATIM
    )
endif()
