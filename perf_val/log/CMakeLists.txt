add_library(PixelForge_log_perf_val_lib)

target_link_libraries(PixelForge_log_perf_val_lib
  PUBLIC
    PixelForge_log_backends
    PixelForge_logging
    PixelForge_containers
    PixelForge_mem
    PixelForge_core
)

function(add_log_perf_val VAL_NAME)

  add_executable(${VAL_NAME})

  target_link_libraries(${VAL_NAME}
    PRIVATE
      PixelForge_log_perf_val_lib
  )

  add_perf_val(${VAL_NAME})

endfunction()

if(PIXELFORGE_ENABLE_FAST_LOG_BACKEND)
  add_subdirectory(fast)
endif()
