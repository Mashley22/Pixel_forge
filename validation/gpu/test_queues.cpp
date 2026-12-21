#include <cstdint>
#include <optional>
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

PF_TEST_CASE("queue family enumeration", "[gpu]") {
  if (!loader_available()) {
    SKIP("no vulkan loader present");
  }
  pf::gpu::LoaderGuard guard;

  auto instance = make_instance();
  REQUIRE(instance.has_value());

  const std::uint32_t device_count = instance->count_physical_devices();
  if (device_count == 0) {
    SKIP("no vulkan device present");
  }

  std::vector<pf::gpu::PhysicalDevice> devices(device_count);
  const auto n = instance->physical_devices(devices);
  REQUIRE(n >= 1u);

  const VkPhysicalDevice device = devices[0].native_handle();
  const std::uint32_t count = pf::gpu::count_queue_families(device);
  REQUIRE(count >= 1u);

  std::vector<VkQueueFamilyProperties> families(count);
  CHECK(pf::gpu::queue_families(device, families) == count);
  for (std::uint32_t i = 0; i < count; ++i) {
    CHECK(families[i].queueCount >= 1u);
  }

  std::vector<VkQueueFamilyProperties> larger(count + 2u);
  CHECK(pf::gpu::queue_families(device, larger) == count);
}

constexpr bool
compute_family_is_constexpr() {
  VkQueueFamilyProperties graphics{};
  graphics.queueFlags = VK_QUEUE_GRAPHICS_BIT;
  VkQueueFamilyProperties compute{};
  compute.queueFlags = VK_QUEUE_COMPUTE_BIT;
  const VkQueueFamilyProperties families[] = {graphics, compute};
  return pf::gpu::compute_queue_family(families) == 1u;
}

static_assert(compute_family_is_constexpr());

PF_TEST_CASE("compute queue family selection", "[gpu]") {
  CHECK(!pf::gpu::compute_queue_family({}).has_value());

  VkQueueFamilyProperties graphics_only{};
  graphics_only.queueFlags = VK_QUEUE_GRAPHICS_BIT;
  const VkQueueFamilyProperties no_compute[] = {graphics_only};
  CHECK(!pf::gpu::compute_queue_family(no_compute).has_value());

  VkQueueFamilyProperties graphics{};
  graphics.queueFlags = VK_QUEUE_GRAPHICS_BIT;
  VkQueueFamilyProperties compute{};
  compute.queueFlags = VK_QUEUE_COMPUTE_BIT;
  const VkQueueFamilyProperties mixed[] = {graphics, compute, compute};
  const auto selected = pf::gpu::compute_queue_family(mixed);
  REQUIRE(selected.has_value());
  CHECK(*selected == 1u);

  VkQueueFamilyProperties compute_and_graphics{};
  compute_and_graphics.queueFlags = VK_QUEUE_COMPUTE_BIT | VK_QUEUE_GRAPHICS_BIT;
  const VkQueueFamilyProperties compute_first[] = {compute_and_graphics};
  const auto first = pf::gpu::compute_queue_family(compute_first);
  REQUIRE(first.has_value());
  CHECK(*first == 0u);
}

#ifdef PIXELFORGE_REQUIRE_THROWS_ON_FAILURE

PF_TEST_CASE("queue families require a physical device handle", "[gpu]") {
  std::vector<VkQueueFamilyProperties> storage(1);
  REQUIRE_PF_REQUIRE_FAIL(pf::gpu::queue_families(VK_NULL_HANDLE, storage));
}

PF_TEST_CASE("queue families require storage", "[gpu]") {
  if (!loader_available()) {
    SKIP("no vulkan loader present");
  }
  pf::gpu::LoaderGuard guard;

  auto instance = make_instance();
  REQUIRE(instance.has_value());

  const std::uint32_t device_count = instance->count_physical_devices();
  if (device_count == 0) {
    SKIP("no vulkan device present");
  }

  std::vector<pf::gpu::PhysicalDevice> devices(device_count);
  REQUIRE(instance->physical_devices(devices) >= 1u);

  REQUIRE_PF_REQUIRE_FAIL(pf::gpu::queue_families(devices.front().native_handle(),
                                                  std::span<VkQueueFamilyProperties>{}));
}

#endif
