#include <catch2/catch_test_macros.hpp>
#include <vulkan/vulkan.h>

#include <PixelForgeValidationHelpers/helpers.hpp>

import PixelForge.gpu;

PF_TEST_CASE("throw_on_failure accepts success", "[gpu]") {
  pf::gpu::throw_on_failure(VK_SUCCESS);
  SUCCEED();
}

PF_TEST_CASE("throw_on_failure throws VulkanError on failure", "[gpu]") {
  CHECK_THROWS_AS(pf::gpu::throw_on_failure(VK_ERROR_OUT_OF_HOST_MEMORY),
                  pf::gpu::VulkanError);
}

PF_TEST_CASE("initialize loads vulkan entry points", "[gpu]") {
  try {
    pf::gpu::initialize();
  } catch (const pf::gpu::VulkanError& e) {
    if (e.result() == VK_ERROR_INITIALIZATION_FAILED) {
      SKIP("no vulkan loader present");
    }
    FAIL("unexpected VulkanError result from initialize()");
  }
}
