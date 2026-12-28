add_library(PixelForge_audio_lib)

target_link_libraries(PixelForge_audio_lib
  PUBLIC
    PixelForge_audio
    PixelForge_core
    PixelForge_containers
    PixelForge_mem
)

function(add_audio_unit_test TEST_NAME)
  target_link_libraries(${TEST_NAME}
    PUBLIC
      PixelForge_audio_lib
  )

  add_unit_test(${TEST_NAME})
endfunction()

add_executable(test_audio_types
  test_types.cpp
)

add_audio_unit_test(test_audio_types)

add_executable(test_audio_context
  test_context.cpp
)

add_audio_unit_test(test_audio_context)

add_executable(test_audio_enumeration
  test_enumeration.cpp
)

add_audio_unit_test(test_audio_enumeration)

add_executable(test_audio_low_level_smoke
  test_low_level_smoke.cpp
)

add_audio_unit_test(test_audio_low_level_smoke)

add_executable(test_audio_device
  test_device.cpp
)

add_audio_unit_test(test_audio_device)

add_executable(test_audio_decoder
  test_decoder.cpp
)

target_compile_definitions(test_audio_decoder PRIVATE
  PF_AUDIO_TEST_SOUND_PATH="${CMAKE_CURRENT_SOURCE_DIR}/test_sound.wav"
)

add_audio_unit_test(test_audio_decoder)

add_executable(test_audio_mix
  test_mix.cpp
)

add_audio_unit_test(test_audio_mix)

add_executable(test_audio_dispatch
  test_dispatch.cpp
)

add_audio_unit_test(test_audio_dispatch)

add_executable(test_audio_commands
  test_commands.cpp
)

add_audio_unit_test(test_audio_commands)

add_executable(test_audio_engine
  test_engine.cpp
)

add_audio_unit_test(test_audio_engine)

add_executable(test_audio_sound
  test_sound.cpp
)

add_audio_unit_test(test_audio_sound)

add_executable(test_audio_chunk_queue
  test_chunk_queue.cpp
)

add_audio_unit_test(test_audio_chunk_queue)

add_executable(test_audio_playback
  test_playback.cpp
)

target_compile_definitions(test_audio_playback PRIVATE
  PF_AUDIO_TEST_SOUND_PATH="${CMAKE_CURRENT_SOURCE_DIR}/test_sound.wav"
)

add_audio_unit_test(test_audio_playback)

