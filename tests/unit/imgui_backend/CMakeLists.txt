duct_add_gtest(duct_test_imgui_texture_registry
    SOURCES test_imgui_texture_registry.cpp
    LIBS
        duct_core
        duct_rhi
        duct_imgui_backend
    LABELS unit
)

duct_add_gtest(duct_test_imgui_font_atlas
    SOURCES test_imgui_font_atlas.cpp
    LIBS
        duct_core
        duct_rhi
        duct_imgui_backend
    LABELS unit
)
target_compile_definitions(duct_test_imgui_font_atlas
    PRIVATE DUCT_REPO_ROOT="${PROJECT_SOURCE_DIR}"
)

duct_add_gtest(duct_test_imgui_platform_input
    SOURCES test_imgui_platform_input.cpp
    LIBS
        duct_core
        duct_platform
        duct_imgui_backend
    LABELS unit
)

find_package(SDL3 CONFIG REQUIRED)
duct_add_gtest(duct_test_imgui_viewport_backend
    SOURCES test_imgui_viewport_backend.cpp
    LIBS
        duct_core
        duct_platform
        duct_rhi
        duct_frame_graph
        duct_imgui_backend
        SDL3::SDL3
    LABELS unit
)
target_compile_definitions(duct_test_imgui_viewport_backend
    PRIVATE DUCT_SHADER_DIR="${PROJECT_SOURCE_DIR}/shaders"
)

duct_add_gtest(duct_test_imgui_viewport_callbacks
    SOURCES test_imgui_viewport_callbacks.cpp
    LIBS
        duct_core
        duct_imgui_backend
    LABELS unit
)

duct_add_gtest(duct_test_imgui_rhi_renderer
    SOURCES test_imgui_rhi_renderer.cpp
    LIBS
        duct_core
        duct_rhi
        duct_imgui_backend
    LABELS unit
)
# The renderer loads committed backend-specific ShaderPackages from the source tree.
target_compile_definitions(duct_test_imgui_rhi_renderer
    PRIVATE DUCT_SHADER_DIR="${PROJECT_SOURCE_DIR}/shaders"
)
