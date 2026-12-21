target_link_libraries(PixelForge_audio
  PUBLIC
    PixelForge_miniaudio
  PRIVATE
    PixelForge_core
)

if(PIXELFORGE_TEST)
  target_compile_options(PixelForge_audio
    PRIVATE
      ${PEDANTIC_COMPILE_OPTIONS}
  )
endif()

target_cxx_modules_public(PixelForge_audio
  modules/types.cppm
  modules/engine.cppm
  audio.cppm
)
