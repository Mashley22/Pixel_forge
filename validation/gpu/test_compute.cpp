#include <cstddef>
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <vulkan/vulkan.h>

#include <PixelForgeValidationHelpers/helpers.hpp>

import PixelForge.gpu;
import PixelForge.core;

using pf::gpu::Buffer;
using pf::gpu::BufferUsageFlagBits;
using pf::gpu::BufferUsageFlags;
using pf::gpu::CommandPool;
using pf::gpu::ComputePipeline;
using pf::gpu::LogicalDevice;
using pf::gpu::MemoryPropertyFlagBits;
using pf::gpu::MemoryPropertyFlags;
using pf::gpu::Reservation;
using pf::gpu::TimelineSemaphore;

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

struct DeviceWithPhysical {
  pf::gpu::PhysicalDevice physical;
  std::uint32_t family{0};
  pf::gpu::LogicalDevice device;
};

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
  return DeviceWithPhysical{physical, *family, pf::gpu::LogicalDevice{physical, *family}};
}

} // namespace

PF_TEST_CASE("headless compute dispatch fills buffer", "[gpu]") {
  if (!loader_available()) {
    SKIP("no vulkan loader present");
  }
  pf::gpu::LoaderGuard guard;

  auto instance = make_instance();
  REQUIRE(instance.has_value());

  const auto result = make_logical_device(*instance);
  if (!result.has_value()) {
    SKIP("no compute-capable vulkan device present");
  }

  constexpr std::uint32_t n = 1024;
  const Buffer::Desc desc{.size_bytes = n * sizeof(std::uint32_t),
                          .use = BufferUsageFlags(BufferUsageFlagBits::StorageBuffer)};
  Buffer buffer{result->device, desc};

  const auto requirements = buffer.memory_requirements();
  Reservation memory{
      result->device,
      Reservation::Desc{.size_bytes = requirements.size_bytes,
                        .memory =
                            MemoryPropertyFlags(MemoryPropertyFlagBits::HostVisible) |
                            MemoryPropertyFlags(MemoryPropertyFlagBits::HostCoherent),
                        .class_index_bits = requirements.class_index_bits}};
  buffer.bind(memory);

  CommandPool pool{result->device, result->family};
  TimelineSemaphore signal{result->device};

  ComputePipeline pipeline{result->device};
  pipeline.dispatch(result->device, pool, signal, buffer, n);

  const auto mapping = buffer.map();
  const auto* data = reinterpret_cast<const std::uint32_t*>(mapping.data);
  for (std::uint32_t i = 0; i < n; ++i) {
    CHECK(data[i] == i * 2u + 7u);
  }
  buffer.unmap();
}
