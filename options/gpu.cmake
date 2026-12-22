option(PIXELFORGE_GPU_TEST "Build the GPU (Vulkan) layer and its validation tests" ON)

if(PIXELFORGE_GPU_TEST)
  find_package(Vulkan REQUIRED)
endif()

set(PIXELFORGE_GPU_APP_NAME "PixelForge" CACHE STRING
  "Application name reported to the Vulkan driver"
)
set(PIXELFORGE_GPU_ENGINE_NAME "PixelForge" CACHE STRING
  "Engine name reported to the Vulkan driver"
)
set(PIXELFORGE_GPU_API_VERSION "VK_API_VERSION_1_3" CACHE STRING
  "Vulkan API version requested by default, as a VK_API_VERSION_x_y macro name"
)
set(PIXELFORGE_GPU_VALIDATION_LAYERS "" CACHE STRING
  "VK_LAYER_KHRONOS_validation: ON (required), OFF, or unset (Debug-only, optional)"
)
set_property(CACHE PIXELFORGE_GPU_VALIDATION_LAYERS PROPERTY STRINGS "" ON OFF)
