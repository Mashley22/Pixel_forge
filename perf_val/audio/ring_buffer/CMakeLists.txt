add_executable(audio_ring_buffer_perf)

target_link_libraries(audio_ring_buffer_perf
  PRIVATE
    PixelForge_core
    PixelForge_containers
    miniaudio
)

add_perf_val(audio_ring_buffer_perf)

target_sources(audio_ring_buffer_perf
  PRIVATE
    pv_ring_buffer.cpp
)
