#include <algorithm>
#include <array>
#include <bitset>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <vulkan/vulkan.h>

#include <PixelForgeValidationHelpers/helpers.hpp>

import PixelForge.gpu;
import PixelForge.core;

using pf::RequireFail;
using pf::gpu::Buffer;
using pf::gpu::BufferUsageFlagBits;
using pf::gpu::BufferUsageFlags;
using pf::gpu::CommandDispatcher;
using pf::gpu::DeviceMemoryProperties;
using pf::gpu::download;
using pf::gpu::find_download_staging_class;
using pf::gpu::find_upload_staging_class;
using pf::gpu::memory_class_bits_t;
using pf::gpu::MemoryClass;
using pf::gpu::MemoryHeap;
using pf::gpu::MemoryHeapFlagBits;
using pf::gpu::MemoryHeapFlags;
using pf::gpu::MemoryPropertyFlagBits;
using pf::gpu::MemoryPropertyFlags;
using pf::gpu::Reservation;
using pf::gpu::TimelineSemaphore;
using pf::gpu::upload;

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

constexpr MemoryPropertyFlags flag_device_local{MemoryPropertyFlagBits::DeviceLocal};
constexpr MemoryPropertyFlags flag_visible{MemoryPropertyFlagBits::HostVisible};
constexpr MemoryPropertyFlags flag_coherent{MemoryPropertyFlagBits::HostCoherent};
constexpr MemoryPropertyFlags flag_cached{MemoryPropertyFlagBits::HostCached};

[[nodiscard]] constexpr std::uint64_t
atom_align_up(std::uint64_t value, std::uint64_t atom) {
  return ((value + atom - 1) / atom) * atom;
}

[[nodiscard]] constexpr DeviceMemoryProperties
make_memory_properties(std::span<const MemoryPropertyFlags> flags) {
  std::array<MemoryClass, DeviceMemoryProperties::max_classes> classes{};
  for (std::size_t i = 0; i < flags.size(); ++i) {
    classes[i] = MemoryClass{flags[i], 0};
  }
  const std::array<MemoryHeap, 1> heaps{
      MemoryHeap{std::uint64_t{1} << 22u, MemoryHeapFlags(MemoryHeapFlagBits::None)}};
  return DeviceMemoryProperties{
      std::span<const MemoryClass>{classes.data(), flags.size()}, heaps};
}

[[nodiscard]] std::optional<MemoryClass>
find_non_coherent_class(const DeviceMemoryProperties& properties,
                        memory_class_bits_t allowed_classes) {
  for (std::uint32_t i = 0; i < properties.class_count(); ++i) {
    if (!allowed_classes[i]) {
      continue;
    }
    const auto flags = properties.memory_class(i).flags();
    if ((flags & flag_visible).val() != 0 && (flags & flag_coherent).val() == 0) {
      return properties.memory_class(i);
    }
  }
  return std::nullopt;
}

[[nodiscard]] std::pair<Buffer, Reservation>
make_bound_staging(const pf::gpu::LogicalDevice& device,
                   BufferUsageFlagBits use,
                   std::uint64_t size_bytes) {
  const Buffer::Desc desc{.size_bytes = size_bytes, .use = BufferUsageFlags(use)};
  Buffer buffer{device, desc};
  const auto requirements = buffer.memory_requirements();
  const auto atom = device.physical().properties().limits().non_coherent_atom_size();
  const DeviceMemoryProperties properties{device.physical()};
  const auto preferred =
      use == BufferUsageFlagBits::TransferSrc
          ? find_upload_staging_class(properties, requirements.class_index_bits)
          : find_download_staging_class(properties, requirements.class_index_bits);
  REQUIRE(preferred.has_value());
  const MemoryClass staging_class = *preferred;
  Reservation memory{device,
                     staging_class,
                     atom_align_up(std::max(requirements.size_bytes, size_bytes), atom)};
  buffer.bind(memory);
  return {std::move(buffer), std::move(memory)};
}

} // namespace

constexpr bool
find_class_is_constexpr() {
  const std::array<MemoryClass, 2> classes{
      MemoryClass{MemoryPropertyFlags(MemoryPropertyFlagBits::DeviceLocal), 0},
      MemoryClass{MemoryPropertyFlags(MemoryPropertyFlagBits::HostVisible), 1}};
  const std::array<MemoryHeap, 2> heaps{
      MemoryHeap{std::uint64_t{1} << 20,
                 MemoryHeapFlags(MemoryHeapFlagBits::DeviceLocal)},
      MemoryHeap{std::uint64_t{1} << 22, MemoryHeapFlags(MemoryHeapFlagBits::None)}};
  const DeviceMemoryProperties properties{classes, heaps};

  const auto device_local = pf::gpu::find_class(
      properties, MemoryPropertyFlags(MemoryPropertyFlagBits::DeviceLocal));
  const auto host_coherent = pf::gpu::find_class(
      properties, MemoryPropertyFlags(MemoryPropertyFlagBits::HostCoherent));
  const auto restricted =
      pf::gpu::find_class(properties,
                          MemoryPropertyFlags(MemoryPropertyFlagBits::DeviceLocal),
                          memory_class_bits_t{"001"});
  const auto excluded =
      pf::gpu::find_class(properties,
                          MemoryPropertyFlags(MemoryPropertyFlagBits::DeviceLocal),
                          memory_class_bits_t{"010"});

  return device_local.has_value() && device_local->index() == 0u &&
         (device_local->flags() &
          MemoryPropertyFlags(MemoryPropertyFlagBits::DeviceLocal)) ==
             MemoryPropertyFlags(MemoryPropertyFlagBits::DeviceLocal) &&
         !host_coherent.has_value() && restricted.has_value() &&
         restricted->index() == 0u && !excluded.has_value();
}

static_assert(find_class_is_constexpr());

static_assert(DeviceMemoryProperties{}.class_count() == 0);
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

PF_TEST_CASE("memory class and heap values", "[gpu]") {
  const MemoryClass default_class{};
  CHECK(default_class.flags() == MemoryPropertyFlagBits::None);
  CHECK(default_class.heap_index() == 0);

  const MemoryHeap default_heap{};
  CHECK(default_heap.size_bytes() == 0);
  CHECK(default_heap.flags() == MemoryHeapFlagBits::None);

  const auto property_flags = MemoryPropertyFlags(MemoryPropertyFlagBits::DeviceLocal) |
                              MemoryPropertyFlags(MemoryPropertyFlagBits::HostVisible);
  const MemoryClass memory_class{property_flags, 1};
  CHECK(memory_class.flags() == property_flags);
  CHECK(memory_class.heap_index() == 1);

  const auto heap_flags = MemoryHeapFlags(MemoryHeapFlagBits::DeviceLocal);
  const MemoryHeap heap{4096, heap_flags};
  CHECK(heap.size_bytes() == 4096);
  CHECK(heap.flags() == heap_flags);
}

PF_TEST_CASE("find memory class on synthetic properties", "[gpu]") {
  const DeviceMemoryProperties empty{};
  CHECK_FALSE(
      pf::gpu::find_class(empty, MemoryPropertyFlags(MemoryPropertyFlagBits::HostVisible))
          .has_value());

  const auto device_local_and_visible =
      MemoryPropertyFlags(MemoryPropertyFlagBits::DeviceLocal) |
      MemoryPropertyFlags(MemoryPropertyFlagBits::HostVisible);
  const std::array<MemoryClass, 3> classes{
      MemoryClass{device_local_and_visible, 0},
      MemoryClass{MemoryPropertyFlags(MemoryPropertyFlagBits::DeviceLocal), 0},
      MemoryClass{MemoryPropertyFlags(MemoryPropertyFlagBits::HostVisible) |
                      MemoryPropertyFlags(MemoryPropertyFlagBits::HostCoherent),
                  1}};
  const std::array<MemoryHeap, 2> heaps{
      MemoryHeap{std::uint64_t{1} << 20,
                 MemoryHeapFlags(MemoryHeapFlagBits::DeviceLocal)},
      MemoryHeap{std::uint64_t{1} << 22, MemoryHeapFlags(MemoryHeapFlagBits::None)}};
  const DeviceMemoryProperties properties{classes, heaps};

  const auto superset = pf::gpu::find_class(
      properties, MemoryPropertyFlags(MemoryPropertyFlagBits::DeviceLocal));
  REQUIRE(superset.has_value());
  CHECK(superset->index() == 0u);
  CHECK(superset->heap_index() == 0u);

  const auto exact_late = pf::gpu::find_class(
      properties, MemoryPropertyFlags(MemoryPropertyFlagBits::HostCoherent));
  REQUIRE(exact_late.has_value());
  CHECK(exact_late->index() == 2u);

  const auto any_class =
      pf::gpu::find_class(properties, MemoryPropertyFlags(MemoryPropertyFlagBits::None));
  REQUIRE(any_class.has_value());
  CHECK(any_class->index() == 0u);

  const auto restricted =
      pf::gpu::find_class(properties,
                          MemoryPropertyFlags(MemoryPropertyFlagBits::DeviceLocal),
                          memory_class_bits_t{"010"});
  REQUIRE(restricted.has_value());
  CHECK(restricted->index() == 1u);

  const auto excluded =
      pf::gpu::find_class(properties,
                          MemoryPropertyFlags(MemoryPropertyFlagBits::DeviceLocal),
                          memory_class_bits_t{"100"});
  CHECK_FALSE(excluded.has_value());
}

constexpr bool
staging_class_helpers_are_constexpr() {
  const std::array<MemoryPropertyFlags, 3> flags{
      flag_visible | flag_cached, flag_visible | flag_coherent, flag_device_local};
  const auto properties = make_memory_properties(flags);
  const auto upload = find_upload_staging_class(properties);
  const auto download = find_download_staging_class(properties);
  return upload.has_value() && upload->index() == 1u && download.has_value() &&
         download->index() == 0u &&
         !find_upload_staging_class(properties, memory_class_bits_t{"100"}).has_value();
}

static_assert(staging_class_helpers_are_constexpr());

PF_TEST_CASE("upload staging class preference and fallback", "[gpu]") {
  const std::array<MemoryPropertyFlags, 5> flags{flag_visible | flag_cached,
                                                 flag_visible,
                                                 flag_visible | flag_coherent |
                                                     flag_cached,
                                                 flag_visible | flag_coherent,
                                                 flag_device_local};
  const auto properties = make_memory_properties(flags);

  const auto ideal = find_upload_staging_class(properties);
  REQUIRE(ideal.has_value());
  CHECK(ideal->index() == 3u);

  const auto unified =
      find_upload_staging_class(properties, memory_class_bits_t{"00100"});
  REQUIRE(unified.has_value());
  CHECK(unified->index() == 2u);

  const auto non_coherent =
      find_upload_staging_class(properties, memory_class_bits_t{"00011"});
  REQUIRE(non_coherent.has_value());
  CHECK(non_coherent->index() == 1u);

  const auto cached_fallback =
      find_upload_staging_class(properties, memory_class_bits_t{"00001"});
  REQUIRE(cached_fallback.has_value());
  CHECK(cached_fallback->index() == 0u);

  CHECK_FALSE(
      find_upload_staging_class(properties, memory_class_bits_t{"10000"}).has_value());
  CHECK_FALSE(find_upload_staging_class(DeviceMemoryProperties{}).has_value());
}

PF_TEST_CASE("download staging class preference and fallback", "[gpu]") {
  const std::array<MemoryPropertyFlags, 5> flags{flag_visible | flag_coherent,
                                                 flag_visible | flag_coherent |
                                                     flag_cached,
                                                 flag_visible | flag_cached,
                                                 flag_visible,
                                                 flag_device_local};
  const auto properties = make_memory_properties(flags);

  const auto ideal = find_download_staging_class(properties);
  REQUIRE(ideal.has_value());
  CHECK(ideal->index() == 2u);

  const auto unified =
      find_download_staging_class(properties, memory_class_bits_t{"00010"});
  REQUIRE(unified.has_value());
  CHECK(unified->index() == 1u);

  const auto no_cached =
      find_download_staging_class(properties, memory_class_bits_t{"00001"});
  REQUIRE(no_cached.has_value());
  CHECK(no_cached->index() == 0u);

  const auto any_visible =
      find_download_staging_class(properties, memory_class_bits_t{"01000"});
  REQUIRE(any_visible.has_value());
  CHECK(any_visible->index() == 3u);

  CHECK_FALSE(
      find_download_staging_class(properties, memory_class_bits_t{"10000"}).has_value());
  CHECK_FALSE(find_download_staging_class(DeviceMemoryProperties{}).has_value());
}

#ifdef PIXELFORGE_REQUIRE_THROWS_ON_FAILURE

PF_TEST_CASE("memory properties require a physical device handle", "[gpu]") {
  REQUIRE_PF_REQUIRE_FAIL(DeviceMemoryProperties{pf::gpu::PhysicalDevice{}});
}

PF_TEST_CASE("device memory properties bounds", "[gpu]") {
  const std::array<MemoryClass, 1> classes{
      MemoryClass{MemoryPropertyFlags(MemoryPropertyFlagBits::HostVisible), 0}};
  const std::array<MemoryHeap, 1> heaps{
      MemoryHeap{4096, MemoryHeapFlags(MemoryHeapFlagBits::None)}};
  const DeviceMemoryProperties properties{classes, heaps};

  REQUIRE_PF_REQUIRE_FAIL(properties.memory_class(properties.class_count()));
  REQUIRE_PF_REQUIRE_FAIL(properties.heap(properties.heap_count()));

  const std::array<MemoryClass, DeviceMemoryProperties::max_classes + 1>
      too_many_classes{};
  REQUIRE_PF_REQUIRE_FAIL((DeviceMemoryProperties{too_many_classes, heaps}));

  const std::array<MemoryHeap, DeviceMemoryProperties::max_heaps + 1> too_many_heaps{};
  REQUIRE_PF_REQUIRE_FAIL((DeviceMemoryProperties{classes, too_many_heaps}));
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

  const DeviceMemoryProperties properties{*physical};

  REQUIRE(properties.class_count() >= 1u);
  REQUIRE(properties.heap_count() >= 1u);

  for (std::uint32_t i = 0; i < properties.class_count(); ++i) {
    CHECK(properties.memory_class(i).heap_index() < properties.heap_count());
  }
  for (std::uint32_t i = 0; i < properties.heap_count(); ++i) {
    CHECK(properties.heap(i).size_bytes() > 0);
  }
}

PF_TEST_CASE("find memory class by required properties", "[gpu]") {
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

  const DeviceMemoryProperties properties{*physical};

  const auto host_visible = pf::gpu::find_class(
      properties, MemoryPropertyFlags(MemoryPropertyFlagBits::HostVisible));
  REQUIRE(host_visible.has_value());
  REQUIRE(host_visible->index() < properties.class_count());
  const auto found_flags = host_visible->flags();
  CHECK((found_flags & MemoryPropertyFlags(MemoryPropertyFlagBits::HostVisible)) ==
        MemoryPropertyFlags(MemoryPropertyFlagBits::HostVisible));

  const auto host_coherent =
      pf::gpu::find_class(properties,
                          MemoryPropertyFlags(MemoryPropertyFlagBits::HostVisible) |
                              MemoryPropertyFlags(MemoryPropertyFlagBits::HostCoherent));
  if (host_coherent.has_value()) {
    const auto coherent_flags = host_coherent->flags();
    CHECK((coherent_flags & MemoryPropertyFlags(MemoryPropertyFlagBits::HostCoherent)) ==
          MemoryPropertyFlags(MemoryPropertyFlagBits::HostCoherent));
  }
}

namespace {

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

PF_TEST_CASE("buffer usage bit conversion", "[gpu]") {
  const auto check_bit = [](VkBufferUsageFlagBits native_bit, BufferUsageFlagBits bit) {
    CHECK(pf::gpu::from_native(native_bit) == bit);
    CHECK(pf::gpu::to_native(bit) == native_bit);
  };

  check_bit(VK_BUFFER_USAGE_TRANSFER_SRC_BIT, BufferUsageFlagBits::TransferSrc);
  check_bit(VK_BUFFER_USAGE_TRANSFER_DST_BIT, BufferUsageFlagBits::TransferDst);
  check_bit(VK_BUFFER_USAGE_UNIFORM_TEXEL_BUFFER_BIT,
            BufferUsageFlagBits::UniformTexelBuffer);
  check_bit(VK_BUFFER_USAGE_STORAGE_TEXEL_BUFFER_BIT,
            BufferUsageFlagBits::StorageTexelBuffer);
  check_bit(VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, BufferUsageFlagBits::UniformBuffer);
  check_bit(VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, BufferUsageFlagBits::StorageBuffer);
  check_bit(VK_BUFFER_USAGE_INDEX_BUFFER_BIT, BufferUsageFlagBits::IndexBuffer);
  check_bit(VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, BufferUsageFlagBits::VertexBuffer);
  check_bit(VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT, BufferUsageFlagBits::IndirectBuffer);
  check_bit(VK_BUFFER_USAGE_CONDITIONAL_RENDERING_BIT_EXT,
            BufferUsageFlagBits::ConditionalRenderingExt);
  check_bit(VK_BUFFER_USAGE_SHADER_BINDING_TABLE_BIT_KHR,
            BufferUsageFlagBits::ShaderBindingTableKhr);
  check_bit(VK_BUFFER_USAGE_TRANSFORM_FEEDBACK_BUFFER_BIT_EXT,
            BufferUsageFlagBits::TransformFeedbackBufferExt);
  check_bit(VK_BUFFER_USAGE_TRANSFORM_FEEDBACK_COUNTER_BUFFER_BIT_EXT,
            BufferUsageFlagBits::TransformFeedbackCounterBufferExt);
  check_bit(VK_BUFFER_USAGE_VIDEO_DECODE_SRC_BIT_KHR,
            BufferUsageFlagBits::VideoDecodeSrcKhr);
  check_bit(VK_BUFFER_USAGE_VIDEO_DECODE_DST_BIT_KHR,
            BufferUsageFlagBits::VideoDecodeDstKhr);
  check_bit(VK_BUFFER_USAGE_VIDEO_ENCODE_DST_BIT_KHR,
            BufferUsageFlagBits::VideoEncodeDstKhr);
  check_bit(VK_BUFFER_USAGE_VIDEO_ENCODE_SRC_BIT_KHR,
            BufferUsageFlagBits::VideoEncodeSrcKhr);
  check_bit(VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR,
            BufferUsageFlagBits::AccelerationStructureBuildInputReadOnlyKhr);
  check_bit(VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_STORAGE_BIT_KHR,
            BufferUsageFlagBits::AccelerationStructureStorageKhr);
  check_bit(VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT,
            BufferUsageFlagBits::ShaderDeviceAddress);
  check_bit(VK_BUFFER_USAGE_MICROMAP_BUILD_INPUT_READ_ONLY_BIT_EXT,
            BufferUsageFlagBits::MicromapBuildInputReadOnlyExt);
  check_bit(VK_BUFFER_USAGE_MICROMAP_STORAGE_BIT_EXT,
            BufferUsageFlagBits::MicromapStorageExt);
  check_bit(VK_BUFFER_USAGE_SAMPLER_DESCRIPTOR_BUFFER_BIT_EXT,
            BufferUsageFlagBits::SamplerDescriptorBufferExt);
  check_bit(VK_BUFFER_USAGE_RESOURCE_DESCRIPTOR_BUFFER_BIT_EXT,
            BufferUsageFlagBits::ResourceDescriptorBufferExt);
  check_bit(VK_BUFFER_USAGE_PUSH_DESCRIPTORS_DESCRIPTOR_BUFFER_BIT_EXT,
            BufferUsageFlagBits::PushDescriptorsDescriptorBufferExt);
  check_bit(VK_BUFFER_USAGE_DESCRIPTOR_HEAP_BIT_EXT,
            BufferUsageFlagBits::DescriptorHeapExt);
  check_bit(VK_BUFFER_USAGE_TILE_MEMORY_BIT_QCOM, BufferUsageFlagBits::TileMemoryQcom);

  const auto flags = BufferUsageFlags(BufferUsageFlagBits::TransferSrc) |
                     BufferUsageFlags(BufferUsageFlagBits::StorageBuffer);
  const VkBufferUsageFlags native_flags =
      VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
  CHECK(pf::gpu::to_native(flags) == native_flags);
}

PF_TEST_CASE("logical device exposes its physical device", "[gpu]") {
  if (!loader_available()) {
    SKIP("no vulkan loader present");
  }
  pf::gpu::LoaderGuard guard;

  auto instance = make_instance();
  REQUIRE(instance.has_value());

  auto result = make_logical_device(*instance);
  if (!result.has_value()) {
    SKIP("no compute-capable vulkan device present");
  }

  CHECK(result->physical.native_handle() != VK_NULL_HANDLE);
  CHECK(result->device.physical().native_handle() == result->physical.native_handle());

  pf::gpu::LogicalDevice moved{std::move(result->device)};
  CHECK(moved.physical().native_handle() == result->physical.native_handle());
  CHECK(result->device.is_null());
  CHECK(result->device.physical().is_null());

  result->device = std::move(moved);
  CHECK(result->device.physical().native_handle() == result->physical.native_handle());
  CHECK(moved.is_null());
  CHECK(moved.physical().is_null());
}

PF_TEST_CASE("buffer creation and move", "[gpu]") {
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

  const Buffer::Desc desc{.size_bytes = 4096,
                          .use = BufferUsageFlags(BufferUsageFlagBits::StorageBuffer) |
                                 BufferUsageFlags(BufferUsageFlagBits::TransferSrc) |
                                 BufferUsageFlags(BufferUsageFlagBits::TransferDst)};
  Buffer buffer{result->device, desc};
  CHECK(buffer.size_bytes() == 4096);
  CHECK(buffer.usage() == desc.use);
  CHECK(buffer.native_buffer() != VK_NULL_HANDLE);
  CHECK_FALSE(buffer.is_null());
  CHECK_FALSE(buffer.is_bound());
  const auto requirements = buffer.memory_requirements();
  CHECK(requirements.size_bytes >= 4096);
  CHECK(requirements.class_index_bits.any());

  Buffer moved{std::move(buffer)};
  CHECK(moved.size_bytes() == 4096);
  CHECK(moved.usage() == desc.use);
  CHECK(moved.memory_requirements().size_bytes >= 4096);
  CHECK_FALSE(moved.is_null());
  CHECK_FALSE(moved.is_bound());
  CHECK(buffer.is_null());
  CHECK_FALSE(buffer.is_bound());
  CHECK(buffer.size_bytes() == 0);
  CHECK(buffer.usage() == BufferUsageFlagBits::None);
  CHECK(buffer.memory_requirements().size_bytes == 0);

  buffer = std::move(moved);
  CHECK_FALSE(buffer.is_null());
  CHECK_FALSE(buffer.is_bound());
  CHECK(moved.is_null());
  CHECK_FALSE(moved.is_bound());
}

PF_TEST_CASE("memory reservation creation and move", "[gpu]") {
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

  const Reservation::Desc desc{
      .size_bytes = 256,
      .memory = MemoryPropertyFlags(MemoryPropertyFlagBits::DeviceLocal)};
  Reservation reservation{result->device, desc};
  CHECK(reservation.allocation_size() == 256);
  CHECK(reservation.native_memory() != VK_NULL_HANDLE);
  CHECK_FALSE(reservation.is_null());
  CHECK((reservation.memory_class().flags() &
         MemoryPropertyFlags(MemoryPropertyFlagBits::DeviceLocal))
            .val() != 0);

  const DeviceMemoryProperties properties{result->physical};
  CHECK(reservation.memory_class().index() < properties.class_count());
  CHECK(reservation.memory_class().heap_index() < properties.heap_count());

  Reservation moved{std::move(reservation)};
  CHECK(moved.allocation_size() == 256);
  CHECK(moved.native_memory() != VK_NULL_HANDLE);
  CHECK_FALSE(moved.is_null());
  CHECK(reservation.is_null());
  CHECK(reservation.allocation_size() == 0);

  reservation = std::move(moved);
  CHECK_FALSE(reservation.is_null());
  CHECK(moved.is_null());
}

PF_TEST_CASE("memory reservation from an explicit memory class", "[gpu]") {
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

  const Buffer::Desc buffer_desc{
      .size_bytes = 256, .use = BufferUsageFlags(BufferUsageFlagBits::StorageBuffer)};
  Buffer buffer{result->device, buffer_desc};
  const auto requirements = buffer.memory_requirements();

  const DeviceMemoryProperties properties{result->physical};
  const auto host_visible =
      pf::gpu::find_class(properties,
                          MemoryPropertyFlags(MemoryPropertyFlagBits::HostVisible) |
                              MemoryPropertyFlags(MemoryPropertyFlagBits::HostCoherent),
                          requirements.class_index_bits);
  if (!host_visible.has_value()) {
    SKIP("no host-visible class permitted for this buffer");
  }

  Reservation memory{result->device, *host_visible, requirements.size_bytes};
  CHECK_FALSE(memory.is_null());
  CHECK(memory.native_memory() != VK_NULL_HANDLE);
  CHECK(memory.allocation_size() == requirements.size_bytes);
  CHECK(memory.memory_class().index() == host_visible->index());
  CHECK(memory.memory_class().heap_index() == host_visible->heap_index());
  CHECK_FALSE(buffer.is_bound());
  buffer.bind(memory);
  CHECK(buffer.is_bound());
}

PF_TEST_CASE("buffer binding state moves with the buffer", "[gpu]") {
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

  const Buffer::Desc desc{.size_bytes = 256,
                          .use = BufferUsageFlags(BufferUsageFlagBits::StorageBuffer)};
  Buffer buffer{result->device, desc};
  CHECK_FALSE(buffer.is_bound());

  const auto requirements = buffer.memory_requirements();
  const Reservation::Desc memory_desc{
      .size_bytes = requirements.size_bytes,
      .memory = MemoryPropertyFlags(MemoryPropertyFlagBits::DeviceLocal),
      .class_index_bits = requirements.class_index_bits};
  Reservation memory{result->device, memory_desc};
  buffer.bind(memory);
  CHECK(buffer.is_bound());

  Buffer moved{std::move(buffer)};
  CHECK(moved.is_bound());
  CHECK_FALSE(buffer.is_bound());

  buffer = std::move(moved);
  CHECK(buffer.is_bound());
  CHECK_FALSE(moved.is_bound());
}

PF_TEST_CASE("buffer binds and maps at an offset into a reservation", "[gpu]") {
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

  const auto atom = result->physical.properties().limits().non_coherent_atom_size();
  const Buffer::Desc desc{.size_bytes = 2 * atom,
                          .use = BufferUsageFlags(BufferUsageFlagBits::TransferSrc) |
                                 BufferUsageFlags(BufferUsageFlagBits::TransferDst)};
  Buffer buffer{result->device, desc};
  const auto requirements = buffer.memory_requirements();
  const std::uint64_t offset = std::max(requirements.alignment_bytes, atom);
  const std::uint64_t reservation_size =
      offset + atom_align_up(requirements.size_bytes, atom) + offset;
  const Reservation::Desc memory_desc{
      .size_bytes = reservation_size,
      .memory = MemoryPropertyFlags(MemoryPropertyFlagBits::HostVisible) |
                MemoryPropertyFlags(MemoryPropertyFlagBits::HostCoherent),
      .class_index_bits = requirements.class_index_bits};
  Reservation memory{result->device, memory_desc};
  buffer.bind(memory, offset);
  REQUIRE(buffer.is_bound());

  const pf::Buffer bytes = buffer.map();
  REQUIRE(bytes.data != nullptr);
  REQUIRE(bytes.size == buffer.size_bytes());
  for (std::size_t i = 0; i < bytes.size; ++i) {
    bytes.data[i] = static_cast<std::byte>(i);
  }
  buffer.flush();
  buffer.invalidate();
  for (std::size_t i = 0; i < bytes.size; ++i) {
    CHECK(bytes.data[i] == static_cast<std::byte>(i));
  }
  buffer.unmap();
}

PF_TEST_CASE("reservation commits a bound buffer", "[gpu]") {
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

  const auto atom = result->physical.properties().limits().non_coherent_atom_size();
  const Buffer::Desc buffer_desc{.size_bytes = 2 * atom,
                                 .use =
                                     BufferUsageFlags(BufferUsageFlagBits::TransferSrc) |
                                     BufferUsageFlags(BufferUsageFlagBits::TransferDst)};
  Buffer probe{result->device, buffer_desc};
  const auto requirements = probe.memory_requirements();
  const std::uint64_t offset = std::max(requirements.alignment_bytes, atom);
  const std::uint64_t reservation_size =
      offset + atom_align_up(requirements.size_bytes, atom) + offset;
  const Reservation::Desc memory_desc{
      .size_bytes = reservation_size,
      .memory = MemoryPropertyFlags(MemoryPropertyFlagBits::HostVisible) |
                MemoryPropertyFlags(MemoryPropertyFlagBits::HostCoherent),
      .class_index_bits = requirements.class_index_bits};
  Reservation memory{result->device, memory_desc};

  Buffer committed = memory.commit(result->device, buffer_desc, offset);
  REQUIRE(committed.is_bound());
  CHECK(committed.size_bytes() == 2 * atom);

  const pf::Buffer bytes = committed.map();
  REQUIRE(bytes.size == 2 * atom);
  for (std::size_t i = 0; i < bytes.size; ++i) {
    bytes.data[i] = static_cast<std::byte>(i);
  }
  committed.flush();
  committed.invalidate();
  for (std::size_t i = 0; i < bytes.size; ++i) {
    CHECK(bytes.data[i] == static_cast<std::byte>(i));
  }
  committed.unmap();

  Reservation whole{result->device,
                    Reservation::Desc{.size_bytes = requirements.size_bytes,
                                      .memory = MemoryPropertyFlags(
                                          MemoryPropertyFlagBits::DeviceLocal),
                                      .class_index_bits = requirements.class_index_bits}};
  Buffer at_zero = whole.commit(result->device, buffer_desc);
  CHECK(at_zero.is_bound());
  CHECK(at_zero.size_bytes() == 2 * atom);
}

PF_TEST_CASE("sibling buffers map one host-visible reservation", "[gpu]") {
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

  const auto atom = result->physical.properties().limits().non_coherent_atom_size();
  const Buffer::Desc desc{.size_bytes = 2 * atom,
                          .use = BufferUsageFlags(BufferUsageFlagBits::TransferSrc) |
                                 BufferUsageFlags(BufferUsageFlagBits::TransferDst)};
  Buffer probe{result->device, desc};
  const auto requirements = probe.memory_requirements();
  const std::uint64_t offset = std::max(requirements.alignment_bytes, atom);
  const std::uint64_t stride = atom_align_up(requirements.size_bytes, offset);
  const Reservation::Desc memory_desc{
      .size_bytes = offset + 2 * stride,
      .memory = MemoryPropertyFlags(MemoryPropertyFlagBits::HostVisible) |
                MemoryPropertyFlags(MemoryPropertyFlagBits::HostCoherent),
      .class_index_bits = requirements.class_index_bits};
  Reservation memory{result->device, memory_desc};

  Buffer first = memory.commit(result->device, desc, offset);
  Buffer second = memory.commit(result->device, desc, offset + stride);
  REQUIRE(first.is_bound());
  REQUIRE(second.is_bound());

  const pf::Buffer first_view = first.map();
  const pf::Buffer second_view = second.map();
  REQUIRE(first_view.data != nullptr);
  REQUIRE(second_view.data != nullptr);
  REQUIRE(first_view.size == desc.size_bytes);
  REQUIRE(second_view.size == desc.size_bytes);
  CHECK(first_view.data != second_view.data);
  CHECK(second_view.data - first_view.data == static_cast<std::ptrdiff_t>(stride));
  CHECK(first.is_host_mapped());
  CHECK(second.is_host_mapped());
  CHECK(first.host_mapping().data == first_view.data);
  CHECK(second.host_mapping().data == second_view.data);

  for (std::size_t i = 0; i < first_view.size; ++i) {
    first_view.data[i] = static_cast<std::byte>(i);
    second_view.data[i] = static_cast<std::byte>(255u - i);
  }
  first.flush();
  second.flush();
  first.invalidate();
  second.invalidate();
  for (std::size_t i = 0; i < first_view.size; ++i) {
    CHECK(first_view.data[i] == static_cast<std::byte>(i));
    CHECK(second_view.data[i] == static_cast<std::byte>(255u - i));
  }
  first.unmap();
  second.unmap();
  CHECK_FALSE(first.is_host_mapped());
  CHECK_FALSE(second.is_host_mapped());
}

PF_TEST_CASE("host-visible buffer binding and mapping round trip", "[gpu]") {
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

  const auto atom = result->physical.properties().limits().non_coherent_atom_size();
  const Buffer::Desc buffer_desc{.size_bytes = 2 * atom,
                                 .use =
                                     BufferUsageFlags(BufferUsageFlagBits::TransferSrc) |
                                     BufferUsageFlags(BufferUsageFlagBits::TransferDst)};
  Buffer buffer{result->device, buffer_desc};

  const auto requirements = buffer.memory_requirements();
  const Reservation::Desc memory_desc{
      .size_bytes = atom_align_up(requirements.size_bytes, atom),
      .memory = MemoryPropertyFlags(MemoryPropertyFlagBits::HostVisible) |
                MemoryPropertyFlags(MemoryPropertyFlagBits::HostCoherent),
      .class_index_bits = requirements.class_index_bits};
  Reservation memory{result->device, memory_desc};
  CHECK((memory.memory_class().flags() &
         MemoryPropertyFlags(MemoryPropertyFlagBits::HostVisible))
            .val() != 0);
  CHECK_FALSE(buffer.is_bound());
  buffer.bind(memory);
  CHECK(buffer.is_bound());

  {
    const pf::Buffer bytes = buffer.map();
#ifdef PIXELFORGE_REQUIRE_THROWS_ON_FAILURE
    REQUIRE_PF_REQUIRE_FAIL(buffer.map());
#endif
    REQUIRE(bytes.size == buffer.size_bytes());
    for (std::size_t i = 0; i < bytes.size; ++i) {
      bytes.data[i] = static_cast<std::byte>(i);
    }
    buffer.flush();
  }
  buffer.unmap();

  {
    const pf::Buffer bytes = buffer.map();
    REQUIRE(bytes.size == buffer.size_bytes());
    buffer.invalidate();
    for (std::size_t i = 0; i < bytes.size; ++i) {
      CHECK(bytes.data[i] == static_cast<std::byte>(i));
    }
  }
  buffer.unmap();
}

PF_TEST_CASE("memory reservation rejects unsatisfiable properties", "[gpu]") {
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

  // Spec: no memory class may be both protected and host visible.
  const Reservation::Desc protected_desc{
      .size_bytes = 256,
      .memory = MemoryPropertyFlags(MemoryPropertyFlagBits::Protected) |
                MemoryPropertyFlags(MemoryPropertyFlagBits::HostVisible)};
  REQUIRE_THROWS_AS((Reservation{result->device, protected_desc}), pf::Exception);

  const Reservation::Desc unpermitted_desc{
      .size_bytes = 256,
      .memory = MemoryPropertyFlags(MemoryPropertyFlagBits::DeviceLocal),
      .class_index_bits = {}};
  REQUIRE_THROWS_AS((Reservation{result->device, unpermitted_desc}), pf::Exception);
}

#ifdef PIXELFORGE_REQUIRE_THROWS_ON_FAILURE

PF_TEST_CASE("buffers and reservations require valid construction and binding", "[gpu]") {
  if (!loader_available()) {
    SKIP("no vulkan loader present");
  }
  pf::gpu::LoaderGuard guard;

  auto instance = make_instance();
  REQUIRE(instance.has_value());

  auto result = make_logical_device(*instance);
  if (!result.has_value()) {
    SKIP("no compute-capable vulkan device present");
  }

  const Buffer::Desc valid_buffer{
      .size_bytes = 256, .use = BufferUsageFlags(BufferUsageFlagBits::StorageBuffer)};

  pf::gpu::LogicalDevice owner{std::move(result->device)};
  REQUIRE_PF_REQUIRE_FAIL((Buffer{result->device, valid_buffer}));
  REQUIRE_PF_REQUIRE_FAIL(
      (Buffer{owner, Buffer::Desc{.size_bytes = 0, .use = valid_buffer.use}}));
  REQUIRE_PF_REQUIRE_FAIL(
      (Buffer{owner,
              Buffer::Desc{.size_bytes = 256,
                           .use = BufferUsageFlags(BufferUsageFlagBits::None)}}));

  const Reservation::Desc valid_memory{
      .size_bytes = 256,
      .memory = MemoryPropertyFlags(MemoryPropertyFlagBits::DeviceLocal)};
  REQUIRE_PF_REQUIRE_FAIL((Reservation{result->device, valid_memory}));
  REQUIRE_PF_REQUIRE_FAIL((Reservation{
      owner, Reservation::Desc{.size_bytes = 0, .memory = valid_memory.memory}}));

  Buffer buffer{owner, valid_buffer};
  const auto requirements = buffer.memory_requirements();
  Reservation good{owner,
                   Reservation::Desc{
                       .size_bytes = requirements.size_bytes,
                       .memory = MemoryPropertyFlags(MemoryPropertyFlagBits::DeviceLocal),
                       .class_index_bits = requirements.class_index_bits}};
  Reservation moved_from{std::move(good)};
  REQUIRE_PF_REQUIRE_FAIL((Reservation{result->device, moved_from.memory_class(), 256}));
  REQUIRE_PF_REQUIRE_FAIL((Reservation{owner, moved_from.memory_class(), 0}));
  REQUIRE_PF_REQUIRE_FAIL(buffer.bind(good));
  CHECK_FALSE(buffer.is_bound());
  REQUIRE_PF_REQUIRE_FAIL(good.memory_class());
  REQUIRE_PF_REQUIRE_FAIL(good.commit(owner, valid_buffer));

  Buffer moved_buffer{std::move(buffer)};
  REQUIRE_PF_REQUIRE_FAIL(buffer.bind(moved_from));
  CHECK_FALSE(buffer.is_bound());

  const Buffer::Desc big_buffer{
      .size_bytes = 8192, .use = BufferUsageFlags(BufferUsageFlagBits::StorageBuffer)};
  Buffer big{owner, big_buffer};
  Reservation small{owner, valid_memory};
  REQUIRE_PF_REQUIRE_FAIL(big.bind(small));
  CHECK_FALSE(big.is_bound());

  Reservation ample{
      owner,
      Reservation::Desc{
          .size_bytes = requirements.size_bytes + 2 * requirements.alignment_bytes,
          .memory = MemoryPropertyFlags(MemoryPropertyFlagBits::DeviceLocal),
          .class_index_bits = requirements.class_index_bits}};
  Buffer offset_buffer{owner, valid_buffer};
  REQUIRE_PF_REQUIRE_FAIL(offset_buffer.bind(ample, requirements.alignment_bytes + 1));
  REQUIRE_PF_REQUIRE_FAIL(offset_buffer.bind(ample, ample.allocation_size()));
  CHECK_FALSE(offset_buffer.is_bound());

  Buffer unbound_buffer{owner, valid_buffer};
  REQUIRE_PF_REQUIRE_FAIL(unbound_buffer.map());
  REQUIRE_PF_REQUIRE_FAIL(unbound_buffer.unmap());

  const Reservation::Desc device_local_desc{
      .size_bytes = requirements.size_bytes,
      .memory = MemoryPropertyFlags(MemoryPropertyFlagBits::DeviceLocal),
      .class_index_bits = requirements.class_index_bits};
  Reservation device_local{owner, device_local_desc};
  Buffer bound_buffer{owner, valid_buffer};
  bound_buffer.bind(device_local);
  const auto device_local_flags = device_local.memory_class().flags();
  if ((device_local_flags & MemoryPropertyFlags(MemoryPropertyFlagBits::HostVisible))
          .val() == 0) {
    REQUIRE_PF_REQUIRE_FAIL(bound_buffer.map());
  } else {
    (void) bound_buffer.map();
    bound_buffer.unmap();
  }
  REQUIRE_PF_REQUIRE_FAIL(bound_buffer.unmap());
  REQUIRE_PF_REQUIRE_FAIL(bound_buffer.flush());
  REQUIRE_PF_REQUIRE_FAIL(bound_buffer.invalidate());
}

PF_TEST_CASE("host-visible reservations and bindings enforce atom alignment", "[gpu]") {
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

  const auto atom = result->physical.properties().limits().non_coherent_atom_size();
  if (atom <= 1) {
    SKIP("nonCoherentAtomSize does not require alignment");
  }

  const Buffer::Desc desc{.size_bytes = 2 * atom,
                          .use = BufferUsageFlags(BufferUsageFlagBits::StorageBuffer)};
  Buffer buffer{result->device, desc};
  const auto requirements = buffer.memory_requirements();

  const DeviceMemoryProperties properties{result->physical};
  const auto host_visible =
      pf::gpu::find_class(properties,
                          MemoryPropertyFlags(MemoryPropertyFlagBits::HostVisible),
                          requirements.class_index_bits);
  if (!host_visible.has_value()) {
    SKIP("no host-visible class permitted for this buffer");
  }

  const std::uint64_t offset = std::max(requirements.alignment_bytes, atom);
  const std::uint64_t aligned_size =
      offset + atom_align_up(requirements.size_bytes, atom);
  const Reservation::Desc bad_desc{
      .size_bytes = aligned_size + 1,
      .memory = MemoryPropertyFlags(MemoryPropertyFlagBits::HostVisible),
      .class_index_bits = requirements.class_index_bits};
  REQUIRE_PF_REQUIRE_FAIL((Reservation{result->device, bad_desc}));
  REQUIRE_PF_REQUIRE_FAIL((Reservation{result->device, *host_visible, aligned_size + 1}));

  Reservation memory{result->device, *host_visible, aligned_size};
  CHECK(memory.non_coherent_atom_size() == atom);

  Buffer misaligned_offset{result->device, desc};
  REQUIRE_PF_REQUIRE_FAIL(misaligned_offset.bind(memory, offset + 1));
  CHECK_FALSE(misaligned_offset.is_bound());

  const Buffer::Desc odd_desc{.size_bytes = 2 * atom - 1, .use = desc.use};
  Buffer misaligned_size{result->device, odd_desc};
  REQUIRE_PF_REQUIRE_FAIL(misaligned_size.bind(memory));
  CHECK_FALSE(misaligned_size.is_bound());

  Buffer aligned{result->device, desc};
  aligned.bind(memory, offset);
  CHECK(aligned.is_bound());
}

PF_TEST_CASE("upload and download require valid arguments", "[gpu]") {
  if (!loader_available()) {
    SKIP("no vulkan loader present");
  }
  pf::gpu::LoaderGuard guard;

  auto instance = make_instance();
  REQUIRE(instance.has_value());

  auto result = make_logical_device(*instance);
  if (!result.has_value()) {
    SKIP("no compute-capable vulkan device present");
  }

  pf::gpu::LogicalDevice owner{std::move(result->device)};
  const pf::gpu::DeviceQueue queue{owner, result->family};
  CommandDispatcher dispatcher{owner, queue};
  TimelineSemaphore signal{owner};

  const Buffer::Desc transferable{.size_bytes = 256,
                                  .use =
                                      BufferUsageFlags(BufferUsageFlagBits::TransferSrc) |
                                      BufferUsageFlags(BufferUsageFlagBits::TransferDst)};
  Buffer buffer{owner, transferable};
  const auto requirements = buffer.memory_requirements();
  Reservation memory{
      owner,
      Reservation::Desc{.size_bytes = requirements.size_bytes,
                        .memory =
                            MemoryPropertyFlags(MemoryPropertyFlagBits::HostVisible) |
                            MemoryPropertyFlags(MemoryPropertyFlagBits::HostCoherent),
                        .class_index_bits = requirements.class_index_bits}};
  buffer.bind(memory);

  const std::array<std::byte, 256> payload{};
  std::array<std::byte, 256> storage{};
  const std::array<std::byte, 512> oversized_payload{};
  std::array<std::byte, 512> oversized_storage{};
  const pf::BufferView payload_view = pf::BufferView::from(payload);
  pf::Buffer storage_view = pf::Buffer::from(storage);
  const pf::BufferView oversized_payload_view = pf::BufferView::from(oversized_payload);
  pf::Buffer oversized_storage_view = pf::Buffer::from(oversized_storage);

  auto [upload_staging, upload_memory] =
      make_bound_staging(owner, BufferUsageFlagBits::TransferSrc, 256);
  auto [download_staging, download_memory] =
      make_bound_staging(owner, BufferUsageFlagBits::TransferDst, 256);

  auto [unmapped_upload_staging, unmapped_upload_memory] =
      make_bound_staging(owner, BufferUsageFlagBits::TransferSrc, 256);
  auto [unmapped_download_staging, unmapped_download_memory] =
      make_bound_staging(owner, BufferUsageFlagBits::TransferDst, 256);
  REQUIRE_PF_REQUIRE_FAIL(
      upload(dispatcher, signal, unmapped_upload_staging, buffer, payload_view));
  REQUIRE_PF_REQUIRE_FAIL(
      download(dispatcher, signal, unmapped_download_staging, buffer, storage_view));

  (void) upload_staging.map();
  (void) download_staging.map();

  REQUIRE_PF_REQUIRE_FAIL(
      upload(dispatcher, signal, upload_staging, buffer, pf::BufferView::null()));
  REQUIRE_PF_REQUIRE_FAIL(
      download(dispatcher, signal, download_staging, buffer, pf::Buffer::null()));

  REQUIRE_PF_REQUIRE_FAIL(
      upload(dispatcher, signal, upload_staging, buffer, oversized_payload_view));
  REQUIRE_PF_REQUIRE_FAIL(
      download(dispatcher, signal, download_staging, buffer, oversized_storage_view));

  const Buffer::Desc source_only{
      .size_bytes = 256, .use = BufferUsageFlags(BufferUsageFlagBits::TransferSrc)};
  const Buffer no_transfer_destination{owner, source_only};
  REQUIRE_PF_REQUIRE_FAIL(
      upload(dispatcher, signal, upload_staging, no_transfer_destination, payload_view));

  const Buffer::Desc destination_only{
      .size_bytes = 256, .use = BufferUsageFlags(BufferUsageFlagBits::TransferDst)};
  const Buffer no_transfer_source{owner, destination_only};
  REQUIRE_PF_REQUIRE_FAIL(
      download(dispatcher, signal, download_staging, no_transfer_source, storage_view));

  REQUIRE_PF_REQUIRE_FAIL(
      upload(dispatcher, signal, download_staging, buffer, payload_view));
  REQUIRE_PF_REQUIRE_FAIL(
      download(dispatcher, signal, upload_staging, buffer, storage_view));

  auto [small_upload_staging, small_upload_memory] =
      make_bound_staging(owner, BufferUsageFlagBits::TransferSrc, 128);
  (void) small_upload_staging.map();
  REQUIRE_PF_REQUIRE_FAIL(
      upload(dispatcher, signal, small_upload_staging, buffer, payload_view));
  auto [small_download_staging, small_download_memory] =
      make_bound_staging(owner, BufferUsageFlagBits::TransferDst, 128);
  (void) small_download_staging.map();
  REQUIRE_PF_REQUIRE_FAIL(
      download(dispatcher, signal, small_download_staging, buffer, storage_view));

  Buffer unbound_staging{
      owner,
      Buffer::Desc{.size_bytes = 256,
                   .use = BufferUsageFlags(BufferUsageFlagBits::TransferSrc)}};
  REQUIRE_PF_REQUIRE_FAIL(
      upload(dispatcher, signal, unbound_staging, buffer, payload_view));
  Buffer unbound_download_staging{
      owner,
      Buffer::Desc{.size_bytes = 256,
                   .use = BufferUsageFlags(BufferUsageFlagBits::TransferDst)}};
  REQUIRE_PF_REQUIRE_FAIL(
      download(dispatcher, signal, unbound_download_staging, buffer, storage_view));

  Buffer unbound_destination{
      owner,
      Buffer::Desc{.size_bytes = 256,
                   .use = BufferUsageFlags(BufferUsageFlagBits::TransferDst)}};
  REQUIRE_PF_REQUIRE_FAIL(
      upload(dispatcher, signal, upload_staging, unbound_destination, payload_view));
  Buffer unbound_source{
      owner,
      Buffer::Desc{.size_bytes = 256,
                   .use = BufferUsageFlags(BufferUsageFlagBits::TransferSrc)}};
  REQUIRE_PF_REQUIRE_FAIL(
      download(dispatcher, signal, download_staging, unbound_source, storage_view));

  CommandDispatcher moved_dispatcher{std::move(dispatcher)};
  REQUIRE_PF_REQUIRE_FAIL(
      upload(dispatcher, signal, upload_staging, buffer, payload_view));

  TimelineSemaphore moved_signal{std::move(signal)};
  REQUIRE_PF_REQUIRE_FAIL(
      upload(moved_dispatcher, signal, upload_staging, buffer, payload_view));
  REQUIRE_PF_REQUIRE_FAIL(
      download(moved_dispatcher, signal, upload_staging, buffer, storage_view));

  Buffer moved_staging{std::move(upload_staging)};
  REQUIRE_PF_REQUIRE_FAIL(
      upload(moved_dispatcher, moved_signal, upload_staging, buffer, payload_view));

  Buffer moved_buffer{std::move(buffer)};
  REQUIRE_PF_REQUIRE_FAIL(
      upload(moved_dispatcher, moved_signal, download_staging, buffer, payload_view));
}

PF_TEST_CASE("buffers reject binding more than once", "[gpu]") {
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

  const Buffer::Desc desc{.size_bytes = 256,
                          .use = BufferUsageFlags(BufferUsageFlagBits::StorageBuffer)};
  Buffer buffer{result->device, desc};
  const auto requirements = buffer.memory_requirements();
  const Reservation::Desc memory_desc{
      .size_bytes = requirements.size_bytes,
      .memory = MemoryPropertyFlags(MemoryPropertyFlagBits::DeviceLocal),
      .class_index_bits = requirements.class_index_bits};

  Reservation first{result->device, memory_desc};
  buffer.bind(first);
  REQUIRE(buffer.is_bound());

  Reservation second{result->device, memory_desc};
  REQUIRE_PF_REQUIRE_FAIL(buffer.bind(second));
  CHECK(buffer.is_bound());
}

#endif

PF_TEST_CASE("buffer move carries a live mapping", "[gpu]") {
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

  const Buffer::Desc desc{.size_bytes = 256,
                          .use = BufferUsageFlags(BufferUsageFlagBits::StorageBuffer)};
  Buffer buffer{result->device, desc};
  const auto requirements = buffer.memory_requirements();
  const Reservation::Desc memory_desc{
      .size_bytes = requirements.size_bytes,
      .memory = MemoryPropertyFlags(MemoryPropertyFlagBits::HostVisible) |
                MemoryPropertyFlags(MemoryPropertyFlagBits::HostCoherent),
      .class_index_bits = requirements.class_index_bits};
  Reservation memory{result->device, memory_desc};
  buffer.bind(memory);
  const pf::Buffer bytes = buffer.map();
  for (std::size_t i = 0; i < bytes.size; ++i) {
    bytes.data[i] = static_cast<std::byte>(255 - i);
  }

  Buffer moved{std::move(buffer)};
  CHECK(moved.is_bound());
  CHECK(buffer.is_null());
  CHECK_FALSE(buffer.is_bound());
  moved.unmap();

  const pf::Buffer reread = moved.map();
  for (std::size_t i = 0; i < reread.size; ++i) {
    CHECK(reread.data[i] == static_cast<std::byte>(255 - i));
  }
  // Leaves the view live: the Reservation unmaps and frees the memory on destruction.
}

PF_TEST_CASE("buffer flush on non-coherent memory", "[gpu]") {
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

  const DeviceMemoryProperties properties{result->physical};
  bool has_non_coherent = false;
  for (std::uint32_t i = 0; i < properties.class_count(); ++i) {
    const auto flags = properties.memory_class(i).flags();
    const auto visible =
        (flags & MemoryPropertyFlags(MemoryPropertyFlagBits::HostVisible)).val() != 0;
    const auto coherent =
        (flags & MemoryPropertyFlags(MemoryPropertyFlagBits::HostCoherent)).val() != 0;
    if (visible && !coherent) {
      has_non_coherent = true;
      break;
    }
  }
  if (!has_non_coherent) {
    SKIP("no host-visible non-coherent memory class");
  }

  const auto atom = result->physical.properties().limits().non_coherent_atom_size();
  const Buffer::Desc buffer_desc{.size_bytes = 2 * atom,
                                 .use =
                                     BufferUsageFlags(BufferUsageFlagBits::TransferSrc) |
                                     BufferUsageFlags(BufferUsageFlagBits::TransferDst)};
  Buffer buffer{result->device, buffer_desc};

  const auto requirements = buffer.memory_requirements();
  const Reservation::Desc memory_desc{
      .size_bytes = atom_align_up(requirements.size_bytes, atom),
      .memory = MemoryPropertyFlags(MemoryPropertyFlagBits::HostVisible),
      .class_index_bits = requirements.class_index_bits};
  Reservation memory{result->device, memory_desc};
  CHECK_FALSE(buffer.is_bound());
  buffer.bind(memory);
  CHECK(buffer.is_bound());

  const pf::Buffer bytes = buffer.map();
  REQUIRE(bytes.size == buffer.size_bytes());
  for (std::size_t i = 0; i < bytes.size; ++i) {
    bytes.data[i] = static_cast<std::byte>(i);
  }
  buffer.flush();
  buffer.invalidate();
  for (std::size_t i = 0; i < bytes.size; ++i) {
    CHECK(bytes.data[i] == static_cast<std::byte>(i));
  }
  buffer.unmap();
}

PF_TEST_CASE("staging upload and download round trip", "[gpu]") {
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

  const pf::gpu::DeviceQueue queue{result->device, result->family};
  CommandDispatcher dispatcher{result->device, queue};
  CHECK(dispatcher.queue() == &queue);
  TimelineSemaphore signal{result->device};

  constexpr std::size_t payload_size = 100;
  const auto atom = result->physical.properties().limits().non_coherent_atom_size();
  const Buffer::Desc device_buffer_desc{
      .size_bytes = atom_align_up(payload_size, atom),
      .use = BufferUsageFlags(BufferUsageFlagBits::StorageBuffer) |
             BufferUsageFlags(BufferUsageFlagBits::TransferSrc) |
             BufferUsageFlags(BufferUsageFlagBits::TransferDst)};
  Buffer device_buffer{result->device, device_buffer_desc};

  const auto requirements = device_buffer.memory_requirements();
  const DeviceMemoryProperties properties{result->physical};
  if (!pf::gpu::find_class(properties,
                           MemoryPropertyFlags(MemoryPropertyFlagBits::DeviceLocal),
                           requirements.class_index_bits)
           .has_value()) {
    SKIP("no device-local memory class for the buffer");
  }
  const Reservation::Desc device_memory_desc{
      .size_bytes = atom_align_up(requirements.size_bytes, atom),
      .memory = MemoryPropertyFlags(MemoryPropertyFlagBits::DeviceLocal),
      .class_index_bits = requirements.class_index_bits};
  Reservation device_memory{result->device, device_memory_desc};
  device_buffer.bind(device_memory);

  std::array<std::byte, payload_size> pattern{};
  for (std::size_t i = 0; i < pattern.size(); ++i) {
    pattern[i] = static_cast<std::byte>(i * 7u + 3u);
  }
  auto [upload_staging, upload_memory] =
      make_bound_staging(result->device,
                         BufferUsageFlagBits::TransferSrc,
                         atom_align_up(pattern.size(), atom));
  const pf::BufferView pattern_view = pf::BufferView::from(pattern);
  (void) upload_staging.map();
  const std::uint64_t upload_value =
      upload(dispatcher, signal, upload_staging, device_buffer, pattern_view);
  CHECK(upload_value == 1);
  upload_staging.unmap();

  std::array<std::byte, payload_size> read_back{};
  pf::Buffer read_back_view = pf::Buffer::from(read_back);
  auto [download_staging, download_memory] =
      make_bound_staging(result->device,
                         BufferUsageFlagBits::TransferDst,
                         atom_align_up(read_back.size(), atom));
  const auto preferred_upload = find_upload_staging_class(
      properties, upload_staging.memory_requirements().class_index_bits);
  REQUIRE(preferred_upload.has_value());
  CHECK(upload_memory.memory_class().index() == preferred_upload->index());
  const auto preferred_download = find_download_staging_class(
      properties, download_staging.memory_requirements().class_index_bits);
  REQUIRE(preferred_download.has_value());
  CHECK(download_memory.memory_class().index() == preferred_download->index());

  (void) download_staging.map();
  const std::uint64_t download_value =
      download(dispatcher, signal, download_staging, device_buffer, read_back_view);
  CHECK(download_value == 2);
  download_staging.unmap();
  CHECK(read_back == pattern);
}

PF_TEST_CASE("buffer invalidate exposes device writes on non-coherent memory", "[gpu]") {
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

  const auto atom = result->physical.properties().limits().non_coherent_atom_size();
  const std::uint64_t size = 2 * atom;
  Buffer source{result->device,
                Buffer::Desc{.size_bytes = size,
                             .use = BufferUsageFlags(BufferUsageFlagBits::TransferSrc)}};
  Buffer destination{
      result->device,
      Buffer::Desc{.size_bytes = size,
                   .use = BufferUsageFlags(BufferUsageFlagBits::TransferDst)}};
  const auto source_requirements = source.memory_requirements();
  const auto destination_requirements = destination.memory_requirements();
  const auto shared_bits =
      source_requirements.class_index_bits & destination_requirements.class_index_bits;
  const DeviceMemoryProperties properties{result->physical};
  const auto staging_class = find_non_coherent_class(properties, shared_bits);
  if (!staging_class.has_value()) {
    SKIP("no host-visible non-coherent memory class");
  }

  const std::uint64_t reservation_size = atom_align_up(
      std::max(source_requirements.size_bytes, destination_requirements.size_bytes),
      atom);
  Reservation source_memory{result->device, *staging_class, reservation_size};
  Reservation destination_memory{result->device, *staging_class, reservation_size};
  source.bind(source_memory);
  destination.bind(destination_memory);

  const pf::Buffer source_bytes = source.map();
  const pf::Buffer destination_bytes = destination.map();
  for (std::size_t i = 0; i < size; ++i) {
    source_bytes.data[i] = static_cast<std::byte>(0xA5);
    destination_bytes.data[i] = static_cast<std::byte>(0x00);
  }
  source.flush();
  destination.flush();

  const pf::gpu::DeviceQueue queue{result->device, result->family};
  CommandDispatcher dispatcher{result->device, queue};
  TimelineSemaphore signal{result->device};
  const auto value = pf::gpu::copy_buffer(dispatcher, signal, source, destination, size);
  signal.wait(value);

  destination.invalidate();
  for (std::size_t i = 0; i < size; ++i) {
    CHECK(destination_bytes.data[i] == static_cast<std::byte>(0xA5));
  }
}
