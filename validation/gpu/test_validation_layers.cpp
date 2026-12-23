#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <mutex>
#include <optional>
#include <string_view>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <volk.h>

#include <PixelForgeValidationHelpers/helpers.hpp>

import PixelForge.gpu;
import PixelForge.core;

namespace {

bool
loader_available() {
  try {
    pf::gpu::LoaderGuard guard;
  } catch (const pf::gpu::VulkanError& e) {
    if (e.result() == VK_ERROR_INITIALIZATION_FAILED) {
      return false;
    }
    throw;
  }
  return true;
}

std::optional<pf::gpu::Instance>
make_instance(bool validation_layers) {
  try {
    return pf::gpu::Instance{"PixelForge_tests", PF_GPU_API_VERSION, validation_layers};
  } catch (const pf::gpu::VulkanError& e) {
    FAIL("unexpected VulkanError result from instance creation: "
         << static_cast<int>(e.result()));
  }
  return std::nullopt;
}

template <std::size_t N>
struct MessageBuffer {
  std::array<char, N> data{};
  std::size_t size{0};

  void
  assign(std::string_view message) noexcept {
    size = std::min(message.size(), data.size());
    std::copy_n(message.begin(), static_cast<std::ptrdiff_t>(size), data.data());
  }

  [[nodiscard]] std::string_view
  view() const noexcept {
    return {data.data(), size};
  }
};

struct LogCapture {
  std::atomic<std::size_t> error_records{0};
  MessageBuffer<512> last_error;
  mutable std::mutex mutex;

  void
  log(const pf::log::Record& record) {
    if (record.level != pf::log::Level::Error) {
      return;
    }
    const std::lock_guard<std::mutex> lock(mutex);
    error_records.fetch_add(1, std::memory_order_relaxed);
    last_error.assign(record.msg);
  }

  [[nodiscard]] std::string_view
  last_error_view() const {
    const std::lock_guard<std::mutex> lock(mutex);
    return last_error.view();
  }
};

struct ErrorCapture {
  std::atomic<std::size_t> errors{0};
  MessageBuffer<512> last_message;
  mutable std::mutex mutex;

  void
  record(std::string_view message) {
    const std::lock_guard<std::mutex> lock(mutex);
    errors.fetch_add(1, std::memory_order_relaxed);
    last_message.assign(message);
  }

  [[nodiscard]] std::string_view
  last_message_view() const {
    const std::lock_guard<std::mutex> lock(mutex);
    return last_message.view();
  }
};

class ScopedValidationCapture {
public:
  ScopedValidationCapture(ErrorCapture& errors, LogCapture& log)
    : m_previous_handler(pf::gpu::set_validation_error_handler(&on_error)),
      m_previous_logger(pf::gpu::set_validation_logger(log)), m_errors(&errors) {
    s_active.store(this, std::memory_order_release);
    pf::gpu::reset_validation_error_count();
  }

  ~ScopedValidationCapture() {
    s_active.store(nullptr, std::memory_order_release);
    pf::gpu::set_validation_error_handler(m_previous_handler);
    pf::gpu::set_validation_logger(m_previous_logger);
    pf::gpu::reset_validation_error_count();
  }

  ScopedValidationCapture(const ScopedValidationCapture&) = delete;
  ScopedValidationCapture&
  operator=(const ScopedValidationCapture&) = delete;

private:
  static void
  on_error(std::string_view message) noexcept {
    if (const auto active = s_active.load(std::memory_order_acquire); active != nullptr) {
      active->record_(message);
    }
  }

  void
  record_(std::string_view message) {
    m_errors->record(message);
  }

  inline static std::atomic<ScopedValidationCapture*> s_active{nullptr};
  pf::gpu::ValidationErrorHandler m_previous_handler{nullptr};
  pf::log::LoggerRef m_previous_logger;
  ErrorCapture* m_errors;
};

} // namespace

PF_TEST_CASE("validation layer availability matches the loader", "[gpu]") {
  if (!loader_available()) {
    SKIP("no vulkan loader present");
  }
  pf::gpu::LoaderGuard guard;

  std::uint32_t count = 0;
  REQUIRE(vkEnumerateInstanceLayerProperties(&count, nullptr) == VK_SUCCESS);
  std::array<VkLayerProperties, 64> layers{};
  auto query_count = std::min<std::uint32_t>(count, 64u);
  const auto result = vkEnumerateInstanceLayerProperties(&query_count, layers.data());
  REQUIRE((result == VK_SUCCESS || result == VK_INCOMPLETE));

  bool native_available = false;
  for (std::uint32_t i = 0; i < query_count; ++i) {
    if (std::string_view{layers[i].layerName} == pf::gpu::validation_layer_name) {
      native_available = true;
    }
  }
  CHECK(pf::gpu::validation_layer_name == "VK_LAYER_KHRONOS_validation");
  CHECK(pf::gpu::validation_layer_available() == native_available);
}

PF_TEST_CASE("instance enables validation layers when requested", "[gpu]") {
  if (!loader_available()) {
    SKIP("no vulkan loader present");
  }
  pf::gpu::LoaderGuard guard;
  if (!pf::gpu::validation_layer_available()) {
    SKIP("no validation layer present");
  }

  auto instance = make_instance(true);
  REQUIRE(instance.has_value());
  REQUIRE_FALSE(instance->is_null());

  std::uint32_t device_count = 0;
  REQUIRE(vkEnumeratePhysicalDevices(instance->native_handle(), &device_count, nullptr) ==
          VK_SUCCESS);
  REQUIRE(device_count >= 1u);
  std::array<VkPhysicalDevice, 16> devices{};
  auto device_query = std::min<std::uint32_t>(device_count, 16u);
  REQUIRE(vkEnumeratePhysicalDevices(
              instance->native_handle(), &device_query, devices.data()) == VK_SUCCESS);

  std::uint32_t layer_count = 0;
  REQUIRE(vkEnumerateDeviceLayerProperties(devices[0], &layer_count, nullptr) ==
          VK_SUCCESS);
  std::array<VkLayerProperties, 16> enabled_layers{};
  auto layer_query = std::min<std::uint32_t>(layer_count, 16u);
  REQUIRE(vkEnumerateDeviceLayerProperties(
              devices[0], &layer_query, enabled_layers.data()) == VK_SUCCESS);

  bool active = false;
  for (std::uint32_t i = 0; i < layer_query; ++i) {
    if (std::string_view{enabled_layers[i].layerName} == pf::gpu::validation_layer_name) {
      active = true;
    }
  }
  CHECK(active);
}

PF_TEST_CASE("instance uses the build-configured default for validation layers",
             "[gpu]") {
  if (!loader_available()) {
    SKIP("no vulkan loader present");
  }
  pf::gpu::LoaderGuard guard;
#ifdef PIXELFORGE_GPU_VALIDATION_LAYERS
  if (!pf::gpu::validation_layer_available()) {
    SKIP("no validation layer present");
  }
#endif

  try {
    pf::gpu::Instance instance{"PixelForge_tests"};
    REQUIRE_FALSE(instance.is_null());
  } catch (const pf::gpu::VulkanError& e) {
    FAIL("unexpected VulkanError result from default instance creation: "
         << static_cast<int>(e.result()));
  }
}

PF_TEST_CASE("instance runs without validation layers when disabled", "[gpu]") {
  if (!loader_available()) {
    SKIP("no vulkan loader present");
  }
  pf::gpu::LoaderGuard guard;

  auto instance = make_instance(false);
  REQUIRE(instance.has_value());
  REQUIRE_FALSE(instance->is_null());
}

PF_TEST_CASE("debug utils messenger routes validation errors through pf::log", "[gpu]") {
  if (!loader_available()) {
    SKIP("no vulkan loader present");
  }
  pf::gpu::LoaderGuard guard;
  if (!pf::gpu::validation_layer_available()) {
    SKIP("no validation layer present");
  }
  if (!pf::gpu::debug_utils_extension_available()) {
    SKIP("no VK_EXT_debug_utils extension present");
  }

  ErrorCapture errors;
  LogCapture log;
  {
    ScopedValidationCapture capture{errors, log};
    auto instance = make_instance(true);
    REQUIRE(instance.has_value());
    REQUIRE_FALSE(instance->is_null());
    CHECK(pf::gpu::validation_error_count() == 0u);

    vkEnumeratePhysicalDevices(instance->native_handle(), nullptr, nullptr);

    REQUIRE(errors.errors.load() == 1u);
    CHECK(pf::gpu::validation_error_count() == 1u);
    CHECK(errors.last_message_view().find("VUID-") != std::string_view::npos);
    REQUIRE(log.error_records.load() == 1u);
    CHECK(log.last_error_view().find("VUID-") != std::string_view::npos);

    pf::gpu::Instance moved{std::move(*instance)};
    vkEnumeratePhysicalDevices(moved.native_handle(), nullptr, nullptr);
    CHECK(errors.errors.load() == 2u);
    CHECK(pf::gpu::validation_error_count() == 2u);

    pf::gpu::reset_validation_error_count();
    CHECK(pf::gpu::validation_error_count() == 0u);
  }
  CHECK(pf::gpu::validation_error_count() == 0u);
}

PF_TEST_CASE("normal instance usage emits no validation errors", "[gpu]") {
  if (!loader_available()) {
    SKIP("no vulkan loader present");
  }
  pf::gpu::LoaderGuard guard;
  pf::gpu::reset_validation_error_count();

  auto instance = make_instance(pf::gpu::validation_layer_available());
  REQUIRE(instance.has_value());
  REQUIRE_FALSE(instance->is_null());

  const std::uint32_t count = instance->count_physical_devices();
  if (count == 0u) {
    SKIP("no vulkan device present");
  }
  std::vector<pf::gpu::PhysicalDevice> devices(count);
  REQUIRE(instance->physical_devices(devices) >= 1u);
  CHECK(pf::gpu::validation_error_count() == 0u);

  pf::gpu::Instance moved{std::move(*instance)};
  CHECK(moved.count_physical_devices() == count);
  CHECK(pf::gpu::validation_error_count() == 0u);
}

#ifdef PIXELFORGE_GPU_VALIDATION_LAYERS

PF_TEST_CASE("strict validation layers fail when the layer is missing", "[gpu]") {
  if (!loader_available()) {
    SKIP("no vulkan loader present");
  }
  pf::gpu::LoaderGuard guard;
  if (pf::gpu::validation_layer_available()) {
    SKIP("validation layer is present");
  }

  try {
    pf::gpu::Instance instance{"PixelForge_tests", PF_GPU_API_VERSION, true};
    FAIL("expected VulkanError when the validation layer is missing");
  } catch (const pf::gpu::VulkanError& e) {
    CHECK(e.result() == VK_ERROR_LAYER_NOT_PRESENT);
  }
}

#endif
