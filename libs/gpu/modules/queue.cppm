module;

#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>
#include <span>

#include <PixelForge/core/macros.hpp>
#include <volk.h>

export module PixelForge.gpu:queue;

import PixelForge.core;
import :instance;
import :device;
import :types;

export namespace pf::gpu {

/**
 *@brief Number of queue families on a physical device
 *
 * First half of the Vulkan two-call enumeration: query the count used to size
 * the storage passed to queue_families().
 *
 *@param physical physical device to query
 *@pre @p physical is not null
 */
[[nodiscard]] std::uint32_t
count_queue_families(PhysicalDevice physical) PF_NOEXCEPT;

/**
 *@brief Two-call enumeration into caller-provided storage: fill the queue family list
 *
 *@param physical physical device to query
 *@param out storage for queue family properties, sized from
 * count_queue_families()
 *@return number of queue families actually written to @p out, capped at
 * QueueFamilyProperties::max_count
 *@pre @p physical is not null and @p out is non-empty
 */
[[nodiscard]] std::uint32_t
queue_families(PhysicalDevice physical, std::span<QueueFamilyProperties> out) PF_NOEXCEPT;

/**
 *@brief First compute-capable queue family index, if any
 *
 * Returns the first index whose family has QueueFlag::Compute set; a family
 * that also supports graphics is eligible. Returns std::nullopt when no family
 * supports compute.
 *
 *@param families queue family properties to search
 */
[[nodiscard]] constexpr std::optional<std::uint32_t>
compute_queue_family(std::span<const QueueFamilyProperties> families) PF_NOEXCEPT;

/**
 *@brief First queue of a family on a logical device
 *
 *@param device logical device the family was enabled on
 *@param family queue family index enabled at device creation
 *@pre @p device is not null and @p family was enabled on it
 */
[[nodiscard]] Queue
device_queue(const LogicalDevice& device, std::uint32_t family) PF_NOEXCEPT;

} // namespace pf::gpu

namespace pf::gpu {

[[nodiscard]] std::uint32_t
count_queue_families(PhysicalDevice physical) PF_NOEXCEPT {
  PF_REQUIRE(!physical.is_null(), "physical device handle is null");
  std::uint32_t count = 0;
  vkGetPhysicalDeviceQueueFamilyProperties(physical.native_handle(), &count, nullptr);
  return count;
}

[[nodiscard]] std::uint32_t
queue_families(PhysicalDevice physical,
               std::span<QueueFamilyProperties> out) PF_NOEXCEPT {
  PF_REQUIRE(!physical.is_null(), "physical device handle is null");
  PF_REQUIRE(!out.empty(), "queue family storage span is empty");

  const auto capacity =
      static_cast<std::uint32_t>(std::min(out.size(), QueueFamilyProperties::max_count));
  std::array<VkQueueFamilyProperties, QueueFamilyProperties::max_count> native{};
  std::uint32_t query_count = capacity;
  vkGetPhysicalDeviceQueueFamilyProperties(
      physical.native_handle(), &query_count, native.data());

  const auto written = std::min(query_count, capacity);
  for (std::uint32_t i = 0; i < written; ++i) {
    out[i] = detail::from_native(native[i]);
  }
  return query_count;
}

[[nodiscard]] constexpr std::optional<std::uint32_t>
compute_queue_family(std::span<const QueueFamilyProperties> families) PF_NOEXCEPT {
  for (std::uint32_t i = 0; i < families.size(); ++i) {
    const auto flags =
        families[i].queue_flags() & pf::Flag<QueueFlag>(QueueFlag::Compute);
    if (flags.val() != 0) {
      return i;
    }
  }
  return std::nullopt;
}

[[nodiscard]] Queue
device_queue(const LogicalDevice& device, std::uint32_t family) PF_NOEXCEPT {
  PF_REQUIRE(!device.is_null(), "logical device handle is null");
  VkQueue queue = VK_NULL_HANDLE;
  vkGetDeviceQueue(device.native_handle(), family, 0, &queue);
  PF_REQUIRE(queue != VK_NULL_HANDLE, "queue handle is null");
  return detail::QueueAccess::make(queue);
}

} // namespace pf::gpu
