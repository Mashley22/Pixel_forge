module;

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

#include <volk.h>

#include <PixelForge/core/macros.hpp>

export module PixelForge.gpu:instance;

import PixelForge.core;
export import :debug_messenger;

#ifndef PF_GPU_MAX_PHYSICAL_DEVICES
#define PF_GPU_MAX_PHYSICAL_DEVICES 16
#endif

#ifndef PF_GPU_APP_NAME
#define PF_GPU_APP_NAME "PixelForge"
#endif

#ifndef PF_GPU_ENGINE_NAME
#define PF_GPU_ENGINE_NAME "PixelForge"
#endif

#ifndef PF_GPU_API_VERSION
#define PF_GPU_API_VERSION VK_API_VERSION_1_3
#endif

#if defined(PIXELFORGE_GPU_VALIDATION_LAYERS) || \
    defined(PIXELFORGE_GPU_VALIDATION_LAYERS_AUTO)
#define PF_GPU_VALIDATION_LAYERS true
#else
#define PF_GPU_VALIDATION_LAYERS false
#endif

namespace pf::gpu {

inline bool g_loader_initialized = false;

#ifdef PIXELFORGE_GPU_VALIDATION_LAYERS
inline constexpr bool strict_validation_layers = true;
#else
inline constexpr bool strict_validation_layers = false;
#endif
}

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
  explicit DeviceProperties(class PhysicalDevice physical) PF_NOEXCEPT;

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

class PhysicalDevice {
public:
  static constexpr std::size_t max_count = PF_GPU_MAX_PHYSICAL_DEVICES;

  constexpr PhysicalDevice() PF_NOEXCEPT = default;
  explicit(false) constexpr PhysicalDevice(VkPhysicalDevice device) : m_handle(device) {
    if (device != VK_NULL_HANDLE) {
      VkPhysicalDeviceProperties native{};
      vkGetPhysicalDeviceProperties(device, &native);
      m_properties = from_native(native);
    }
  }

  [[nodiscard]] constexpr VkPhysicalDevice
  native_handle() const {
    return m_handle;
  }

  [[nodiscard]] constexpr VkPhysicalDevice
  native_handle() {
    return m_handle;
  }

  [[nodiscard]] constexpr bool
  is_null() const PF_NOEXCEPT {
    return m_handle == VK_NULL_HANDLE;
  }

  [[nodiscard]] constexpr const DeviceProperties&
  properties() const PF_NOEXCEPT PF_LIFETIMEBOUND {
    return m_properties;
  }

private:
  VkPhysicalDevice m_handle{VK_NULL_HANDLE};
  DeviceProperties m_properties{};
};

/**
 *@brief Vulkan API failure carrying the native VkResult
 */
class VulkanError : public Exception {
public:
  VulkanError(VkResult result, const char* what) PF_NOEXCEPT : Exception(what),
                                                               m_result(result) {}

  [[nodiscard]] VkResult
  result() const PF_NOEXCEPT {
    return m_result;
  }

private:
  VkResult m_result;
};

/**
 *@brief Throw VulkanError unless @p result is VK_SUCCESS
 */
constexpr void
throw_on_failure(VkResult result) {
  if (result != VK_SUCCESS) {
    throw VulkanError(result, "Vulkan operation failed");
  }
}

/**
 *@brief Throw VulkanError unless @p result is VK_SUCCESS
 */
constexpr void
throw_on_failure(VkResult result, const char* msg) {
  if (result != VK_SUCCESS) {
    throw VulkanError(result, msg);
  }
}

/**
 *@brief Whether the Vulkan entry points are currently loaded
 *
 * The GPU layer is single-threaded by contract: this and the loader lifetime
 * functions must not be called concurrently.
 */
[[nodiscard]] constexpr bool
is_initialized() PF_NOEXCEPT {
  return g_loader_initialized;
}

/**
 *@brief Load the Vulkan entry points
 *
 * Requires the loader to not already be initialized and throws VulkanError
 * with VK_ERROR_INITIALIZATION_FAILED when no Vulkan loader is present.
 * Prefer LoaderGuard for scope-based lifetime management. Not synchronized:
 * the GPU layer is initialized from a single thread.
 */
void
initialize();

/**
 *@brief Unload the Vulkan entry points
 *
 * Requires the loader to be initialized; pairs with initialize() and is
 * normally driven by LoaderGuard. Not synchronized: the GPU layer is torn
 * down from a single thread.
 */
void
finalize();

/**
 *@brief Whether the Khronos validation layer is available to the loader
 *
 *@pre the Vulkan loader is initialized (see LoaderGuard)
 */
[[nodiscard]] bool
validation_layer_available();

/**
 *@brief Scope guard owning the Vulkan loader lifetime
 *
 * Calls initialize() on construction and finalize() on destruction.
 * Non-copyable and non-movable so a single guard owns the loader state;
 * guards must not be nested.
 */
class LoaderGuard final {
public:
  LoaderGuard() { initialize(); }
  ~LoaderGuard() PF_NOEXCEPT { finalize(); }

  LoaderGuard(const LoaderGuard&) = delete;
  LoaderGuard&
  operator=(const LoaderGuard&) = delete;
  LoaderGuard(LoaderGuard&&) = delete;
  LoaderGuard&
  operator=(LoaderGuard&&) = delete;
};

void
initialize() {
  PF_REQUIRE(!is_initialized(), "Vulkan loader already initialized");
  throw_on_failure(volkInitialize());
  g_loader_initialized = true;
}

void
finalize() {
  PF_REQUIRE(is_initialized(), "Vulkan loader not initialized");
  volkFinalize();
  g_loader_initialized = false;
}

namespace detail {

template <typename T, std::size_t N>
struct EnumerationBuffer {
  std::array<T, N> inline_storage{};
  std::vector<T> overflow;
  std::uint32_t count{};

  [[nodiscard]] T*
  resize(std::uint32_t available) {
    count = available;
    if (count <= N) return inline_storage.data();
    overflow.resize(count);
    return overflow.data();
  }

  [[nodiscard]] T*
  data() PF_NOEXCEPT {
    return count <= N ? inline_storage.data() : overflow.data();
  }
};

}

[[nodiscard]] bool
validation_layer_available() {
  std::uint32_t count = 0;
  throw_on_failure(vkEnumerateInstanceLayerProperties(&count, nullptr));
  if (count == 0) {
    return false;
  }

  constexpr std::size_t inline_layer_capacity = 8;
  detail::EnumerationBuffer<VkLayerProperties, inline_layer_capacity> layers;
  VkLayerProperties* const layer_data = layers.resize(count);
  const auto result = vkEnumerateInstanceLayerProperties(&layers.count, layer_data);
  if (result != VK_SUCCESS && result != VK_INCOMPLETE) {
    throw VulkanError(result, "failed to enumerate instance layers");
  }

  for (std::uint32_t i = 0; i < layers.count; ++i) {
    if (std::string_view{layers.data()[i].layerName} == validation_layer_name) {
      return true;
    }
  }
  return false;
}

/**
 *@brief Whether VK_EXT_debug_utils is available to the loader
 *
 *@pre the Vulkan loader is initialized (see LoaderGuard)
 */
[[nodiscard]] bool
debug_utils_extension_available();

/**
 *@brief Owning handle to a Vulkan instance and its validation messenger
 *
 * Enables VK_EXT_debug_utils and installs a VkDebugUtilsMessengerEXT when
 * validation layers and the extension are active. The owner is singular and
 * the handle may be moved; destruction releases the messenger and the instance.
 * Creation and destruction update process-global volk entry points, so
 * they must not overlap other GPU activity and require the Vulkan loader to
 * already be initialized (hold a LoaderGuard).
 */
class Instance {
public:
  /**
   *@brief Create a Vulkan instance for the named application
   *
   * Enables VK_LAYER_KHRONOS_validation when requested and available, along
   * with VK_EXT_debug_utils and a debug utils messenger when available,
   * routing layer messages through pf::log. With
   * PIXELFORGE_GPU_VALIDATION_LAYERS=ON a missing layer throws VulkanError
   * with VK_ERROR_LAYER_NOT_PRESENT; in the Debug-only automatic mode a
   * missing layer is skipped.
   *
   *@pre the Vulkan loader is initialized (see LoaderGuard)
   *@param app_name application name reported to the driver; defaults to the
   *       PF_GPU_APP_NAME build option
   *@param api_version Vulkan API version to request; defaults to the
   *       PF_GPU_API_VERSION build option
   *@param validation_layers whether to enable the Khronos validation layer;
   *       defaults to the PIXELFORGE_GPU_VALIDATION_LAYERS build option
   */
  explicit Instance(const char* app_name = PF_GPU_APP_NAME,
                    std::uint32_t api_version = PF_GPU_API_VERSION,
                    bool validation_layers = PF_GPU_VALIDATION_LAYERS) {
    PF_REQUIRE(is_initialized(),
               "Vulkan loader not initialized: hold a LoaderGuard while using the GPU "
               "layer");

    VkApplicationInfo app_info{};
    app_info.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    app_info.pApplicationName = app_name;
    app_info.pEngineName = PF_GPU_ENGINE_NAME;
    app_info.apiVersion = api_version;

    static constexpr const char* enabled_extensions[] = {
        VK_EXT_DEBUG_UTILS_EXTENSION_NAME};
    bool messenger_enabled = false;
    VkInstanceCreateInfo create_info{};
    create_info.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    create_info.pApplicationInfo = &app_info;

    if (validation_layers && validation_layer_available()) {
      static constexpr const char* enabled_layers[] = {validation_layer_name.data()};
      create_info.enabledLayerCount = 1;
      create_info.ppEnabledLayerNames = enabled_layers;
      if (debug_utils_extension_available()) {
        create_info.enabledExtensionCount = 1;
        create_info.ppEnabledExtensionNames = enabled_extensions;
        messenger_enabled = true;
      }
    } else if (validation_layers && strict_validation_layers) {
      throw VulkanError(VK_ERROR_LAYER_NOT_PRESENT,
                        "VK_LAYER_KHRONOS_validation is not available");
    }

    throw_on_failure(vkCreateInstance(&create_info, nullptr, &m_instance));
    volkLoadInstance(m_instance);
    if (messenger_enabled) {
      const VkResult result = create_validation_messenger(m_instance, m_messenger);
      if (result != VK_SUCCESS) {
        vkDestroyInstance(m_instance, nullptr);
        m_instance = VK_NULL_HANDLE;
        throw VulkanError(result, "failed to create debug utils messenger");
      }
    }
  }

  /**
   *@brief Release the debug utils messenger and the Vulkan instance
   */
  ~Instance() { destroy_(); }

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
  Instance(Instance&& other) PF_NOEXCEPT : m_instance(other.m_instance),
                                           m_messenger(other.m_messenger) {
    other.m_instance = VK_NULL_HANDLE;
    other.m_messenger = VK_NULL_HANDLE;
  }

  /**
   *@brief Move-assign from another instance, releasing any instance already held
   */
  Instance&
  operator=(Instance&& other) PF_NOEXCEPT {
    if (this != &other) {
      destroy_();
      m_instance = other.m_instance;
      m_messenger = other.m_messenger;
      other.m_instance = VK_NULL_HANDLE;
      other.m_messenger = VK_NULL_HANDLE;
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
  physical_devices(std::span<PhysicalDevice> out) const {
    PF_REQUIRE(!out.empty());
    std::array<VkPhysicalDevice, PhysicalDevice::max_count> native_phys_devices{
        VK_NULL_HANDLE};
    auto count = static_cast<uint32_t>(native_phys_devices.size());
    const auto result =
        vkEnumeratePhysicalDevices(m_instance, &count, native_phys_devices.data());
    if (result != VK_SUCCESS && result != VK_INCOMPLETE) {
      throw VulkanError(result, "failed to enumerate physical devices");
    }
    const std::size_t written = std::min<std::size_t>(count, out.size());
    for (std::size_t i = 0; i < written; i++) {
      out[i] = native_phys_devices[i];
    }
    return static_cast<std::uint32_t>(written);
  }

  /**
   *@brief Raw Vulkan instance handle
   */
  [[nodiscard]] VkInstance
  native_handle() const PF_NOEXCEPT {
    return m_instance;
  }

  /**
   *@brief Whether this instance owns no Vulkan instance
   */
  [[nodiscard]] bool
  is_null() const PF_NOEXCEPT {
    return m_instance == VK_NULL_HANDLE;
  }

private:
  void
  destroy_() PF_NOEXCEPT {
    if (m_messenger != VK_NULL_HANDLE) {
      destroy_validation_messenger(m_instance, m_messenger);
      m_messenger = VK_NULL_HANDLE;
    }
    if (m_instance != VK_NULL_HANDLE) {
      vkDestroyInstance(m_instance, nullptr);
      m_instance = VK_NULL_HANDLE;
    }
  }

  VkInstance m_instance{VK_NULL_HANDLE};
  VkDebugUtilsMessengerEXT m_messenger{VK_NULL_HANDLE};
};

} // namespace pf::gpu

namespace pf::gpu {

[[nodiscard]] bool
debug_utils_extension_available() {
  std::uint32_t count = 0;
  throw_on_failure(vkEnumerateInstanceExtensionProperties(nullptr, &count, nullptr));
  if (count == 0) {
    return false;
  }

  constexpr std::size_t inline_extension_capacity = 32;
  detail::EnumerationBuffer<VkExtensionProperties, inline_extension_capacity> extensions;
  VkExtensionProperties* const extension_data = extensions.resize(count);
  const auto result =
      vkEnumerateInstanceExtensionProperties(nullptr, &extensions.count, extension_data);
  if (result != VK_SUCCESS && result != VK_INCOMPLETE) {
    throw VulkanError(result, "failed to enumerate instance extensions");
  }

  for (std::uint32_t i = 0; i < extensions.count; ++i) {
    if (std::string_view{extensions.data()[i].extensionName} ==
        VK_EXT_DEBUG_UTILS_EXTENSION_NAME) {
      return true;
    }
  }
  return false;
}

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
  *this = physical.properties();
}

[[nodiscard]] DeviceProperties
from_native(const VkPhysicalDeviceProperties& properties) PF_NOEXCEPT {
  return DeviceProperties{
      properties.apiVersion,
      properties.driverVersion,
      properties.vendorID,
      properties.deviceID,
      from_native(properties.deviceType),
      c_str_view(properties.deviceName, VK_MAX_PHYSICAL_DEVICE_NAME_SIZE),
      from_native(properties.limits)};
}

} // namespace pf::gpu
