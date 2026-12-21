#include <atomic>
#include <chrono>
#include <cstring>
#include <thread>

#include <catch2/catch_test_macros.hpp>
#include <miniaudio.h>

#include <PixelForgeValidationHelpers/helpers.hpp>

namespace {

struct NullBackendHarness {
  ma_context context;
  ma_device device;
  std::atomic<unsigned> callback_count{0U};
  bool context_initialized = false;
  bool device_initialized = false;

  NullBackendHarness() {
    // ma_device's enum members have no zero value, so avoid aggregate zero-init.
    std::memset(&context, 0, sizeof(context));
    std::memset(&device, 0, sizeof(device));
  }

  ~NullBackendHarness() {
    if (device_initialized) {
      ma_device_stop(&device);
      ma_device_uninit(&device);
    }
    if (context_initialized) {
      ma_context_uninit(&context);
    }
  }
};

void
count_frames(ma_device* pDevice, void* pOutput, const void*, ma_uint32 frameCount) {
  const auto bytes_per_frame =
      ma_get_bytes_per_frame(pDevice->playback.format, pDevice->playback.channels);
  if (frameCount > 0U) {
    std::memset(pOutput, 0, static_cast<std::size_t>(frameCount) * bytes_per_frame);
  }

  auto* count = static_cast<std::atomic<unsigned>*>(pDevice->pUserData);
  count->fetch_add(1U, std::memory_order_release);
}

} // namespace

PF_TEST_CASE("null backend drives a raw low-level device callback", "[audio]") {
  NullBackendHarness harness;
  const ma_backend backends[] = {ma_backend_null};

  REQUIRE(ma_context_init(backends, 1U, nullptr, &harness.context) == MA_SUCCESS);
  harness.context_initialized = true;

  auto config = ma_device_config_init(ma_device_type_playback);
  config.playback.format = ma_format_f32;
  config.playback.channels = 2U;
  config.sampleRate = 48000U;
  config.periodSizeInMilliseconds = 10U;
  config.dataCallback = &count_frames;
  config.pUserData = &harness.callback_count;

  REQUIRE(ma_device_init(&harness.context, &config, &harness.device) == MA_SUCCESS);
  harness.device_initialized = true;
  REQUIRE(ma_device_start(&harness.device) == MA_SUCCESS);

  const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(1);
  while (harness.callback_count.load(std::memory_order_acquire) == 0U &&
         std::chrono::steady_clock::now() < deadline) {
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }

  CHECK(harness.callback_count.load(std::memory_order_acquire) > 0U);
  CHECK(ma_device_is_started(&harness.device) != MA_FALSE);
}
