target_link_libraries(PixelForge_gpu
  PUBLIC
    volk::volk
  PRIVATE
    PixelForge_core
)

if(PIXELFORGE_TEST)
  target_compile_options(PixelForge_gpu
    PRIVATE
      ${PEDANTIC_COMPILE_OPTIONS}
  )
endif()

target_cxx_modules_public(PixelForge_gpu
  loader/loader.cppm
  device/queues.cppm
  device/device.cppm
  gpu.cppm
)
