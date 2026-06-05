find_package(enkiTS CONFIG REQUIRED)

add_library(duct_jobs STATIC
    job_system.cpp
    job_system.h
    job_types.h
    jobs.h
)

target_include_directories(duct_jobs PUBLIC
    ${PROJECT_SOURCE_DIR}
)

target_compile_features(duct_jobs PUBLIC cxx_std_20)

target_link_libraries(duct_jobs PUBLIC
    duct_core
)
target_link_libraries(duct_jobs PRIVATE
    enkiTS::enkiTS
)

target_compile_definitions(duct_jobs PUBLIC
    $<$<CONFIG:Debug>:DUCT_DEBUG>
    $<$<CONFIG:RelWithDebInfo>:DUCT_DEVELOPMENT>
    $<$<CONFIG:Release>:DUCT_RELEASE>
)

if(WIN32)
    target_compile_definitions(duct_jobs PUBLIC DUCT_PLATFORM_WINDOWS)
elseif(UNIX AND NOT APPLE)
    target_compile_definitions(duct_jobs PUBLIC DUCT_PLATFORM_LINUX)
endif()

duct_set_target_warnings(duct_jobs)
duct_target_precompiled_headers(duct_jobs)

source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES
    job_system.cpp
    job_system.h
    job_types.h
    jobs.h
)
