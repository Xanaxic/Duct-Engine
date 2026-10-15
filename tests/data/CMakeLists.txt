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
        USES_TERMINAL
        VERBATIM
    )
endif()

# Both consumers use manifest data generated without a tooling JSON dependency in tests.
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/gltf_samples_manifest.json")
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/gltf_samples_manifest.json" gltfManifest)
string(JSON sampleCount LENGTH "${gltfManifest}" samples)
math(EXPR lastSample "${sampleCount} - 1")
set(GLTF_SAMPLE_ENTRIES "")
foreach(index RANGE ${lastSample})
    foreach(field IN ITEMS name tier license)
        string(JSON ${field} GET "${gltfManifest}" samples ${index} ${field})
    endforeach()
    string(APPEND GLTF_SAMPLE_ENTRIES
        "        {.name = \"${name}\", .tier = \"${tier}\", .license = \"${license}\", .files = {")
    string(JSON fileCount LENGTH "${gltfManifest}" samples ${index} files)
    math(EXPR lastFile "${fileCount} - 1")
    foreach(fileIndex RANGE ${lastFile})
        string(JSON path GET "${gltfManifest}" samples ${index} files ${fileIndex} path)
        string(APPEND GLTF_SAMPLE_ENTRIES "\"${path}\",")
    endforeach()
    string(APPEND GLTF_SAMPLE_ENTRIES "}},\n")
endforeach()
configure_file(gltf_sample_manifest_data.h.in gltf_sample_manifest_data.h @ONLY)
foreach(target IN ITEMS duct_bench_gpu_frame_timing duct_test_gpu_real_model_e2e
                        duct_test_forward_real_model_golden duct_test_d3d12_real_model_e2e
                        duct_bench_real_model_comparison_vulkan
                        duct_bench_real_model_comparison_d3d12)
    if(TARGET ${target})
        target_include_directories(${target} PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
    endif()
endforeach()
