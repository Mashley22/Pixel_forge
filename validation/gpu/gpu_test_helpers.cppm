module;

#include <cstdint>
#include <optional>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <vulkan/vulkan.h>

export module PixelForge.gpu_test_helpers;

import PixelForge.gpu;

export namespace pf::gpu_test_helpers {

struct DeviceWithPhysical {
  pf::gpu::PhysicalDevice physical;
  std::uint32_t family{0};
  pf::gpu::LogicalDevice device;
};

bool
loader_available();
std::optional<pf::gpu::Instance>
make_instance();
std::optional<pf::gpu::Instance>
make_instance(bool validation_layers);
std::optional<pf::gpu::PhysicalDevice>
first_physical_device(const pf::gpu::Instance& instance);
std::optional<DeviceWithPhysical>
make_logical_device(const pf::gpu::Instance& instance);
[[nodiscard]] constexpr std::uint64_t
atom_align_up(std::uint64_t value, std::uint64_t atom);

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

std::optional<pf::gpu::Instance>
make_instance(bool validation_layers) {
  try {
    return pf::gpu::Instance{"PixelForge_tests", PF_GPU_API_VERSION, validation_layers};
  } catch (const pf::gpu::VulkanError& e) {
    FAIL("unexpected VulkanError result from instance creation: "
         << static_cast<int>(e.result()));
  }
  return std::nullopt;
}

std::optional<pf::gpu::PhysicalDevice>
first_physical_device(const pf::gpu::Instance& instance) {
  const std::uint32_t count = instance.count_physical_devices();
  if (count == 0) {
    return std::nullopt;
  }
  std::vector<pf::gpu::PhysicalDevice> devices(count);
  const auto written = instance.physical_devices(devices);
  REQUIRE(written >= 1u);
  return devices[0];
}

std::optional<DeviceWithPhysical>
make_logical_device(const pf::gpu::Instance& instance) {
  const std::uint32_t count = instance.count_physical_devices();
  if (count == 0) {
    return std::nullopt;
  }
  std::vector<pf::gpu::PhysicalDevice> devices(count);
  if (instance.physical_devices(devices) < 1u) {
    return std::nullopt;
  }
  const pf::gpu::PhysicalDevice physical = devices.front();

  const std::uint32_t family_count = pf::gpu::count_queue_families(physical);
  std::vector<pf::gpu::QueueFamilyProperties> families(family_count);
  const auto written = pf::gpu::queue_families(physical, families);
  if (written < 1u) {
    return std::nullopt;
  }
  const auto family = pf::gpu::compute_queue_family(families);
  if (!family.has_value()) {
    return std::nullopt;
  }
  return DeviceWithPhysical{.physical = physical,
                            .family = *family,
                            .device = pf::gpu::LogicalDevice{physical, *family}};
}

[[nodiscard]] constexpr std::uint64_t
atom_align_up(std::uint64_t value, std::uint64_t atom) {
  return ((value + atom - 1) / atom) * atom;
}

} // namespace pf::gpu_test_helpers
