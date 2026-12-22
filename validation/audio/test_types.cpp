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
  CHECK(pf::audio::to_native(pf::audio::PcmFormat::F32) == ma_format_f32);
  CHECK(pf::audio::to_native(pf::audio::PcmFormat::S16) == ma_format_s16);
  CHECK(pf::audio::from_native(ma_format_u8) == pf::audio::PcmFormat::U8);
  CHECK(pf::audio::to_native(pf::audio::Backend::Null) == ma_backend_null);
  CHECK(pf::audio::to_native(pf::audio::Backend::Alsa) == ma_backend_alsa);
  CHECK(pf::audio::from_native(ma_backend_wasapi) == pf::audio::Backend::Wasapi);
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
