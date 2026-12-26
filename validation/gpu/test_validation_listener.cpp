#include <atomic>
#include <cstddef>
#include <optional>
#include <string_view>

#include <catch2/catch_test_macros.hpp>
#include <volk.h>

#include <PixelForgeValidationHelpers/helpers.hpp>

import PixelForge.core;
import PixelForge.gpu;

namespace {

std::atomic<std::size_t> g_scoped_errors{0};

void
on_scoped_error(std::string_view) noexcept {
  g_scoped_errors.fetch_add(1, std::memory_order_relaxed);
}

pf::gpu::LoaderGuard&
shared_loader() {
  static pf::gpu::LoaderGuard guard;
  return guard;
}

bool
ensure_loader() {
  try {
    (void) shared_loader();
  } catch (const pf::gpu::VulkanError& e) {
    if (e.result() == VK_ERROR_INITIALIZATION_FAILED) {
      return false;
    }
    throw;
  }
  return true;
}

std::optional<pf::gpu::Instance>
make_validation_instance() {
  try {
    return pf::gpu::Instance{"PixelForge_listener_check", PF_GPU_API_VERSION, true};
  } catch (const pf::gpu::VulkanError& e) {
    if (e.result() == VK_ERROR_LAYER_NOT_PRESENT ||
        e.result() == VK_ERROR_INITIALIZATION_FAILED) {
      return std::nullopt;
    }
    throw;
  }
}

void
trigger_validation_error(pf::gpu::Instance const& instance) {
  vkEnumeratePhysicalDevices(instance.native_handle(), nullptr, nullptr);
}

struct LateErrorFixture {
  ~LateErrorFixture() {
    try {
      if (ensure_loader() && pf::gpu::validation_layer_available()) {
        if (auto instance = make_validation_instance()) {
          trigger_validation_error(*instance);
        }
      }
      // NOLINTNEXTLINE(bugprone-empty-catch): destructor must not throw
    } catch (...) {
    }
  }
};

} // namespace

PF_TEST_CASE("clean test case produces no validation failures", "[validation-listener]") {
  CHECK(1 == 1);
}

PF_TEST_CASE("scoped validation capture keeps intentional errors out of the report",
             "[validation-listener]") {
  if (!ensure_loader()) {
    SKIP("no vulkan loader present");
  }
  if (!pf::gpu::validation_layer_available()) {
    SKIP("no vulkan validation layer present");
  }
  auto instance = make_validation_instance();
  REQUIRE(instance.has_value());

  g_scoped_errors.store(0, std::memory_order_relaxed);
  const auto previous = pf::gpu::set_validation_error_handler(&on_scoped_error);
  pf::gpu::reset_validation_error_count();
  trigger_validation_error(*instance);
  CHECK(g_scoped_errors.load(std::memory_order_relaxed) == 1u);
  CHECK(pf::gpu::validation_error_count() == 1u);
  pf::gpu::set_validation_error_handler(previous);
  pf::gpu::reset_validation_error_count();
}

PF_TEST_CASE("unsuppressed validation error is attributed to its test case",
             "[validation-listener]") {
  if (!ensure_loader()) {
    SKIP("no vulkan loader present");
  }
  if (!pf::gpu::validation_layer_available()) {
    SKIP("no vulkan validation layer present");
  }
  auto instance = make_validation_instance();
  REQUIRE(instance.has_value());

  trigger_validation_error(*instance);
  CHECK(1 == 1);
}

TEST_CASE_PERSISTENT_FIXTURE(
    LateErrorFixture,
    "[validation-listener]: errors after test execution stay out of cumulative reports",
    "[validation-listener]") {
  if (!ensure_loader() || !pf::gpu::validation_layer_available()) {
    SKIP("no vulkan validation layer present");
  }
  CHECK(1 == 1);
}
