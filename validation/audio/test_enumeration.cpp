#include <array>
#include <span>
#include <string>
#include <type_traits>

#include <catch2/catch_test_macros.hpp>

#include <PixelForgeValidationHelpers/helpers.hpp>

import PixelForge.audio;

PF_TEST_CASE("null backend enumerates playback and capture devices", "[audio]") {
  pf::audio::Context context({.backends = {}, .null_backend = true});

  STATIC_REQUIRE(std::is_trivially_copyable_v<pf::audio::DeviceInfo>);
  STATIC_REQUIRE(std::is_trivially_copyable_v<pf::audio::DeviceId>);

  std::array<pf::audio::DeviceInfo, 4> playback{};
  REQUIRE(context.playback_devices(playback) == 1);
  CHECK(playback[0].id.empty());
  CHECK(playback[0].name == "NULL Playback Device");
  CHECK(playback[0].device_id == pf::audio::DeviceId{});
  CHECK(playback[0] == pf::audio::DeviceInfo{.id = {},
                                             .name = "NULL Playback Device",
                                             .device_id = pf::audio::DeviceId{}});

  std::array<pf::audio::DeviceInfo, 4> capture{};
  REQUIRE(context.capture_devices(capture) == 1);
  CHECK(capture[0].id.empty());
  CHECK(capture[0].name == "NULL Capture Device");
  CHECK(capture[0].device_id == pf::audio::DeviceId{});
}

PF_TEST_CASE("enumeration reports counts and truncates small spans", "[audio]") {
  pf::audio::Context context({.backends = {}, .null_backend = true});

  const std::size_t playback_count =
      context.playback_devices(std::span<pf::audio::DeviceInfo>{});
  REQUIRE(playback_count == 1);

  pf::audio::DeviceInfo truncated{};
  REQUIRE(context.playback_devices(std::span<pf::audio::DeviceInfo>(&truncated, 0)) == 1);
  CHECK(truncated.name.empty());
}

PF_TEST_CASE("device names are stable across re-enumeration", "[audio]") {
  pf::audio::Context context({.backends = {}, .null_backend = true});

  std::array<pf::audio::DeviceInfo, 2> first{};
  REQUIRE(context.playback_devices(first) == 1);
  const std::string name_copy(first[0].name);

  const pf::audio::DeviceId device_id_copy(first[0].device_id);

  (void) context.capture_devices(first);
  std::array<pf::audio::DeviceInfo, 2> second{};
  REQUIRE(context.playback_devices(second) == 1);
  CHECK(second[0].name == name_copy);
  CHECK(second[0].device_id == device_id_copy);
}
