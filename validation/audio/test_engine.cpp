#include <chrono>
#include <cmath>
#include <thread>
#include <type_traits>

#include <catch2/catch_test_macros.hpp>
#include <miniaudio.h>

#include <PixelForgeValidationHelpers/helpers.hpp>

import PixelForge.audio;

static_assert(!std::is_copy_constructible_v<pf::audio::Engine>);
static_assert(!std::is_move_constructible_v<pf::audio::Engine>);
static_assert(!std::is_copy_constructible_v<pf::audio::Sound>);
static_assert(!std::is_move_constructible_v<pf::audio::Sound>);

PF_TEST_CASE("engine works without an output device", "[audio]") {
  pf::audio::Engine engine({.sample_rate = 0,
                            .channels = 0,
                            .no_device = true,
                            .period_size_ms = 0,
                            .backends = {}});

  CHECK(engine.sample_rate() > 0U);
  CHECK(engine.channels() > 0U);
  CHECK(engine.poll_error() == MA_SUCCESS);

  engine.set_volume(0.5f);
  CHECK(std::abs(engine.volume() - 0.5f) < 1e-3f);
}

PF_TEST_CASE("engine applies a custom sample rate and channel count", "[audio]") {
  pf::audio::Engine engine({.sample_rate = 44100,
                            .channels = 1,
                            .no_device = true,
                            .period_size_ms = 0,
                            .backends = {}});

  CHECK(engine.sample_rate() == 44100U);
  CHECK(engine.channels() == 1U);
}

PF_TEST_CASE("sounds are controlled through a low-level engine", "[audio]") {
  pf::audio::Engine engine({.sample_rate = 48000,
                            .channels = 2,
                            .no_device = true,
                            .period_size_ms = 0,
                            .backends = {}});

  pf::audio::Sound sound(engine, PF_AUDIO_TEST_SOUND_PATH);
  sound.set_volume(0.5f);
  sound.set_looping(true);
  sound.start();
  CHECK(sound.is_playing());
  sound.seek(0);
  sound.stop();
  CHECK_FALSE(sound.is_playing());
}

PF_TEST_CASE("multiple sounds can be active at once", "[audio]") {
  pf::audio::Engine engine({.sample_rate = 48000,
                            .channels = 2,
                            .no_device = true,
                            .period_size_ms = 0,
                            .backends = {}});

  pf::audio::Sound first(engine, PF_AUDIO_TEST_SOUND_PATH);
  pf::audio::Sound second(engine, PF_AUDIO_TEST_SOUND_PATH);
  first.start();
  second.start();
  CHECK(first.is_playing());
  CHECK(second.is_playing());
  first.stop();
  second.stop();
}

PF_TEST_CASE("engine renders sounds while the device is running", "[audio]") {
  pf::audio::Engine engine({.sample_rate = 48000,
                            .channels = 2,
                            .no_device = true,
                            .period_size_ms = 10,
                            .backends = {}});
  pf::audio::Sound sound(engine, PF_AUDIO_TEST_SOUND_PATH);

  engine.start();
  sound.set_volume(0.5f);
  sound.set_looping(true);
  engine.start();
  sound.set_volume(0.25f);
  sound.set_looping(false);
  sound.seek(0);
  sound.start();
  std::this_thread::sleep_for(std::chrono::milliseconds(20));
  sound.seek(0);
  CHECK(sound.is_playing());
  sound.stop();
  CHECK_FALSE(sound.is_playing());

  for (int index = 0; index < 4; ++index) {
    pf::audio::Sound transient(engine, PF_AUDIO_TEST_SOUND_PATH);
    transient.start();
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
  }

  engine.stop();
  CHECK(engine.poll_error() == MA_SUCCESS);
}

PF_TEST_CASE("sound loading failures surface as AudioError", "[audio]") {
  pf::audio::Engine engine({.sample_rate = 0,
                            .channels = 0,
                            .no_device = true,
                            .period_size_ms = 0,
                            .backends = {}});

  try {
    pf::audio::Sound sound(engine, "pf-missing-sound.wav");
    FAIL("loading a missing file did not throw");
  } catch (const pf::audio::AudioError& error) {
    CHECK(error.result() == MA_DOES_NOT_EXIST);
  }
}
