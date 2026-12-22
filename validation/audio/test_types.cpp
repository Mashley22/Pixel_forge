#include <string_view>

#include <catch2/catch_test_macros.hpp>
#include <miniaudio.h>

#include <PixelForgeValidationHelpers/helpers.hpp>

import PixelForge.audio;

PF_TEST_CASE("succeeded only accepts MA_SUCCESS", "[audio]") {
  CHECK(pf::audio::succeeded(MA_SUCCESS));
  CHECK_FALSE(pf::audio::succeeded(MA_INVALID_ARGS));
  CHECK_FALSE(pf::audio::succeeded(MA_NO_DEVICE));
}

PF_TEST_CASE("vendored formats and backends map to native enums", "[audio]") {
  CHECK(pf::audio::to_native(pf::audio::PcmFormat::Type::F32) == ma_format_f32);
  CHECK(pf::audio::to_native(pf::audio::PcmFormat::Type::S16) == ma_format_s16);
  CHECK(pf::audio::from_native(ma_format_u8) == pf::audio::PcmFormat::Type::U8);
  CHECK(pf::audio::to_native(pf::audio::Backend::Null) == ma_backend_null);
  CHECK(pf::audio::to_native(pf::audio::Backend::Alsa) == ma_backend_alsa);
  CHECK(pf::audio::from_native(ma_backend_wasapi) == pf::audio::Backend::Wasapi);
}

PF_TEST_CASE("PcmFormat carries type, channels and sample rate", "[audio]") {
  constexpr pf::audio::PcmFormat default_format{};
  CHECK(default_format.type == pf::audio::PcmFormat::Type::F32);
  CHECK(default_format.channels == 2U);
  CHECK(default_format.sample_rate == 48000U);
  CHECK(default_format.sample_rate == pf::audio::PcmFormat::default_sample_rate);

  constexpr pf::audio::PcmFormat format{
      .type = pf::audio::PcmFormat::Type::S16, .channels = 1, .sample_rate = 44100};
  CHECK(pf::audio::to_native(format) == ma_format_s16);
}

PF_TEST_CASE("throw_on_failure accepts success", "[audio]") {
  pf::audio::throw_on_failure(MA_SUCCESS);
  SUCCEED();
}

PF_TEST_CASE("throw_on_failure throws MiniaudioError on failure", "[audio]") {
  CHECK_THROWS_AS(pf::audio::throw_on_failure(MA_INVALID_ARGS),
                  pf::audio::MiniaudioError);

  try {
    pf::audio::throw_on_failure(MA_INVALID_ARGS);
    FAIL("throw_on_failure did not throw");
  } catch (const pf::audio::MiniaudioError& error) {
    CHECK(error.result() == MA_INVALID_ARGS);
    CHECK_FALSE(std::string_view(error.what()).empty());
  }
}
