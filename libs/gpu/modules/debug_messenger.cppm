module;

#include <cstddef>
#include <string_view>

#include <PixelForge/core/macros.hpp>
#include <volk.h>

export module PixelForge.gpu:debug_messenger;

import PixelForge.core;

// The GPU layer and its debug callbacks are single-threaded by contract:
// logger/handler/counter state is unsynchronized and must not be mutated while
// a callback can be in flight.

namespace pf::gpu {

VKAPI_ATTR VkBool32 VKAPI_CALL
validation_messenger_callback(VkDebugUtilsMessageSeverityFlagBitsEXT severity,
                              VkDebugUtilsMessageTypeFlagsEXT type,
                              const VkDebugUtilsMessengerCallbackDataEXT* data,
                              void* user_data) noexcept;

} // namespace pf::gpu

export namespace pf::gpu {

/**
 *@brief Name of the standard Khronos validation layer
 */
inline constexpr std::string_view validation_layer_name = "VK_LAYER_KHRONOS_validation";

/**
 *@brief Handler invoked for each Vulkan validation-layer error
 */
// NOLINTNEXTLINE(readability-identifier-naming)
using ValidationErrorHandler = void (*)(std::string_view message) PF_NOEXCEPT;

/**
 *@brief Number of Vulkan validation-layer errors observed since the last reset
 */
[[nodiscard]] std::size_t
validation_error_count() PF_NOEXCEPT;

/**
 *@brief Clear the Vulkan validation-layer error count
 *
 * Must be called only when no Vulkan debug callbacks can be in flight (e.g.
 * from the test thread between GPU calls): the GPU layer and its callbacks are
 * single-threaded by contract and this state is not synchronized.
 */
void
reset_validation_error_count() PF_NOEXCEPT;

/**
 *@brief Install a validation-layer error handler, returning the previous one
 *
 * Must be called only when no Vulkan debug callbacks can be in flight (e.g.
 * from the test thread between GPU calls): the GPU layer and its callbacks are
 * single-threaded by contract and in-flight switching is not synchronized.
 */
ValidationErrorHandler
set_validation_error_handler(ValidationErrorHandler handler) PF_NOEXCEPT;

/**
 *@brief Logger used by default for validation-layer messages
 */
[[nodiscard]] log::LoggerRef
default_validation_logger() noexcept;

/**
 *@brief Set the logger receiving validation-layer messages, returning the
 * previous one
 *
 * The referenced backend must outlive any active validation messenger.
 * Must be called only when no Vulkan debug callbacks can be in flight (e.g.
 * from the test thread between GPU calls): the GPU layer and its callbacks are
 * single-threaded by contract and in-flight switching is not synchronized.
 */
log::LoggerRef
set_validation_logger(log::LoggerRef logger) PF_NOEXCEPT;

/**
 *@brief Create the debug utils messenger for @p instance and store it in
 * @p out_messenger, returning the underlying Vulkan result
 *
 * Requires VK_EXT_debug_utils to be enabled on @p instance and
 * volkLoadInstance(instance) to have been called. On failure
 * @p out_messenger is left unchanged.
 */
[[nodiscard]] VkResult
create_validation_messenger(VkInstance instance,
                            VkDebugUtilsMessengerEXT& out_messenger) PF_NOEXCEPT;

/**
 *@brief Destroy a debug utils messenger created by create_validation_messenger
 */
void
destroy_validation_messenger(VkInstance instance,
                             VkDebugUtilsMessengerEXT messenger) PF_NOEXCEPT;

} // export namespace pf::gpu

namespace pf::gpu {

inline std::size_t g_validation_errors{0};
inline ValidationErrorHandler g_validation_error_handler{nullptr};
inline log::ConsoleBackend g_default_validation_backend{};
inline log::LoggerRef g_validation_logger{default_validation_logger()};

[[nodiscard]] constexpr log::Level
severity_level(VkDebugUtilsMessageSeverityFlagBitsEXT severity) PF_NOEXCEPT {
  if ((severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT) != 0) {
    return log::Level::Error;
  }
  if ((severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT) != 0) {
    return log::Level::Warning;
  }
  if ((severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_INFO_BIT_EXT) != 0) {
    return log::Level::Info;
  }
  return log::Level::Trace;
}

VKAPI_ATTR VkBool32 VKAPI_CALL
validation_messenger_callback(VkDebugUtilsMessageSeverityFlagBitsEXT severity,
                              VkDebugUtilsMessageTypeFlagsEXT /*type*/,
                              const VkDebugUtilsMessengerCallbackDataEXT* data,
                              void* /*user_data*/) noexcept {
  try {
    const std::string_view message = (data != nullptr && data->pMessage != nullptr)
                                         ? std::string_view{data->pMessage}
                                         : std::string_view{};
    if (!message.empty()) {
      g_validation_logger.log(severity_level(severity), "{}", message);
    }
    if ((severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT) != 0) {
      ++g_validation_errors;
      if (g_validation_error_handler != nullptr) {
        g_validation_error_handler(message);
      }
    }
    // NOLINTNEXTLINE(bugprone-empty-catch): must not unwind through the Vulkan C ABI
  } catch (...) {
  }
  return VK_FALSE;
}

[[nodiscard]] std::size_t
validation_error_count() PF_NOEXCEPT {
  return g_validation_errors;
}

void
reset_validation_error_count() PF_NOEXCEPT {
  g_validation_errors = 0;
}

ValidationErrorHandler
set_validation_error_handler(ValidationErrorHandler handler) PF_NOEXCEPT {
  const auto previous = g_validation_error_handler;
  g_validation_error_handler = handler;
  return previous;
}

[[nodiscard]] log::LoggerRef
default_validation_logger() noexcept {
  return g_default_validation_backend;
}

log::LoggerRef
set_validation_logger(log::LoggerRef logger) PF_NOEXCEPT {
  const auto previous = g_validation_logger;
  g_validation_logger = logger;
  return previous;
}

[[nodiscard]] VkResult
create_validation_messenger(VkInstance instance,
                            VkDebugUtilsMessengerEXT& out_messenger) PF_NOEXCEPT {
  VkDebugUtilsMessengerCreateInfoEXT messenger_info{};
  messenger_info.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT;
  messenger_info.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT |
                                   VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
  messenger_info.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT |
                               VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT |
                               VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT;
  messenger_info.pfnUserCallback = &validation_messenger_callback;
  messenger_info.pUserData = nullptr;

  VkDebugUtilsMessengerEXT messenger{VK_NULL_HANDLE};
  const VkResult result =
      vkCreateDebugUtilsMessengerEXT(instance, &messenger_info, nullptr, &messenger);
  if (result == VK_SUCCESS) {
    out_messenger = messenger;
  }
  return result;
}

void
destroy_validation_messenger(VkInstance instance,
                             VkDebugUtilsMessengerEXT messenger) PF_NOEXCEPT {
  vkDestroyDebugUtilsMessengerEXT(instance, messenger, nullptr);
}

} // namespace pf::gpu
