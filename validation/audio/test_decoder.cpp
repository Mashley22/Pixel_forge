#include <array>
#include <cstdint>

#include <catch2/catch_test_macros.hpp>

#include <PixelForgeValidationHelpers/helpers.hpp>

import PixelForge.audio;

PF_TEST_CASE("decoder reads and seeks PCM frames", "[audio]") {
  pf::audio::Decoder decoder(
      PF_AUDIO_TEST_SOUND_PATH,
      {.format = pf::audio::PcmFormat::F32, .channels = 2, .sample_rate = 48000});

  CHECK(decoder.length_in_pcm_frames() > 0U);

  constexpr std::uint32_t channels = 2;
  std::array<float, 256> frames{};
  std::uint64_t frames_read = 0;
  CHECK(decoder.read_pcm_frames(frames.data(), frames.size() / channels, &frames_read) ==
        pf::audio::MiniaudioResult::Success);
  CHECK(frames_read > 0U);
  CHECK(decoder.cursor_in_pcm_frames() >= frames_read);

  decoder.seek_to_pcm_frame(0);
  CHECK(decoder.cursor_in_pcm_frames() == 0U);
}

PF_TEST_CASE("decoder reports missing files as MiniaudioError", "[audio]") {
  try {
    pf::audio::Decoder decoder(
        "pf-missing-sound.wav",
        {.format = pf::audio::PcmFormat::F32, .channels = 2, .sample_rate = 48000});
    FAIL("loading a missing file did not throw");
  } catch (const pf::audio::MiniaudioError& error) {
    CHECK(error.result() == pf::audio::MiniaudioResult::DoesNotExist);
  }
}
