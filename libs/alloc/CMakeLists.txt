target_link_libraries(PixelForge_alloc
  PRIVATE
    PixelForge_logging
    PixelForge_mem
    PixelForge_core
)

if(PIXELFORGE_TEST)
  target_compile_options(PixelForge_alloc
    PRIVATE
      ${PEDANTIC_COMPILE_OPTIONS}
  )
endif()

target_cxx_modules_public(PixelForge_alloc
  modules/exception.cppm
  modules/virtual_memory.cppm
  alloc.cppm
)
