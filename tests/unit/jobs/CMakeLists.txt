duct_add_gtest(duct_test_jobs_job_system
    SOURCES job_system_test.cpp
    LIBS
    duct_jobs
    LABELS "unit;jobs"
)

duct_add_gtest(duct_test_jobs_parallel_for
    SOURCES parallel_for_test.cpp
    LIBS
    duct_jobs
    LABELS "unit;jobs"
)

duct_add_gtest(duct_test_jobs_shutdown
    SOURCES shutdown_test.cpp
    LIBS
    duct_jobs
    LABELS "unit;jobs"
)
