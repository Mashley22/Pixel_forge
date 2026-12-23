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

export import :instance;

import PixelForge.core;

export namespace pf::gpu {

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
  return DeviceExtension{c_str_view(properties.extensionName, VK_MAX_EXTENSION_NAME_SIZE),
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
