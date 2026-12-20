#include <type_traits>

#include <catch2/catch_test_macros.hpp>
#include <vulkan/vulkan.h>

#include <PixelForgeValidationHelpers/helpers.hpp>

import PixelForge.gpu;
import PixelForge.core;

using pf::RequireFail;

static_assert(!std::is_copy_constructible_v<pf::gpu::LoaderGuard>);
static_assert(!std::is_move_constructible_v<pf::gpu::LoaderGuard>);

namespace {

bool
loader_available() {
  try {
    pf::gpu::LoaderGuard guard;
  } catch (const pf::gpu::VulkanError& e) {
    if (e.result() == VK_ERROR_INITIALIZATION_FAILED) {
      return false;
    }
    throw;
  }
  return true;
}

bool
initialize_loader() {
  try {
    pf::gpu::initialize();
  } catch (const pf::gpu::VulkanError& e) {
    if (e.result() == VK_ERROR_INITIALIZATION_FAILED) {
      return false;
    }
    throw;
  }
  return true;
}

} // namespace

PF_TEST_CASE("throw_on_failure accepts success", "[gpu]") {
  pf::gpu::throw_on_failure(VK_SUCCESS);
  SUCCEED();
}

PF_TEST_CASE("throw_on_failure throws VulkanError on failure", "[gpu]") {
  CHECK_THROWS_AS(pf::gpu::throw_on_failure(VK_ERROR_OUT_OF_HOST_MEMORY),
                  pf::gpu::VulkanError);
}

PF_TEST_CASE("initialize loads vulkan entry points", "[gpu]") {
  REQUIRE_FALSE(pf::gpu::is_initialized());
  if (!initialize_loader()) {
    SKIP("no vulkan loader present");
  }
  CHECK(pf::gpu::is_initialized());

  pf::gpu::finalize();
  CHECK_FALSE(pf::gpu::is_initialized());
}

#ifdef PIXELFORGE_REQUIRE_THROWS_ON_FAILURE

PF_TEST_CASE("initialize asserts when already initialized", "[gpu]") {
  if (!initialize_loader()) {
    SKIP("no vulkan loader present");
  }
  REQUIRE_PF_REQUIRE_FAIL(pf::gpu::initialize());
  CHECK(pf::gpu::is_initialized());

  pf::gpu::finalize();
}

PF_TEST_CASE("finalize asserts when not initialized", "[gpu]") {
  REQUIRE_FALSE(pf::gpu::is_initialized());
  REQUIRE_PF_REQUIRE_FAIL(pf::gpu::finalize());

  if (!initialize_loader()) {
    SKIP("no vulkan loader present");
  }
  pf::gpu::finalize();
  REQUIRE_PF_REQUIRE_FAIL(pf::gpu::finalize());
  CHECK_FALSE(pf::gpu::is_initialized());
}

#endif

PF_TEST_CASE("loader guard owns initialization for its scope", "[gpu]") {
  if (!loader_available()) {
    SKIP("no vulkan loader present");
  }
  REQUIRE_FALSE(pf::gpu::is_initialized());
  {
    pf::gpu::LoaderGuard guard;
    CHECK(pf::gpu::is_initialized());
  }
  CHECK_FALSE(pf::gpu::is_initialized());
}
