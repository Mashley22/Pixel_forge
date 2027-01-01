target_link_libraries(PixelForge_gpu
  PUBLIC
    volk::volk
  PRIVATE
    PixelForge_core
)

# PUBLIC so importers see the same definitions used in exported default
# arguments of the instance module interface.
target_compile_definitions(PixelForge_gpu PUBLIC
  PF_GPU_APP_NAME="${PIXELFORGE_GPU_APP_NAME}"
  PF_GPU_ENGINE_NAME="${PIXELFORGE_GPU_ENGINE_NAME}"
  PF_GPU_API_VERSION=${PIXELFORGE_GPU_API_VERSION}
)

if(PIXELFORGE_GPU_VALIDATION_LAYERS STREQUAL "")
  target_compile_definitions(PixelForge_gpu PUBLIC
    $<$<CONFIG:Debug>:PIXELFORGE_GPU_VALIDATION_LAYERS_AUTO>
  )
elseif(PIXELFORGE_GPU_VALIDATION_LAYERS)
  target_compile_definitions(PixelForge_gpu PUBLIC PIXELFORGE_GPU_VALIDATION_LAYERS)
endif()

if(PIXELFORGE_TEST)
  target_compile_options(PixelForge_gpu
    PRIVATE
      ${PEDANTIC_COMPILE_OPTIONS}
  )
endif()

target_cxx_modules_public(PixelForge_gpu
  modules/command.cppm
  modules/debug_messenger.cppm
  modules/instance.cppm
  modules/properties.cppm
  modules/queue_families.cppm
  modules/device.cppm
  modules/sync.cppm
  modules/memory.cppm
  modules/shader.cppm
  modules/pipeline.cppm
  modules/binder_pool.cppm
  modules/binder.cppm
  modules/compute.cppm
  modules/bindings/bindings.cppm
  modules/bindings/storage_buffer.cppm
  gpu.cppm
)
