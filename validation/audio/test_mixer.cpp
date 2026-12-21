#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>

#include <catch2/catch_test_macros.hpp>
#include <miniaudio.h>

#include <PixelForgeValidationHelpers/helpers.hpp>

import PixelForge.audio;

PF_TEST_CASE("mixer renders decoded voices", "[audio]") {
  constexpr pf::audio::DecoderConfig decoder_config{
      .format = ma_format_f32, .channels = 2, .sample_rate = 48000};
  pf::audio::Mixer mixer(decoder_config, 2);
  const auto voice = mixer.acquire_voice(PF_AUDIO_TEST_SOUND_PATH);

  mixer.set_gain(voice, 0.5f);
  mixer.play(voice);
  std::array<float, 512> output{};
  mixer.render(output.data(), 256);

  CHECK(mixer.voice_playing(voice));
  CHECK(std::any_of(
      output.begin(), output.end(), [](float sample) { return sample != 0.0f; }));

  mixer.stop(voice);
  mixer.process_commands();
  CHECK_FALSE(mixer.voice_playing(voice));
}

PF_TEST_CASE("mixer renders multiple voices", "[audio]") {
  constexpr pf::audio::DecoderConfig decoder_config{
      .format = ma_format_f32, .channels = 2, .sample_rate = 48000};
  pf::audio::Mixer mixer(decoder_config, 2);
  const auto first = mixer.acquire_voice(PF_AUDIO_TEST_SOUND_PATH);
  const auto second = mixer.acquire_voice(PF_AUDIO_TEST_SOUND_PATH);

  mixer.play(first);
  mixer.play(second);
  std::array<float, 512> output{};
  mixer.render(output.data(), 256);

  CHECK(mixer.voice_playing(first));
  CHECK(mixer.voice_playing(second));
  CHECK(std::any_of(
      output.begin(), output.end(), [](float sample) { return sample != 0.0f; }));
}

PF_TEST_CASE("failed voice acquisition does not leak a slot", "[audio]") {
  constexpr pf::audio::DecoderConfig decoder_config{
      .format = ma_format_f32, .channels = 2, .sample_rate = 48000};
  pf::audio::Mixer mixer(decoder_config, 2);
  CHECK_THROWS_AS(mixer.acquire_voice("pf-missing-sound.wav"), pf::audio::AudioError);

  for (std::uint32_t index = 0; index < pf::audio::max_voices; ++index) {
    CHECK(mixer.acquire_voice(PF_AUDIO_TEST_SOUND_PATH) == index);
  }
}

PF_TEST_CASE("command ring overflow is reported through poll_error", "[audio]") {
  constexpr pf::audio::DecoderConfig decoder_config{
      .format = ma_format_f32, .channels = 2, .sample_rate = 48000};
  pf::audio::Mixer mixer(decoder_config, 2);
  for (std::size_t index = 0; index < pf::audio::command_capacity + 4U; ++index) {
    mixer.set_gain(0, 0.5f);
  }
  CHECK(mixer.poll_error() == MA_BUSY);
}
