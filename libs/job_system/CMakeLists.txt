target_link_libraries(PixelForge_job_system
  PRIVATE
    PixelForge_core
    PixelForge_containers
)

if(PIXELFORGE_TEST)
  target_compile_options(PixelForge_job_system
    PRIVATE
      ${PEDANTIC_COMPILE_OPTIONS}
  )
endif()

target_cxx_modules_public(PixelForge_job_system
  job_system.cppm
)
