find_package(directxtex CONFIG REQUIRED)
add_library(duct_texture_codec STATIC texture_codec.h texture_codec.cpp)
add_subdirectory(bc7)
target_include_directories(duct_texture_codec PUBLIC ${PROJECT_SOURCE_DIR})
target_link_libraries(duct_texture_codec PUBLIC duct_core duct_resource
    PRIVATE Microsoft::DirectXTex duct_material_bc7)
target_compile_features(duct_texture_codec PUBLIC cxx_std_20)
duct_set_target_warnings(duct_texture_codec)
