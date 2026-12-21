#include <array>
#include <cstdint>

#include <catch2/catch_test_macros.hpp>
#include <miniaudio.h>

#include <PixelForgeValidationHelpers/helpers.hpp>

import PixelForge.audio;

PF_TEST_CASE("decoder reads and seeks PCM frames", "[audio]") {
  pf::audio::Decoder decoder(
      PF_AUDIO_TEST_SOUND_PATH,
      {.format = ma_format_f32, .channels = 2, .sample_rate = 48000});

  CHECK(decoder.length_in_pcm_frames() > 0U);

  constexpr std::uint32_t channels = 2;
  std::array<float, 256> frames{};
  ma_uint64 frames_read = 0;
  CHECK(decoder.read_pcm_frames(frames.data(), frames.size() / channels, &frames_read) ==
        MA_SUCCESS);
  CHECK(frames_read > 0U);
  CHECK(decoder.cursor_in_pcm_frames() >= frames_read);

  decoder.seek_to_pcm_frame(0);
  CHECK(decoder.cursor_in_pcm_frames() == 0U);
}

PF_TEST_CASE("decoder reports missing files as AudioError", "[audio]") {
  try {
    pf::audio::Decoder decoder(
        "pf-missing-sound.wav",
        {.format = ma_format_f32, .channels = 2, .sample_rate = 48000});
    FAIL("loading a missing file did not throw");
  } catch (const pf::audio::AudioError& error) {
    CHECK(error.result() == MA_DOES_NOT_EXIST);
  }
}
