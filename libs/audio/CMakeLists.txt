target_link_libraries(PixelForge_audio
  PUBLIC
    miniaudio
    PixelForge_containers
    PixelForge_mem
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
  modules/dispatch.cppm
  modules/mix.cppm
  modules/commands.cppm
  modules/context.cppm
  modules/device.cppm
  modules/decoder.cppm
  modules/engine.cppm
  modules/sound.cppm
  audio.cppm
)
