#include <array>
#include <cstdint>
#include <optional>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <vulkan/vulkan.h>

#include <PixelForgeValidationHelpers/helpers.hpp>

import PixelForge.gpu;
import PixelForge.core;

using pf::RequireFail;
using pf::gpu::DeviceMemoryProperties;
using pf::gpu::MemoryHeap;
using pf::gpu::MemoryHeapFlagBits;
using pf::gpu::MemoryHeapFlags;
using pf::gpu::MemoryPropertyFlagBits;
using pf::gpu::MemoryPropertyFlags;
using pf::gpu::MemoryType;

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

} // namespace

constexpr bool
find_type_is_constexpr() {
  const std::array<MemoryType, 2> types{
      MemoryType{MemoryPropertyFlags(MemoryPropertyFlagBits::DeviceLocal), 0},
      MemoryType{MemoryPropertyFlags(MemoryPropertyFlagBits::HostVisible), 1}};
  const std::array<MemoryHeap, 2> heaps{
      MemoryHeap{std::uint64_t{1} << 20,
                 MemoryHeapFlags(MemoryHeapFlagBits::DeviceLocal)},
      MemoryHeap{std::uint64_t{1} << 22, MemoryHeapFlags(MemoryHeapFlagBits::None)}};
  const DeviceMemoryProperties properties{types, heaps};

  const auto device_local = pf::gpu::find_type(
      properties, MemoryPropertyFlags(MemoryPropertyFlagBits::DeviceLocal));
  const auto host_coherent = pf::gpu::find_type(
      properties, MemoryPropertyFlags(MemoryPropertyFlagBits::HostCoherent));

  return device_local.has_value() && *device_local == 0u && !host_coherent.has_value();
}

static_assert(find_type_is_constexpr());

static_assert(DeviceMemoryProperties{}.type_count() == 0);
static_assert(DeviceMemoryProperties{}.heap_count() == 0);

PF_TEST_CASE("memory property bit conversion", "[gpu]") {
  const auto check_bit = [](VkMemoryPropertyFlagBits native_bit,
                            MemoryPropertyFlagBits bit) {
    CHECK(pf::gpu::from_native(native_bit) == bit);
    CHECK(pf::gpu::to_native(bit) == native_bit);
  };

  check_bit(VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, MemoryPropertyFlagBits::DeviceLocal);
  check_bit(VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT, MemoryPropertyFlagBits::HostVisible);
  check_bit(VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, MemoryPropertyFlagBits::HostCoherent);
  check_bit(VK_MEMORY_PROPERTY_HOST_CACHED_BIT, MemoryPropertyFlagBits::HostCached);
  check_bit(VK_MEMORY_PROPERTY_LAZILY_ALLOCATED_BIT,
            MemoryPropertyFlagBits::LazilyAllocated);
  check_bit(VK_MEMORY_PROPERTY_PROTECTED_BIT, MemoryPropertyFlagBits::Protected);
  check_bit(VK_MEMORY_PROPERTY_DEVICE_COHERENT_BIT_AMD,
            MemoryPropertyFlagBits::DeviceCoherentAmd);
  check_bit(VK_MEMORY_PROPERTY_DEVICE_UNCACHED_BIT_AMD,
            MemoryPropertyFlagBits::DeviceUncachedAmd);
  check_bit(VK_MEMORY_PROPERTY_RDMA_CAPABLE_BIT_NV,
            MemoryPropertyFlagBits::RdmaCapableNv);

  const auto flags = MemoryPropertyFlags(MemoryPropertyFlagBits::DeviceLocal) |
                     MemoryPropertyFlags(MemoryPropertyFlagBits::HostVisible);
  const VkMemoryPropertyFlags native_flags =
      VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT | VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT;
  CHECK(pf::gpu::to_native(flags) == native_flags);
}

PF_TEST_CASE("memory heap bit conversion", "[gpu]") {
  const auto check_bit = [](VkMemoryHeapFlagBits native_bit, MemoryHeapFlagBits bit) {
    CHECK(pf::gpu::from_native(native_bit) == bit);
    CHECK(pf::gpu::to_native(bit) == native_bit);
  };

  check_bit(VK_MEMORY_HEAP_DEVICE_LOCAL_BIT, MemoryHeapFlagBits::DeviceLocal);
  check_bit(VK_MEMORY_HEAP_MULTI_INSTANCE_BIT, MemoryHeapFlagBits::MultiInstance);
  check_bit(VK_MEMORY_HEAP_TILE_MEMORY_BIT_QCOM, MemoryHeapFlagBits::TileMemoryQcom);

  const auto flags = MemoryHeapFlags(MemoryHeapFlagBits::DeviceLocal) |
                     MemoryHeapFlags(MemoryHeapFlagBits::MultiInstance);
  const VkMemoryHeapFlags native_flags =
      VK_MEMORY_HEAP_DEVICE_LOCAL_BIT | VK_MEMORY_HEAP_MULTI_INSTANCE_BIT;
  CHECK(pf::gpu::to_native(flags) == native_flags);
}

PF_TEST_CASE("memory type and heap values", "[gpu]") {
  const MemoryType default_type{};
  CHECK(default_type.flags() == MemoryPropertyFlagBits::None);
  CHECK(default_type.heap_index() == 0);

  const MemoryHeap default_heap{};
  CHECK(default_heap.size_bytes() == 0);
  CHECK(default_heap.flags() == MemoryHeapFlagBits::None);

  const auto property_flags = MemoryPropertyFlags(MemoryPropertyFlagBits::DeviceLocal) |
                              MemoryPropertyFlags(MemoryPropertyFlagBits::HostVisible);
  const MemoryType type{property_flags, 1};
  CHECK(type.flags() == property_flags);
  CHECK(type.heap_index() == 1);

  const auto heap_flags = MemoryHeapFlags(MemoryHeapFlagBits::DeviceLocal);
  const MemoryHeap heap{4096, heap_flags};
  CHECK(heap.size_bytes() == 4096);
  CHECK(heap.flags() == heap_flags);
}

PF_TEST_CASE("find memory type on synthetic properties", "[gpu]") {
  const DeviceMemoryProperties empty{};
  CHECK_FALSE(
      pf::gpu::find_type(empty, MemoryPropertyFlags(MemoryPropertyFlagBits::HostVisible))
          .has_value());

  const auto device_local_and_visible =
      MemoryPropertyFlags(MemoryPropertyFlagBits::DeviceLocal) |
      MemoryPropertyFlags(MemoryPropertyFlagBits::HostVisible);
  const std::array<MemoryType, 3> types{
      MemoryType{device_local_and_visible, 0},
      MemoryType{MemoryPropertyFlags(MemoryPropertyFlagBits::DeviceLocal), 0},
      MemoryType{MemoryPropertyFlags(MemoryPropertyFlagBits::HostVisible) |
                     MemoryPropertyFlags(MemoryPropertyFlagBits::HostCoherent),
                 1}};
  const std::array<MemoryHeap, 2> heaps{
      MemoryHeap{std::uint64_t{1} << 20,
                 MemoryHeapFlags(MemoryHeapFlagBits::DeviceLocal)},
      MemoryHeap{std::uint64_t{1} << 22, MemoryHeapFlags(MemoryHeapFlagBits::None)}};
  const DeviceMemoryProperties properties{types, heaps};

  const auto superset = pf::gpu::find_type(
      properties, MemoryPropertyFlags(MemoryPropertyFlagBits::DeviceLocal));
  REQUIRE(superset.has_value());
  CHECK(*superset == 0u);

  const auto exact_late = pf::gpu::find_type(
      properties, MemoryPropertyFlags(MemoryPropertyFlagBits::HostCoherent));
  REQUIRE(exact_late.has_value());
  CHECK(*exact_late == 2u);

  const auto any_type =
      pf::gpu::find_type(properties, MemoryPropertyFlags(MemoryPropertyFlagBits::None));
  REQUIRE(any_type.has_value());
  CHECK(*any_type == 0u);
}

#ifdef PIXELFORGE_REQUIRE_THROWS_ON_FAILURE

PF_TEST_CASE("memory properties require a physical device handle", "[gpu]") {
  DeviceMemoryProperties properties{};
  REQUIRE_PF_REQUIRE_FAIL(
      pf::gpu::memory_properties(pf::gpu::PhysicalDevice{}, properties));
}

PF_TEST_CASE("device memory properties bounds", "[gpu]") {
  const std::array<MemoryType, 1> types{
      MemoryType{MemoryPropertyFlags(MemoryPropertyFlagBits::HostVisible), 0}};
  const std::array<MemoryHeap, 1> heaps{
      MemoryHeap{4096, MemoryHeapFlags(MemoryHeapFlagBits::None)}};
  const DeviceMemoryProperties properties{types, heaps};

  REQUIRE_PF_REQUIRE_FAIL(properties.type(properties.type_count()));
  REQUIRE_PF_REQUIRE_FAIL(properties.heap(properties.heap_count()));

  const std::array<MemoryType, DeviceMemoryProperties::max_types + 1> too_many_types{};
  REQUIRE_PF_REQUIRE_FAIL((DeviceMemoryProperties{too_many_types, heaps}));

  const std::array<MemoryHeap, DeviceMemoryProperties::max_heaps + 1> too_many_heaps{};
  REQUIRE_PF_REQUIRE_FAIL((DeviceMemoryProperties{types, too_many_heaps}));
}

#endif

PF_TEST_CASE("memory properties enumeration", "[gpu]") {
  if (!loader_available()) {
    SKIP("no vulkan loader present");
  }
  pf::gpu::LoaderGuard guard;

  auto instance = make_instance();
  REQUIRE(instance.has_value());

  const auto physical = first_physical_device(*instance);
  if (!physical.has_value()) {
    SKIP("no vulkan device present");
  }

  DeviceMemoryProperties properties{};
  pf::gpu::memory_properties(*physical, properties);

  REQUIRE(properties.type_count() >= 1u);
  REQUIRE(properties.heap_count() >= 1u);

  for (std::uint32_t i = 0; i < properties.type_count(); ++i) {
    CHECK(properties.type(i).heap_index() < properties.heap_count());
  }
  for (std::uint32_t i = 0; i < properties.heap_count(); ++i) {
    CHECK(properties.heap(i).size_bytes() > 0);
  }
}

PF_TEST_CASE("find memory type by required properties", "[gpu]") {
  if (!loader_available()) {
    SKIP("no vulkan loader present");
  }
  pf::gpu::LoaderGuard guard;

  auto instance = make_instance();
  REQUIRE(instance.has_value());

  const auto physical = first_physical_device(*instance);
  if (!physical.has_value()) {
    SKIP("no vulkan device present");
  }

  DeviceMemoryProperties properties{};
  pf::gpu::memory_properties(*physical, properties);

  const auto host_visible = pf::gpu::find_type(
      properties, MemoryPropertyFlags(MemoryPropertyFlagBits::HostVisible));
  REQUIRE(host_visible.has_value());
  const auto found_flags = properties.type(*host_visible).flags();
  CHECK((found_flags & MemoryPropertyFlags(MemoryPropertyFlagBits::HostVisible)) ==
        MemoryPropertyFlags(MemoryPropertyFlagBits::HostVisible));

  const auto host_coherent =
      pf::gpu::find_type(properties,
                         MemoryPropertyFlags(MemoryPropertyFlagBits::HostVisible) |
                             MemoryPropertyFlags(MemoryPropertyFlagBits::HostCoherent));
  if (host_coherent.has_value()) {
    const auto coherent_flags = properties.type(*host_coherent).flags();
    CHECK((coherent_flags & MemoryPropertyFlags(MemoryPropertyFlagBits::HostCoherent)) ==
          MemoryPropertyFlags(MemoryPropertyFlagBits::HostCoherent));
  }
}
