module;

#include <cstdint>

#include <PixelForge/core/macros.hpp>
#include <volk.h>

export module PixelForge.gpu:device;

import PixelForge.core;
import :instance;
import :types;

export namespace pf::gpu {

/**
 *@brief Owning handle to a Vulkan logical device
 *
 * Creates a device with no features or extensions enabled and one queue from
 * the given family. The owner is singular and the handle may be moved;
 * destruction releases the device. Creation loads process-global volk device
 * entry points (volkLoadDevice), so only one device may be active at a time
 * and creation and destruction must not overlap other GPU activity.
 */
class LogicalDevice {
public:
  /**
   *@brief Create a logical device with one queue from the given family
   *
   *@pre the Vulkan loader is initialized (see LoaderGuard)
   *@param physical physical device to create the logical device on
   *@param queue_family queue family to enable a single queue from
   */
  explicit LogicalDevice(PhysicalDevice physical, std::uint32_t queue_family) {
    PF_REQUIRE(!physical.is_null(), "physical device handle is null");

    const float queue_priority = 1.0f;
    VkDeviceQueueCreateInfo queue_info{};
    queue_info.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
    queue_info.queueFamilyIndex = queue_family;
    queue_info.queueCount = 1;
    queue_info.pQueuePriorities = &queue_priority;

    VkDeviceCreateInfo create_info{};
    create_info.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
    create_info.queueCreateInfoCount = 1;
    create_info.pQueueCreateInfos = &queue_info;

    throw_on_failure(
        vkCreateDevice(physical.native_handle(), &create_info, nullptr, &m_device));
    volkLoadDevice(m_device);
  }

  /**
   *@brief Release the Vulkan device on destruction
   */
  ~LogicalDevice() {
    if (m_device != VK_NULL_HANDLE) {
      vkDestroyDevice(m_device, nullptr);
    }
  }

  /**
   *@brief Non-copyable: a Vulkan device has a single owner
   */
  LogicalDevice(const LogicalDevice&) PF_NOEXCEPT = delete;

  /**
   *@brief Non-copyable: a Vulkan device has a single owner
   */
  LogicalDevice&
  operator=(const LogicalDevice&) PF_NOEXCEPT = delete;

  /**
   *@brief Move-construct from another device, leaving it empty
   */
  LogicalDevice(LogicalDevice&& other) PF_NOEXCEPT : m_device(other.m_device) {
    other.m_device = VK_NULL_HANDLE;
  }

  /**
   *@brief Move-assign from another device, releasing any device already held
   */
  LogicalDevice&
  operator=(LogicalDevice&& other) PF_NOEXCEPT {
    if (this != &other) {
      if (m_device != VK_NULL_HANDLE) {
        vkDestroyDevice(m_device, nullptr);
      }
      m_device = other.m_device;
      other.m_device = VK_NULL_HANDLE;
    }
    return *this;
  }

  /**
   *@brief Raw Vulkan device handle
   */
  [[nodiscard]] VkDevice
  native_handle() const PF_NOEXCEPT {
    return m_device;
  }

  /**
   *@brief Whether this handle owns no Vulkan device
   */
  [[nodiscard]] bool
  is_null() const PF_NOEXCEPT {
    return m_device == VK_NULL_HANDLE;
  }

  /**
   *@brief First queue of a family on this device
   *
   *@param family queue family index enabled at device creation
   *@pre this device is not null and @p family was enabled on it
   */
  [[nodiscard]] Queue
  device_queue(std::uint32_t family) const PF_NOEXCEPT {
    PF_REQUIRE(!is_null(), "logical device handle is null");
    VkQueue queue = VK_NULL_HANDLE;
    vkGetDeviceQueue(m_device, family, 0, &queue);
    PF_REQUIRE(queue != VK_NULL_HANDLE, "queue handle is null");
    return queue;
  }

private:
  VkDevice m_device{VK_NULL_HANDLE};
};

}
