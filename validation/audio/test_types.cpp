#include <string_view>

#include <catch2/catch_test_macros.hpp>
#include <miniaudio.h>

#include <PixelForgeValidationHelpers/helpers.hpp>

import PixelForge.audio;

PF_TEST_CASE("succeeded only accepts MiniaudioResult::Success", "[audio]") {
  CHECK(pf::audio::succeeded(pf::audio::MiniaudioResult::Success));
  CHECK_FALSE(pf::audio::succeeded(pf::audio::MiniaudioResult::InvalidArgs));
  CHECK_FALSE(pf::audio::succeeded(pf::audio::MiniaudioResult::NoDevice));
}

PF_TEST_CASE("vendored results map to native ma_result", "[audio]") {
  CHECK(pf::audio::to_native(pf::audio::MiniaudioResult::Success) == MA_SUCCESS);
  CHECK(pf::audio::to_native(pf::audio::MiniaudioResult::InvalidArgs) == MA_INVALID_ARGS);
  CHECK(pf::audio::to_native(pf::audio::MiniaudioResult::DoesNotExist) ==
        MA_DOES_NOT_EXIST);
  CHECK(pf::audio::to_native(pf::audio::MiniaudioResult::NotImplemented) ==
        MA_NOT_IMPLEMENTED);
  CHECK(pf::audio::to_native(pf::audio::MiniaudioResult::FailedToStopBackendDevice) ==
        MA_FAILED_TO_STOP_BACKEND_DEVICE);
  CHECK(pf::audio::from_native(MA_DOES_NOT_EXIST) ==
        pf::audio::MiniaudioResult::DoesNotExist);
  CHECK(std::string_view(
            pf::audio::result_description(pf::audio::MiniaudioResult::InvalidArgs)) ==
        std::string_view(ma_result_description(MA_INVALID_ARGS)));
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
  pf::audio::throw_on_failure(pf::audio::MiniaudioResult::Success);
  SUCCEED();
}

PF_TEST_CASE("throw_on_failure throws MiniaudioError on failure", "[audio]") {
  CHECK_THROWS_AS(pf::audio::throw_on_failure(pf::audio::MiniaudioResult::InvalidArgs),
                  pf::audio::MiniaudioError);

  try {
    pf::audio::throw_on_failure(pf::audio::MiniaudioResult::InvalidArgs);
    FAIL("throw_on_failure did not throw");
  } catch (const pf::audio::MiniaudioError& error) {
    CHECK(error.result() == pf::audio::MiniaudioResult::InvalidArgs);
    CHECK_FALSE(std::string_view(error.what()).empty());
  }
}
