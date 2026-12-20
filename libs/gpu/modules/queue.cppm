module;

#include <cstdint>
#include <optional>
#include <span>

#include <PixelForge/core/macros.hpp>
#include <volk.h>

export module PixelForge.gpu:queue;

import PixelForge.core;
import :instance;

export namespace pf::gpu {

/**
 *@brief Number of queue families on a physical device
 *
 * First half of the Vulkan two-call enumeration: query the count used to size
 * the storage passed to queue_families().
 *
 *@param physical raw physical device handle
 *@pre @p physical is not VK_NULL_HANDLE
 */
[[nodiscard]] std::uint32_t
count_queue_families(PhysicalDevice physical) PF_NOEXCEPT;

/**
 *@brief Vulkan two-call enumeration into caller-provided storage: fill the
 * queue family list
 *
 *@param physical raw physical device handle
 *@param out storage for queue family properties, sized from
 * count_queue_families()
 *@return number of queue families actually written to @p out
 *@pre @p physical is not VK_NULL_HANDLE and @p out is non-empty
 */
[[nodiscard]] std::uint32_t
queue_families(PhysicalDevice physical,
               std::span<VkQueueFamilyProperties> out) PF_NOEXCEPT;

/**
 *@brief First compute-capable queue family index, if any
 *
 * Returns the first index whose family has VK_QUEUE_COMPUTE_BIT set; a family
 * that also supports graphics is eligible. Returns std::nullopt when no family
 * supports compute.
 *
 *@param families queue family properties to search
 */
[[nodiscard]] constexpr std::optional<std::uint32_t>
compute_queue_family(std::span<const VkQueueFamilyProperties> families) PF_NOEXCEPT;

/**
 *@brief First queue of a family on a logical device
 *
 *@param device raw logical device handle
 *@param family queue family index enabled at device creation
 *@pre @p device is not VK_NULL_HANDLE and @p family was enabled on it
 */
[[nodiscard]] VkQueue
device_queue(VkDevice device, std::uint32_t family) PF_NOEXCEPT;

} // namespace pf::gpu

namespace pf::gpu {

[[nodiscard]] std::uint32_t
count_queue_families(PhysicalDevice physical) PF_NOEXCEPT {
  PF_REQUIRE(physical.handle() != VK_NULL_HANDLE, "physical device handle is null");
  std::uint32_t count = 0;
  vkGetPhysicalDeviceQueueFamilyProperties(physical.handle(), &count, nullptr);
  return count;
}

[[nodiscard]] std::uint32_t
queue_families(PhysicalDevice physical,
               std::span<VkQueueFamilyProperties> out) PF_NOEXCEPT {
  PF_REQUIRE(physical.handle() != VK_NULL_HANDLE, "physical device handle is null");
  PF_REQUIRE(!out.empty(), "queue family storage span is empty");
  std::uint32_t count = static_cast<std::uint32_t>(out.size());
  vkGetPhysicalDeviceQueueFamilyProperties(physical.handle(), &count, out.data());
  return count;
}

[[nodiscard]] constexpr std::optional<std::uint32_t>
compute_queue_family(std::span<const VkQueueFamilyProperties> families) PF_NOEXCEPT {
  for (std::uint32_t i = 0; i < families.size(); ++i) {
    if ((families[i].queueFlags & VK_QUEUE_COMPUTE_BIT) != 0) {
      return i;
    }
  }
  return std::nullopt;
}

[[nodiscard]] VkQueue
device_queue(VkDevice device, std::uint32_t family) PF_NOEXCEPT {
  PF_REQUIRE(device != VK_NULL_HANDLE, "logical device handle is null");
  VkQueue queue = VK_NULL_HANDLE;
  vkGetDeviceQueue(device, family, 0, &queue);
  PF_REQUIRE(queue != VK_NULL_HANDLE, "queue handle is null");
  return queue;
}

} // namespace pf::gpu
