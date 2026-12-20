module;

#include <PixelForge/core/macros.hpp>
#include <volk.h>

export module PixelForge.gpu:loader;

import PixelForge.core;

namespace pf::gpu {
inline bool g_loader_initialized = false;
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
 *@brief Whether the Vulkan entry points are currently loaded
 *
 * The GPU layer is single-threaded by contract: this and the loader lifetime
 * functions must not be called concurrently.
 */
[[nodiscard]] bool
is_initialized() PF_NOEXCEPT;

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
 *@brief Scope guard owning the Vulkan loader lifetime
 *
 * Calls initialize() on construction and finalize() on destruction.
 * Non-copyable and non-movable so a single guard owns the loader state;
 * guards must not be nested.
 */
class LoaderGuard {
public:
  LoaderGuard() { initialize(); }
  ~LoaderGuard() { finalize(); }

  LoaderGuard(const LoaderGuard&) = delete;
  LoaderGuard&
  operator=(const LoaderGuard&) = delete;
  LoaderGuard(LoaderGuard&&) = delete;
  LoaderGuard&
  operator=(LoaderGuard&&) = delete;
};

[[nodiscard]] bool
is_initialized() PF_NOEXCEPT {
  return g_loader_initialized;
}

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

void
throw_on_failure(VkResult result) {
  if (result != VK_SUCCESS) {
    throw VulkanError(result, "Vulkan operation failed");
  }
}

} // namespace pf::gpu
