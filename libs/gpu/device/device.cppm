module;

#include <cstdint>
#include <span>

#include <PixelForge/core/macros.hpp>
#include <volk.h>

export module PixelForge.gpu:device;

import PixelForge.core;
import :loader;

export namespace pf::gpu {

/**
 *@brief Owning handle to a Vulkan instance
 *
 * Creates an instance with no layers or extensions enabled. The owner is
 * singular and the handle may be moved; destruction releases the instance.
 * Creation and destruction update process-global volk entry points, so
 * they must not overlap other GPU activity and require the Vulkan loader to
 * already be initialized (hold a LoaderGuard).
 */
class Instance {
public:
  /**
   *@brief Create a Vulkan instance for the named application
   *
   *@pre the Vulkan loader is initialized (see LoaderGuard)
   *@param app_name application name reported to the driver
   *@param api_version Vulkan API version to request
   */
  explicit Instance(const char* app_name,
                    std::uint32_t api_version = VK_API_VERSION_1_3) {
    PF_REQUIRE(is_initialized(),
               "Vulkan loader not initialized: hold a LoaderGuard while using the GPU "
               "layer");

    VkApplicationInfo app_info{};
    app_info.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    app_info.pApplicationName = app_name;
    app_info.pEngineName = "PixelForge";
    app_info.apiVersion = api_version;

    VkInstanceCreateInfo create_info{};
    create_info.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    create_info.pApplicationInfo = &app_info;

    throw_on_failure(vkCreateInstance(&create_info, nullptr, &m_instance));
    volkLoadInstance(m_instance);
  }

  /**
   *@brief Release the Vulkan instance on destruction
   */
  ~Instance() {
    if (m_instance != VK_NULL_HANDLE) {
      vkDestroyInstance(m_instance, nullptr);
    }
  }

  /**
   *@brief Non-copyable: a Vulkan instance has a single owner
   */
  Instance(const Instance&) PF_NOEXCEPT = delete;

  /**
   *@brief Non-copyable: a Vulkan instance has a single owner
   */
  Instance&
  operator=(const Instance&) PF_NOEXCEPT = delete;

  /**
   *@brief Move-construct from another instance, leaving it empty
   */
  Instance(Instance&& other) PF_NOEXCEPT : m_instance(other.m_instance) {
    other.m_instance = VK_NULL_HANDLE;
  }

  /**
   *@brief Move-assign from another instance, releasing any instance already held
   */
  Instance&
  operator=(Instance&& other) PF_NOEXCEPT {
    if (this != &other) {
      if (m_instance != VK_NULL_HANDLE) {
        vkDestroyInstance(m_instance, nullptr);
      }
      m_instance = other.m_instance;
      other.m_instance = VK_NULL_HANDLE;
    }
    return *this;
  }

  /**
   *@brief Number of physical devices available to this instance
   */
  [[nodiscard]] std::uint32_t
  count_physical_devices() const {
    std::uint32_t count = 0;
    throw_on_failure(vkEnumeratePhysicalDevices(m_instance, &count, nullptr));
    return count;
  }

  /**
   *@brief Vulkan two-call enumeration into caller-provided storage: fill the physical
   * device list
   */
  [[nodiscard]] std::uint32_t
  physical_devices(std::span<VkPhysicalDevice> out) const {
    PF_REQUIRE(!out.empty());
    std::uint32_t count = static_cast<std::uint32_t>(out.size());
    throw_on_failure(vkEnumeratePhysicalDevices(m_instance, &count, out.data()));
    return count;
  }

  /**
   *@brief Raw Vulkan instance handle
   */
  [[nodiscard]] VkInstance
  handle() const PF_NOEXCEPT {
    return m_instance;
  }

private:
  VkInstance m_instance{VK_NULL_HANDLE};
};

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
  explicit LogicalDevice(VkPhysicalDevice physical, std::uint32_t queue_family) {
    PF_REQUIRE(physical != VK_NULL_HANDLE, "physical device handle is null");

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

    throw_on_failure(vkCreateDevice(physical, &create_info, nullptr, &m_device));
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
  handle() const PF_NOEXCEPT {
    return m_device;
  }

private:
  VkDevice m_device{VK_NULL_HANDLE};
};

}
