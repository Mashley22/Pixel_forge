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

PF_TEST_CASE("throw_on_failure accepts success", "[audio]") {
  pf::audio::throw_on_failure(MA_SUCCESS);
  SUCCEED();
}

PF_TEST_CASE("throw_on_failure throws AudioError on failure", "[audio]") {
  CHECK_THROWS_AS(pf::audio::throw_on_failure(MA_INVALID_ARGS), pf::audio::AudioError);

  try {
    pf::audio::throw_on_failure(MA_INVALID_ARGS);
    FAIL("throw_on_failure did not throw");
  } catch (const pf::audio::AudioError& error) {
    CHECK(error.result() == MA_INVALID_ARGS);
    CHECK_FALSE(std::string_view(error.what()).empty());
  }
}
