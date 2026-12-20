module;

#include <mutex>

#include <PixelForge/core/macros.hpp>
#include <volk.h>

export module PixelForge.gpu:loader;

import PixelForge.core;

namespace pf::gpu {
inline std::once_flag g_loader_once;
}

export namespace pf::gpu {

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
void
throw_on_failure(VkResult result);

/**
 *@brief Load the Vulkan entry points
 *
 * Idempotent: the first call loads the Vulkan loader via volk and later
 * calls are no-ops. Throws VulkanError with VK_ERROR_INITIALIZATION_FAILED
 * when no Vulkan loader is present.
 */
void
initialize();

void
throw_on_failure(VkResult result) {
  if (result != VK_SUCCESS) {
    throw VulkanError(result, "Vulkan operation failed");
  }
}

void
initialize() {
  std::call_once(g_loader_once, [] { throw_on_failure(volkInitialize()); });
}

} // namespace pf::gpu
