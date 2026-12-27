add_executable(play_file
  play_file.cpp
)

target_link_libraries(play_file
  PRIVATE
    PixelForge_audio
    PixelForge_core
    PixelForge_containers
    PixelForge_mem
)
