#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <vulkan/vulkan.h>

#include <PixelForgeValidationHelpers/helpers.hpp>

import PixelForge.gpu;
import PixelForge.core;

using pf::RequireFail;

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

std::optional<pf::gpu::Instance>
make_instance() {
  try {
    return pf::gpu::Instance{"PixelForge_tests"};
  } catch (const pf::gpu::VulkanError& e) {
    FAIL("unexpected VulkanError result from instance creation: "
         << static_cast<int>(e.result()));
  }
  return std::nullopt;
}

} // namespace

#ifdef PIXELFORGE_REQUIRE_THROWS_ON_FAILURE

PF_TEST_CASE("instance requires an initialized loader", "[gpu]") {
  REQUIRE_FALSE(pf::gpu::is_initialized());
  REQUIRE_PF_REQUIRE_FAIL(pf::gpu::Instance{"PixelForge_tests"});
}

#endif

PF_TEST_CASE("instance creation and move", "[gpu]") {
  if (!loader_available()) {
    SKIP("no vulkan loader present");
  }
  pf::gpu::LoaderGuard guard;

  auto instance = make_instance();
  REQUIRE(instance.has_value());
  REQUIRE(instance->handle() != VK_NULL_HANDLE);

  pf::gpu::Instance moved{std::move(*instance)};
  REQUIRE(moved.handle() != VK_NULL_HANDLE);
  REQUIRE(instance->handle() == VK_NULL_HANDLE);
}

PF_TEST_CASE("physical device enumeration", "[gpu]") {
  if (!loader_available()) {
    SKIP("no vulkan loader present");
  }
  pf::gpu::LoaderGuard guard;

  auto instance = make_instance();
  REQUIRE(instance.has_value());

  const std::uint32_t count = instance->count_physical_devices();
  if (count == 0) {
    SKIP("no vulkan device present");
  }

  std::vector<pf::gpu::PhysicalDevice> handles(count);
  const auto n = instance->physical_devices(handles);
  CHECK(n <= handles.size());
  for (std::uint32_t i = 0; i < n; ++i) {
    CHECK(handles[i].handle() != VK_NULL_HANDLE);
  }
}

PF_TEST_CASE("logical device creation and move", "[gpu]") {
  if (!loader_available()) {
    SKIP("no vulkan loader present");
  }
  pf::gpu::LoaderGuard guard;

  auto instance = make_instance();
  REQUIRE(instance.has_value());

  const std::uint32_t count = instance->count_physical_devices();
  if (count == 0) {
    SKIP("no vulkan device present");
  }

  std::vector<pf::gpu::PhysicalDevice> devices(count);
  const auto n = instance->physical_devices(devices);
  REQUIRE(n > 0);
  const VkPhysicalDevice device = devices.front().handle();

  const std::uint32_t family_count = pf::gpu::count_queue_families(device);
  std::vector<VkQueueFamilyProperties> families(family_count);
  REQUIRE(pf::gpu::queue_families(device, families) == family_count);

  auto family = pf::gpu::compute_queue_family(families);
  if (!family.has_value()) {
    SKIP("no compute-capable queue family");
  }

  pf::gpu::LogicalDevice logical{device, *family};
  REQUIRE(logical.handle() != VK_NULL_HANDLE);
  REQUIRE(pf::gpu::device_queue(logical.handle(), *family) != VK_NULL_HANDLE);

  pf::gpu::LogicalDevice moved{std::move(logical)};
  REQUIRE(moved.handle() != VK_NULL_HANDLE);
  REQUIRE(pf::gpu::device_queue(moved.handle(), *family) != VK_NULL_HANDLE);
  REQUIRE(logical.handle() == VK_NULL_HANDLE);

  logical = std::move(moved);
  REQUIRE(logical.handle() != VK_NULL_HANDLE);
  REQUIRE(pf::gpu::device_queue(logical.handle(), *family) != VK_NULL_HANDLE);
  REQUIRE(moved.handle() == VK_NULL_HANDLE);
}

#ifdef PIXELFORGE_REQUIRE_THROWS_ON_FAILURE

PF_TEST_CASE("logical device requires a physical device", "[gpu]") {
  REQUIRE_PF_REQUIRE_FAIL((pf::gpu::LogicalDevice{VK_NULL_HANDLE, 0}));
}

#endif
