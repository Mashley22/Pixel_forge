#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <thread>
#include <type_traits>

#include <catch2/catch_test_macros.hpp>
#include <miniaudio.h>

#include <PixelForgeValidationHelpers/helpers.hpp>

import PixelForge.audio;

static_assert(!std::is_copy_constructible_v<pf::audio::Device>);
static_assert(!std::is_move_constructible_v<pf::audio::Device>);
static_assert(!std::is_copy_assignable_v<pf::audio::Device>);
static_assert(!std::is_move_assignable_v<pf::audio::Device>);

namespace {

struct CallbackState {
  std::atomic<unsigned> count{0};
  std::atomic<bool> handle_valid{false};
};

void
count_callback(
    pf::audio::DeviceHandle handle, void*, const void*, std::uint32_t, void* user_data) {
  auto* state = static_cast<CallbackState*>(user_data);
  if (!handle.is_null() && handle.native_handle() != nullptr) {
    state->handle_valid.store(true, std::memory_order_relaxed);
  }
  state->count.fetch_add(1U, std::memory_order_relaxed);
}

void
record_frame_count(pf::audio::DeviceHandle,
                   void*,
                   const void*,
                   std::uint32_t frame_count,
                   void* user_data) {
  static_cast<std::atomic<unsigned>*>(user_data)->store(frame_count,
                                                        std::memory_order_relaxed);
}

bool
wait_for_callback(const std::atomic<unsigned>& counter) {
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(1);
  while (counter.load(std::memory_order_relaxed) == 0U &&
         std::chrono::steady_clock::now() < deadline) {
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  return counter.load(std::memory_order_relaxed) > 0U;
}

} // namespace

PF_TEST_CASE("device starts, fires its callback and stops on the null backend",
             "[audio][device]") {
  CallbackState state;
  pf::audio::Device device(
      {.null_backend = true, .user_data = &state, .data_callback = count_callback});

  CHECK_FALSE(device.is_started());
  device.start();
  CHECK(device.is_started());
  CHECK(wait_for_callback(state.count));

  device.stop();
  CHECK_FALSE(device.is_started());
  CHECK(state.count.load(std::memory_order_relaxed) > 0U);
  CHECK(state.handle_valid.load(std::memory_order_relaxed));
}

PF_TEST_CASE("device period size in frames sizes data callbacks", "[audio][device]") {
  constexpr unsigned period_frames = 256U;
  std::atomic<unsigned> frames{0};
  pf::audio::Device device({.format = {.sample_rate = 48000},
                            .period_size_frames = period_frames,
                            .null_backend = true,
                            .user_data = &frames,
                            .data_callback = record_frame_count});

  CHECK(device.native_handle()->playback.internalPeriodSizeInFrames == period_frames);
  device.start();
  const bool fired = wait_for_callback(frames);
  device.stop();
  REQUIRE(fired);
  CHECK(frames.load(std::memory_order_relaxed) == period_frames);
}

PF_TEST_CASE("device exposes its configured rate and channel count", "[audio][device]") {
  pf::audio::Device device({.format = {.type = pf::audio::PcmFormat::Type::S16,
                                       .channels = 1,
                                       .sample_rate = 44100},
                            .null_backend = true});

  CHECK(device.sample_rate() == 44100U);
  CHECK(device.channels() == 1U);
  CHECK(device.format().type == pf::audio::PcmFormat::Type::S16);
  CHECK(device.format().channels == 1U);
  CHECK(device.format().sample_rate == 44100U);
  CHECK(device.native_handle() != nullptr);
  CHECK(static_cast<const pf::audio::Device&>(device).native_handle() != nullptr);
}

PF_TEST_CASE("device master volume round trips or reports unsupported",
             "[audio][device]") {
  pf::audio::Device device({.null_backend = true});

  device.set_master_volume(0.5f);
  const float volume = device.master_volume();
  CHECK((std::abs(volume - 0.5f) < 1e-3f || std::abs(volume - 1.0f) < 1e-3f));
}

PF_TEST_CASE("device without a data callback can be started", "[audio][device]") {
  pf::audio::Device device({.null_backend = true});

  CHECK(device.native_handle()->onData != nullptr);
  device.start();
  CHECK(device.is_started());
  device.stop();
  CHECK_FALSE(device.is_started());
}

PF_TEST_CASE("enumerated device id selects a device", "[audio][device]") {
  pf::audio::Context context({.backends = {}, .null_backend = true});
  std::array<pf::audio::DeviceInfo, 2> devices{};
  REQUIRE(context.playback_devices(devices) == 1);
  const pf::audio::DeviceId id = devices[0].device_id;

  (void) context.capture_devices(devices);

  pf::audio::Device device({.device_id = id}, &context);
  REQUIRE(device.native_handle()->playback.pID != nullptr);
  CHECK(ma_device_id_equal(&device.native_handle()->playback.id, id.native_handle()) !=
        MA_FALSE);

  device.start();
  CHECK(device.is_started());
  device.stop();
  CHECK_FALSE(device.is_started());
}

PF_TEST_CASE("device defaults to the backend's default device", "[audio][device]") {
  pf::audio::Context context({.backends = {}, .null_backend = true});
  pf::audio::Device device({}, &context);
  CHECK(device.native_handle()->playback.pID == nullptr);
}
