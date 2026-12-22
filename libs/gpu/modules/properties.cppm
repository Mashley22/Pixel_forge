module;

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

#include <PixelForge/core/macros.hpp>
#include <volk.h>

export module PixelForge.gpu:properties;

import PixelForge.core;
import :instance;

export namespace pf::gpu {

/**
 *@brief Kind of physical device, mirroring VkPhysicalDeviceType
 */
// NOLINTNEXTLINE(performance-enum-size) — mirrors the 32-bit VkPhysicalDeviceType
enum class PhysicalDeviceType : std::uint32_t {
  Other = VK_PHYSICAL_DEVICE_TYPE_OTHER,
  IntegratedGpu = VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU,
  DiscreteGpu = VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU,
  VirtualGpu = VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU,
  Cpu = VK_PHYSICAL_DEVICE_TYPE_CPU,
};

/**
 *@brief Convert a native Vulkan physical device type into PhysicalDeviceType
 */
[[nodiscard]] constexpr PhysicalDeviceType
from_native(VkPhysicalDeviceType type) PF_NOEXCEPT {
  return static_cast<PhysicalDeviceType>(type);
}

/**
 *@brief Convert a PhysicalDeviceType into its native Vulkan value
 */
[[nodiscard]] constexpr VkPhysicalDeviceType
to_native(PhysicalDeviceType type) PF_NOEXCEPT {
  return static_cast<VkPhysicalDeviceType>(type);
}

/**
 *@brief Compute-relevant limits of a physical device, mirroring the used
 * fields of VkPhysicalDeviceLimits
 */
class DeviceLimits {
public:
  static constexpr std::size_t dimensions = 3;

  constexpr DeviceLimits() PF_NOEXCEPT = default;

  constexpr DeviceLimits(
      std::uint32_t max_storage_buffer_range,
      std::uint32_t max_compute_shared_memory_size,
      std::array<std::uint32_t, dimensions> max_compute_work_group_count,
      std::array<std::uint32_t, dimensions> max_compute_work_group_size,
      std::uint32_t max_compute_work_group_invocations,
      std::uint64_t non_coherent_atom_size) PF_NOEXCEPT
    : m_max_storage_buffer_range(max_storage_buffer_range),
      m_max_compute_shared_memory_size(max_compute_shared_memory_size),
      m_max_compute_work_group_count(max_compute_work_group_count),
      m_max_compute_work_group_size(max_compute_work_group_size),
      m_max_compute_work_group_invocations(max_compute_work_group_invocations),
      m_non_coherent_atom_size(non_coherent_atom_size) {}

  [[nodiscard]] constexpr std::uint32_t
  max_storage_buffer_range() const PF_NOEXCEPT {
    return m_max_storage_buffer_range;
  }

  [[nodiscard]] constexpr std::uint32_t
  max_compute_shared_memory_size() const PF_NOEXCEPT {
    return m_max_compute_shared_memory_size;
  }

  [[nodiscard]] constexpr std::array<std::uint32_t, dimensions>
  max_compute_work_group_count() const PF_NOEXCEPT {
    return m_max_compute_work_group_count;
  }

  [[nodiscard]] constexpr std::array<std::uint32_t, dimensions>
  max_compute_work_group_size() const PF_NOEXCEPT {
    return m_max_compute_work_group_size;
  }

  [[nodiscard]] constexpr std::uint32_t
  max_compute_work_group_invocations() const PF_NOEXCEPT {
    return m_max_compute_work_group_invocations;
  }

  [[nodiscard]] constexpr std::uint64_t
  non_coherent_atom_size() const PF_NOEXCEPT {
    return m_non_coherent_atom_size;
  }

private:
  std::uint32_t m_max_storage_buffer_range{0};
  std::uint32_t m_max_compute_shared_memory_size{0};
  std::array<std::uint32_t, dimensions> m_max_compute_work_group_count{};
  std::array<std::uint32_t, dimensions> m_max_compute_work_group_size{};
  std::uint32_t m_max_compute_work_group_invocations{0};
  std::uint64_t m_non_coherent_atom_size{1};
};

/**
 *@brief Convert VkPhysicalDeviceLimits into DeviceLimits
 */
[[nodiscard]] DeviceLimits
from_native(const VkPhysicalDeviceLimits& limits) PF_NOEXCEPT;

/**
 *@brief Identity, versions, and limits of a physical device, mirroring the
 * used fields of VkPhysicalDeviceProperties into caller-owned storage
 */
class DeviceProperties {
public:
  static constexpr std::size_t max_name_size = VK_MAX_PHYSICAL_DEVICE_NAME_SIZE;

  constexpr DeviceProperties() PF_NOEXCEPT = default;

  constexpr DeviceProperties(std::uint32_t api_version,
                             std::uint32_t driver_version,
                             std::uint32_t vendor_id,
                             std::uint32_t device_id,
                             PhysicalDeviceType device_type,
                             std::string_view name,
                             DeviceLimits limits) PF_NOEXCEPT;

  /**
   *@brief Query the properties of a physical device
   *
   *@pre @p physical is not null
   *@param physical physical device to query
   */
  explicit DeviceProperties(PhysicalDevice physical) PF_NOEXCEPT;

  [[nodiscard]] constexpr std::uint32_t
  api_version() const PF_NOEXCEPT {
    return m_api_version;
  }

  [[nodiscard]] constexpr std::uint32_t
  driver_version() const PF_NOEXCEPT {
    return m_driver_version;
  }

  [[nodiscard]] constexpr std::uint32_t
  vendor_id() const PF_NOEXCEPT {
    return m_vendor_id;
  }

  [[nodiscard]] constexpr std::uint32_t
  device_id() const PF_NOEXCEPT {
    return m_device_id;
  }

  [[nodiscard]] constexpr PhysicalDeviceType
  device_type() const PF_NOEXCEPT {
    return m_device_type;
  }

  [[nodiscard]] constexpr std::string_view
  device_name() const PF_NOEXCEPT PF_LIFETIMEBOUND {
    return {m_name.data(), m_name_size};
  }

  [[nodiscard]] constexpr DeviceLimits
  limits() const PF_NOEXCEPT {
    return m_limits;
  }

private:
  std::uint32_t m_api_version{0};
  std::uint32_t m_driver_version{0};
  std::uint32_t m_vendor_id{0};
  std::uint32_t m_device_id{0};
  PhysicalDeviceType m_device_type{PhysicalDeviceType::Other};
  std::array<char, max_name_size> m_name{};
  std::uint32_t m_name_size{0};
  DeviceLimits m_limits{};
};

/**
 *@brief Convert VkPhysicalDeviceProperties into DeviceProperties
 */
[[nodiscard]] DeviceProperties
from_native(const VkPhysicalDeviceProperties& properties) PF_NOEXCEPT;

/**
 *@brief Feature support relevant to the GPU layer, mirroring selected core
 * and Vulkan 1.2 features
 */
class DeviceFeatures {
public:
  constexpr DeviceFeatures() PF_NOEXCEPT = default;

  constexpr DeviceFeatures(bool shader_int64,
                           bool shader_float64,
                           bool timeline_semaphore,
                           bool buffer_device_address) PF_NOEXCEPT
    : m_shader_int64(shader_int64),
      m_shader_float64(shader_float64),
      m_timeline_semaphore(timeline_semaphore),
      m_buffer_device_address(buffer_device_address) {}

  /**
   *@brief Query the supported features of a physical device
   *
   * Chains VkPhysicalDeviceVulkan12Features, so the instance must be
   * created with API version 1.2 or newer.
   *
   *@pre @p physical is not null and comes from an instance with API version
   * at least Vulkan 1.2
   *@param physical physical device to query
   */
  explicit DeviceFeatures(PhysicalDevice physical) PF_NOEXCEPT;

  [[nodiscard]] constexpr bool
  shader_int64() const PF_NOEXCEPT {
    return m_shader_int64;
  }

  [[nodiscard]] constexpr bool
  shader_float64() const PF_NOEXCEPT {
    return m_shader_float64;
  }

  [[nodiscard]] constexpr bool
  timeline_semaphore() const PF_NOEXCEPT {
    return m_timeline_semaphore;
  }

  [[nodiscard]] constexpr bool
  buffer_device_address() const PF_NOEXCEPT {
    return m_buffer_device_address;
  }

private:
  bool m_shader_int64{false};
  bool m_shader_float64{false};
  bool m_timeline_semaphore{false};
  bool m_buffer_device_address{false};
};

/**
 *@brief A device extension exposed by a physical device, mirroring
 * VkExtensionProperties
 */
class DeviceExtension {
public:
  static constexpr std::size_t max_count = 256;
  static constexpr std::size_t max_name_size = VK_MAX_EXTENSION_NAME_SIZE;

  constexpr DeviceExtension() PF_NOEXCEPT = default;

  constexpr DeviceExtension(std::string_view name,
                            std::uint32_t spec_version) PF_NOEXCEPT;

  [[nodiscard]] constexpr std::string_view
  name() const PF_NOEXCEPT PF_LIFETIMEBOUND {
    return {m_name.data(), m_name_size};
  }

  [[nodiscard]] constexpr std::uint32_t
  spec_version() const PF_NOEXCEPT {
    return m_spec_version;
  }

private:
  std::array<char, max_name_size> m_name{};
  std::uint32_t m_name_size{0};
  std::uint32_t m_spec_version{0};
};

/**
 *@brief Convert VkExtensionProperties into DeviceExtension
 */
[[nodiscard]] DeviceExtension
from_native(const VkExtensionProperties& properties) PF_NOEXCEPT;

/**
 *@brief Number of extensions exposed by a physical device
 *
 *@param physical physical device to query
 *@pre @p physical is not null
 */
[[nodiscard]] std::uint32_t
count_device_extensions(PhysicalDevice physical);

/**
 *@brief Two-call enumeration into caller-provided storage: fill the device
 * extension list
 *
 *@param physical physical device to query
 *@param out storage for extension properties, sized from
 * count_device_extensions()
 *@return number of extensions actually written to @p out, capped at
 * DeviceExtension::max_count
 *@pre @p physical is not null and @p out is non-empty
 */
[[nodiscard]] std::uint32_t
device_extensions(PhysicalDevice physical, std::span<DeviceExtension> out);

} // namespace pf::gpu

namespace pf::gpu {

namespace {

[[nodiscard]] constexpr std::size_t
c_string_length(const char* data, std::size_t max_length) PF_NOEXCEPT {
  std::size_t length = 0;
  while (length < max_length && data[length] != '\0') {
    ++length;
  }
  return length;
}

} // namespace

[[nodiscard]] DeviceLimits
from_native(const VkPhysicalDeviceLimits& limits) PF_NOEXCEPT {
  return DeviceLimits{limits.maxStorageBufferRange,
                      limits.maxComputeSharedMemorySize,
                      {limits.maxComputeWorkGroupCount[0],
                       limits.maxComputeWorkGroupCount[1],
                       limits.maxComputeWorkGroupCount[2]},
                      {limits.maxComputeWorkGroupSize[0],
                       limits.maxComputeWorkGroupSize[1],
                       limits.maxComputeWorkGroupSize[2]},
                      limits.maxComputeWorkGroupInvocations,
                      limits.nonCoherentAtomSize};
}

constexpr DeviceProperties::DeviceProperties(std::uint32_t api_version,
                                             std::uint32_t driver_version,
                                             std::uint32_t vendor_id,
                                             std::uint32_t device_id,
                                             PhysicalDeviceType device_type,
                                             std::string_view name,
                                             DeviceLimits limits) PF_NOEXCEPT
  : m_api_version(api_version),
    m_driver_version(driver_version),
    m_vendor_id(vendor_id),
    m_device_id(device_id),
    m_device_type(device_type),
    m_limits(limits) {
  PF_REQUIRE(name.size() < max_name_size, "device name is too long");
  const auto copy_count = std::min(name.size(), max_name_size - 1);
  for (std::size_t i = 0; i < copy_count; ++i) {
    m_name[i] = name[i];
  }
  m_name_size = static_cast<std::uint32_t>(copy_count);
}

DeviceProperties::DeviceProperties(PhysicalDevice physical) PF_NOEXCEPT {
  PF_REQUIRE(!physical.is_null(), "physical device handle is null");
  VkPhysicalDeviceProperties native{};
  vkGetPhysicalDeviceProperties(physical.native_handle(), &native);
  *this = from_native(native);
}

[[nodiscard]] DeviceProperties
from_native(const VkPhysicalDeviceProperties& properties) PF_NOEXCEPT {
  return DeviceProperties{
      properties.apiVersion,
      properties.driverVersion,
      properties.vendorID,
      properties.deviceID,
      from_native(properties.deviceType),
      std::string_view{
          properties.deviceName,
          c_string_length(properties.deviceName, VK_MAX_PHYSICAL_DEVICE_NAME_SIZE)},
      from_native(properties.limits)};
}

DeviceFeatures::DeviceFeatures(PhysicalDevice physical) PF_NOEXCEPT {
  PF_REQUIRE(!physical.is_null(), "physical device handle is null");

  VkPhysicalDeviceVulkan12Features supported_1_2{};
  supported_1_2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES;
  VkPhysicalDeviceFeatures2 supported{};
  supported.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
  supported.pNext = &supported_1_2;
  vkGetPhysicalDeviceFeatures2(physical.native_handle(), &supported);

  *this = DeviceFeatures{supported.features.shaderInt64 != VK_FALSE,
                         supported.features.shaderFloat64 != VK_FALSE,
                         supported_1_2.timelineSemaphore != VK_FALSE,
                         supported_1_2.bufferDeviceAddress != VK_FALSE};
}

constexpr DeviceExtension::DeviceExtension(std::string_view name,
                                           std::uint32_t spec_version) PF_NOEXCEPT
  : m_spec_version(spec_version) {
  PF_REQUIRE(name.size() < max_name_size, "extension name is too long");
  const auto copy_count = std::min(name.size(), max_name_size - 1);
  for (std::size_t i = 0; i < copy_count; ++i) {
    m_name[i] = name[i];
  }
  m_name_size = static_cast<std::uint32_t>(copy_count);
}

[[nodiscard]] DeviceExtension
from_native(const VkExtensionProperties& properties) PF_NOEXCEPT {
  return DeviceExtension{std::string_view{properties.extensionName,
                                          c_string_length(properties.extensionName,
                                                          VK_MAX_EXTENSION_NAME_SIZE)},
                         properties.specVersion};
}

[[nodiscard]] std::uint32_t
count_device_extensions(PhysicalDevice physical) {
  PF_REQUIRE(!physical.is_null(), "physical device handle is null");
  std::uint32_t count = 0;
  throw_on_failure(vkEnumerateDeviceExtensionProperties(
      physical.native_handle(), nullptr, &count, nullptr));
  return count;
}

[[nodiscard]] std::uint32_t
device_extensions(PhysicalDevice physical, std::span<DeviceExtension> out) {
  PF_REQUIRE(!physical.is_null(), "physical device handle is null");
  PF_REQUIRE(!out.empty(), "device extension storage span is empty");

  const auto capacity =
      static_cast<std::uint32_t>(std::min(out.size(), DeviceExtension::max_count));
  std::array<VkExtensionProperties, DeviceExtension::max_count> native{};
  std::uint32_t query_count = capacity;
  const auto result = vkEnumerateDeviceExtensionProperties(
      physical.native_handle(), nullptr, &query_count, native.data());
  if (result != VK_SUCCESS && result != VK_INCOMPLETE) {
    throw VulkanError(result, "failed to enumerate device extensions");
  }

  const auto written = std::min(query_count, capacity);
  for (std::uint32_t i = 0; i < written; ++i) {
    out[i] = from_native(native[i]);
  }
  return written;
}

} // namespace pf::gpu
