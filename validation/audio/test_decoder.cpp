#include <array>
#include <cstdint>
#include <fstream>
#include <iterator>
#include <span>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <miniaudio.h>

#include <PixelForgeValidationHelpers/helpers.hpp>

import PixelForge.audio;

using Frame = pf::audio::PcmFrame<pf::audio::PcmFormat::Type::F32, 2>;

PF_TEST_CASE("decoder reads and seeks PCM frames", "[audio]") {
  pf::audio::Decoder decoder(
      PF_AUDIO_TEST_SOUND_PATH,
      {.type = pf::audio::PcmFormat::Type::F32, .channels = 2, .sample_rate = 48000});

  CHECK(decoder.length_in_pcm_frames() > 0U);
  CHECK(decoder.format().type == pf::audio::PcmFormat::Type::F32);

  std::array<Frame, 128> frames{};
  const auto read = decoder.read_pcm_frames(std::span{frames});
  REQUIRE(read.has_value());
  CHECK(*read > 0U);
  CHECK(decoder.cursor_in_pcm_frames() >= *read);

  decoder.seek_to_pcm_frame(0);
  CHECK(decoder.cursor_in_pcm_frames() == 0U);
}

PF_TEST_CASE("decoder read_pcm_frames reports errors as std::expected", "[audio]") {
  pf::audio::Decoder decoder(
      PF_AUDIO_TEST_SOUND_PATH,
      {.type = pf::audio::PcmFormat::Type::F32, .channels = 2, .sample_rate = 48000});

  std::array<Frame, 128> frames{};

  const auto invalid = decoder.read_pcm_frames(std::span<Frame>{});
  CHECK_FALSE(invalid.has_value());
  CHECK(invalid.error() == MA_INVALID_ARGS);

  std::uint64_t total_read = 0;
  const std::uint64_t length = decoder.length_in_pcm_frames();
  while (total_read < length) {
    const auto read = decoder.read_pcm_frames(std::span{frames});
    REQUIRE(read.has_value());
    REQUIRE(*read > 0U);
    total_read += *read;
  }

  const auto at_end = decoder.read_pcm_frames(std::span{frames});
  CHECK_FALSE(at_end.has_value());
  CHECK(at_end.error() == MA_AT_END);
}

PF_TEST_CASE("decoder rejects frames with a mismatched format or channel count",
             "[audio]") {
  pf::audio::Decoder decoder(
      PF_AUDIO_TEST_SOUND_PATH,
      {.type = pf::audio::PcmFormat::Type::F32, .channels = 2, .sample_rate = 48000});

  std::array<Frame, 16> frames{};
  REQUIRE(decoder.read_pcm_frames(std::span{frames}).has_value());
  decoder.seek_to_pcm_frame(0);

  std::array<pf::audio::PcmFrame<pf::audio::PcmFormat::Type::S16, 2>, 16> s16_frames{};
  const auto wrong_format = decoder.read_pcm_frames(std::span{s16_frames});
  CHECK_FALSE(wrong_format.has_value());
  CHECK(wrong_format.error() == MA_INVALID_ARGS);

  std::array<pf::audio::PcmFrame<pf::audio::PcmFormat::Type::F32, 1>, 16> mono_frames{};
  const auto wrong_channels = decoder.read_pcm_frames(std::span{mono_frames});
  CHECK_FALSE(wrong_channels.has_value());
  CHECK(wrong_channels.error() == MA_INVALID_ARGS);
  CHECK(decoder.cursor_in_pcm_frames() == 0U);
}

PF_TEST_CASE("decoder resolves an unspecified output format for typed reads", "[audio]") {
  pf::audio::Decoder decoder(
      PF_AUDIO_TEST_SOUND_PATH,
      {.type = pf::audio::PcmFormat::Type::Unknown, .channels = 0, .sample_rate = 0});

  CHECK(decoder.format().type == pf::audio::PcmFormat::Type::U8);
  CHECK(decoder.format().channels == 1U);
  CHECK(decoder.format().sample_rate == 8000U);

  using NativeFrame = pf::audio::PcmFrame<pf::audio::PcmFormat::Type::U8, 1>;
  std::array<NativeFrame, 8> frames{};
  const auto read = decoder.read_pcm_frames(std::span<NativeFrame>(frames.data(), 8));
  REQUIRE(read.has_value());
  CHECK(*read == 8U);
  CHECK(frames[0][0] == 128U);
  CHECK(frames[1][0] == 161U);
  CHECK(frames[7][0] == 194U);
}

PF_TEST_CASE("decoder stores its configured format read-only", "[audio]") {
  const pf::audio::PcmFormat config{
      .type = pf::audio::PcmFormat::Type::S16, .channels = 2, .sample_rate = 48000};

  pf::audio::Decoder file_decoder(PF_AUDIO_TEST_SOUND_PATH, config);
  CHECK(file_decoder.format() == config);

  std::ifstream file(PF_AUDIO_TEST_SOUND_PATH, std::ios::binary);
  REQUIRE(file.is_open());
  const std::vector<char> bytes{std::istreambuf_iterator<char>(file),
                                std::istreambuf_iterator<char>()};
  pf::audio::Decoder memory_decoder(bytes.data(), bytes.size(), config);
  CHECK(memory_decoder.format() == config);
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
