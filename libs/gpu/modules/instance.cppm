module;

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

#include <volk.h>

#include <PixelForge/core/macros.hpp>

export module PixelForge.gpu:instance;

import PixelForge.core;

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

class PhysicalDevice {
public:
  static constexpr std::size_t max_count = PF_GPU_MAX_PHYSICAL_DEVICES;

  constexpr PhysicalDevice() PF_NOEXCEPT = default;
  explicit(false) constexpr PhysicalDevice(VkPhysicalDevice device) : m_handle(device) {}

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

private:
  VkPhysicalDevice m_handle{VK_NULL_HANDLE};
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
 *@brief Name of the standard Khronos validation layer
 */
inline constexpr std::string_view validation_layer_name = "VK_LAYER_KHRONOS_validation";

/**
 *@brief Whether the Khronos validation layer is available to the loader
 *
 * Searches at most 64 instance layers.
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

[[nodiscard]] bool
validation_layer_available() {
  std::uint32_t count = 0;
  throw_on_failure(vkEnumerateInstanceLayerProperties(&count, nullptr));
  if (count == 0) {
    return false;
  }

  constexpr std::size_t max_layers = 64;
  std::array<VkLayerProperties, max_layers> layers{};
  std::uint32_t query_count =
      static_cast<std::uint32_t>(std::min<std::size_t>(count, max_layers));
  const auto result = vkEnumerateInstanceLayerProperties(&query_count, layers.data());
  if (result != VK_SUCCESS && result != VK_INCOMPLETE) {
    throw VulkanError(result, "failed to enumerate instance layers");
  }

  for (std::uint32_t i = 0; i < query_count; ++i) {
    if (std::string_view{layers[i].layerName} == validation_layer_name) {
      return true;
    }
  }
  return false;
}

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
   * Enables VK_LAYER_KHRONOS_validation when requested and available.
   * With PIXELFORGE_GPU_VALIDATION_LAYERS=ON a missing layer throws
   * VulkanError with VK_ERROR_LAYER_NOT_PRESENT; in the Debug-only automatic
   * mode a missing layer is skipped.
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

    VkInstanceCreateInfo create_info{};
    create_info.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    create_info.pApplicationInfo = &app_info;

    if (validation_layers) {
      if (validation_layer_available()) {
        static constexpr const char* enabled_layers[] = {validation_layer_name.data()};
        create_info.enabledLayerCount = 1;
        create_info.ppEnabledLayerNames = enabled_layers;
      } else if (strict_validation_layers) {
        throw VulkanError(VK_ERROR_LAYER_NOT_PRESENT,
                          "VK_LAYER_KHRONOS_validation is not available");
      }
    }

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
  physical_devices(std::span<PhysicalDevice> out) const {
    PF_REQUIRE(!out.empty());
    std::array<VkPhysicalDevice, PhysicalDevice::max_count> native_phys_devices{
        VK_NULL_HANDLE};
    auto count = static_cast<uint32_t>(native_phys_devices.size());
    throw_on_failure(
        vkEnumeratePhysicalDevices(m_instance, &count, native_phys_devices.data()));
    for (std::size_t i = 0; i < std::min(static_cast<uint64_t>(count), out.size()); i++) {
      out[i] = native_phys_devices[i];
    }
    return count;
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
  VkInstance m_instance{VK_NULL_HANDLE};
};

} // namespace pf::gpu
