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

duct_add_gtest(duct_test_imgui_platform_input
    SOURCES test_imgui_platform_input.cpp
    LIBS
        duct_core
        duct_platform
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
# The renderer loads committed SPIR-V from the source-tree shaders directory.
target_compile_definitions(duct_test_imgui_rhi_renderer
    PRIVATE DUCT_SHADER_DIR="${PROJECT_SOURCE_DIR}/shaders"
)
