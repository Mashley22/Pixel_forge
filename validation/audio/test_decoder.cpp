#include <array>
#include <cstdint>

#include <catch2/catch_test_macros.hpp>
#include <miniaudio.h>

#include <PixelForgeValidationHelpers/helpers.hpp>

import PixelForge.audio;

PF_TEST_CASE("decoder reads and seeks PCM frames", "[audio]") {
  pf::audio::Decoder decoder(
      PF_AUDIO_TEST_SOUND_PATH,
      {.type = pf::audio::PcmFormat::Type::F32, .channels = 2, .sample_rate = 48000});

  CHECK(decoder.length_in_pcm_frames() > 0U);
  CHECK(decoder.native_handle()->outputFormat == ma_format_f32);
  CHECK(decoder.native_handle()->outputChannels == 2U);
  CHECK(decoder.native_handle()->outputSampleRate == 48000U);

  constexpr std::uint32_t channels = 2;
  std::array<float, 256> frames{};
  std::uint64_t frames_read = 0;
  CHECK(decoder.read_pcm_frames(frames.data(), frames.size() / channels, &frames_read) ==
        MA_SUCCESS);
  CHECK(frames_read > 0U);
  CHECK(decoder.cursor_in_pcm_frames() >= frames_read);

  decoder.seek_to_pcm_frame(0);
  CHECK(decoder.cursor_in_pcm_frames() == 0U);
}

PF_TEST_CASE("decoder applies the requested PcmFormat", "[audio]") {
  pf::audio::Decoder decoder(
      PF_AUDIO_TEST_SOUND_PATH,
      {.type = pf::audio::PcmFormat::Type::S16, .channels = 1, .sample_rate = 44100});

  CHECK(decoder.native_handle()->outputFormat == ma_format_s16);
  CHECK(decoder.native_handle()->outputChannels == 1U);
  CHECK(decoder.native_handle()->outputSampleRate == 44100U);

  std::array<std::int16_t, 128> frames{};
  std::uint64_t frames_read = 0;
  CHECK(decoder.read_pcm_frames(frames.data(), frames.size(), &frames_read) ==
        MA_SUCCESS);
  CHECK(frames_read > 0U);

  pf::audio::Decoder default_decoder(PF_AUDIO_TEST_SOUND_PATH);
  CHECK(default_decoder.native_handle()->outputFormat == ma_format_f32);
  CHECK(default_decoder.native_handle()->outputChannels == 2U);
  CHECK(default_decoder.native_handle()->outputSampleRate == 48000U);
}

PF_TEST_CASE("decoder reports missing files as MiniaudioError", "[audio]") {
  try {
    pf::audio::Decoder decoder(
        "pf-missing-sound.wav",
        {.type = pf::audio::PcmFormat::Type::F32, .channels = 2, .sample_rate = 48000});
    FAIL("loading a missing file did not throw");
  } catch (const pf::audio::MiniaudioError& error) {
    CHECK(error.result() == MA_DOES_NOT_EXIST);
  }
}
