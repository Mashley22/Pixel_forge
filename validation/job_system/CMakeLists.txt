add_library(PixelForge_job_system_lib)

target_link_libraries(PixelForge_job_system_lib
  PUBLIC
    PixelForge_job_system
    PixelForge_containers
    PixelForge_core
)

function(add_job_system_unit_test TEST_NAME)

  add_executable(${TEST_NAME})

  target_link_libraries(${TEST_NAME}
    PUBLIC
      PixelForge_job_system_lib
  )

  add_unit_test(${TEST_NAME})

endfunction()

add_job_system_unit_test(test_worker)

target_sources(test_worker
  PRIVATE
    test_worker.cpp
)
