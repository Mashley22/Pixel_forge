#include <cmath>
#include <type_traits>

#include <catch2/catch_test_macros.hpp>
#include <miniaudio.h>

#include <PixelForgeValidationHelpers/helpers.hpp>

import PixelForge.audio;

static_assert(!std::is_copy_constructible_v<pf::audio::Engine>);
static_assert(!std::is_move_constructible_v<pf::audio::Engine>);
static_assert(!std::is_copy_constructible_v<pf::audio::Sound>);
static_assert(!std::is_move_constructible_v<pf::audio::Sound>);

PF_TEST_CASE("sound flags convert to native", "[audio]") {
  CHECK(pf::audio::to_native(pf::audio::SoundFlags(pf::audio::SoundFlag::None)) == 0U);

  const auto flags = pf::audio::SoundFlags(pf::audio::SoundFlag::Stream) |
                     pf::audio::SoundFlags(pf::audio::SoundFlag::Decode);
  CHECK(pf::audio::to_native(flags) ==
        static_cast<ma_uint32>(MA_SOUND_FLAG_STREAM | MA_SOUND_FLAG_DECODE));
}

PF_TEST_CASE("engine works without an output device", "[audio]") {
  pf::audio::Engine engine({.no_device = true});

  CHECK(engine.sample_rate() > 0U);
  CHECK(engine.channels() > 0U);

  engine.set_volume(0.5f);
  CHECK(std::abs(engine.volume() - 0.5f) < 1e-3f);
}

PF_TEST_CASE("sound can be loaded and controlled through an engine", "[audio]") {
  pf::audio::Engine engine({
      .sample_rate = 48000,
      .channels = 2,
      .no_device = true,
  });

  pf::audio::Sound sound(engine,
                         PF_AUDIO_TEST_SOUND_PATH,
                         pf::audio::SoundFlags(pf::audio::SoundFlag::Decode));

  sound.set_volume(0.5f);
  sound.set_looping(true);
  sound.start();
  CHECK(sound.is_playing());
  sound.stop();
  CHECK_FALSE(sound.is_playing());
}

PF_TEST_CASE("sound loading failures surface as AudioError", "[audio]") {
  pf::audio::Engine engine({.no_device = true});

  try {
    pf::audio::Sound sound(engine, "pf-missing-sound.wav");
    FAIL("loading a missing file did not throw");
  } catch (const pf::audio::AudioError& error) {
    CHECK(error.result() == MA_DOES_NOT_EXIST);
  }
}
