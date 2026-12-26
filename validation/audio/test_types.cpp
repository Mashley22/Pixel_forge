#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <string_view>
#include <type_traits>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <miniaudio.h>

#include <PixelForgeValidationHelpers/helpers.hpp>

import PixelForge.audio;
import PixelForge.core;

using pf::Buffer;
using pf::BufferView;
using pf::RequireFail;

PF_TEST_CASE("succeeded only accepts MA_SUCCESS", "[audio]") {
  CHECK(pf::audio::succeeded(MA_SUCCESS));
  CHECK_FALSE(pf::audio::succeeded(MA_INVALID_ARGS));
  CHECK_FALSE(pf::audio::succeeded(MA_NO_DEVICE));
}

PF_TEST_CASE("vendored formats and backends map to native enums", "[audio]") {
  CHECK(pf::audio::to_native(pf::audio::PcmFormat::Type::F32) == ma_format_f32);
  CHECK(pf::audio::to_native(pf::audio::PcmFormat::Type::S16) == ma_format_s16);
  CHECK(pf::audio::from_native(ma_format_u8) == pf::audio::PcmFormat::Type::U8);
  CHECK(pf::audio::to_native(pf::audio::Backend::Null) == ma_backend_null);
  CHECK(pf::audio::to_native(pf::audio::Backend::Alsa) == ma_backend_alsa);
  CHECK(pf::audio::from_native(ma_backend_wasapi) == pf::audio::Backend::Wasapi);
}

PF_TEST_CASE("PcmFormat carries type, channels and sample rate", "[audio]") {
  constexpr pf::audio::PcmFormat default_format{};
  CHECK(default_format.type == pf::audio::PcmFormat::Type::F32);
  CHECK(default_format.channels == 2U);
  CHECK(default_format.sample_rate == 48000U);
  CHECK(default_format.sample_rate == pf::audio::PcmFormat::default_sample_rate);

  constexpr pf::audio::PcmFormat format{
      .type = pf::audio::PcmFormat::Type::S16, .channels = 1, .sample_rate = 44100};
  CHECK(pf::audio::to_native(format) == ma_format_s16);
}

PF_TEST_CASE("pcm_sample_t maps formats to native storage types", "[audio]") {
  using pf::audio::pcm_sample_t;
  using pf::audio::PcmFormat;
  using pf::audio::PcmSampleType;

  STATIC_REQUIRE(std::is_same_v<pcm_sample_t<PcmFormat::Type::U8>, std::uint8_t>);
  STATIC_REQUIRE(std::is_same_v<pcm_sample_t<PcmFormat::Type::S16>, std::int16_t>);
  STATIC_REQUIRE(std::is_same_v<pcm_sample_t<PcmFormat::Type::S32>, std::int32_t>);
  STATIC_REQUIRE(std::is_same_v<pcm_sample_t<PcmFormat::Type::F32>, float>);
  STATIC_REQUIRE(std::is_same_v<PcmSampleType<PcmFormat::Type::F32>::type, float>);
  SUCCEED();
}

PF_TEST_CASE("frames_to_milliseconds converts PCM frames to duration", "[audio]") {
  using pf::audio::frames_to_milliseconds;

  STATIC_REQUIRE(frames_to_milliseconds(480U, 48000U) == 10.0);
  STATIC_REQUIRE(frames_to_milliseconds(0U, 48000U) == 0.0);
  CHECK(frames_to_milliseconds(1024U, 48000U) == Catch::Approx(21.333333).margin(1e-6));
  REQUIRE_PF_REQUIRE_FAIL(frames_to_milliseconds(480U, 0U));
}

PF_TEST_CASE("sample and frame byte sizes match miniaudio", "[audio]") {
  using pf::audio::frame_size_in_bytes;
  using pf::audio::PcmFormat;
  using pf::audio::sample_size_in_bytes;
  using pf::audio::to_native;

  for (const auto type : {PcmFormat::Type::U8,
                          PcmFormat::Type::S16,
                          PcmFormat::Type::S32,
                          PcmFormat::Type::F32,
                          PcmFormat::Type::Unknown}) {
    CHECK(sample_size_in_bytes(type) == ma_get_bytes_per_sample(to_native(type)));
    CHECK(frame_size_in_bytes(type, 2) == ma_get_bytes_per_frame(to_native(type), 2));
    CHECK(frame_size_in_bytes(type, 6) == 6U * sample_size_in_bytes(type));
  }
  CHECK(sample_size_in_bytes(PcmFormat::Type::Count) == 0U);
  CHECK(frame_size_in_bytes(PcmFormat::Type::Count, 2) == 0U);
}

PF_TEST_CASE("PcmFrame stores one sample per channel with raw PCM layout", "[audio]") {
  using pf::audio::PcmFormat;
  using pf::audio::PcmFrame;

  using StereoFrame = PcmFrame<PcmFormat::Type::F32, 2>;
  STATIC_REQUIRE(StereoFrame::format_type == PcmFormat::Type::F32);
  STATIC_REQUIRE(StereoFrame::channel_count == 2U);
  STATIC_REQUIRE(StereoFrame::size_in_bytes == 8U);
  STATIC_REQUIRE(sizeof(StereoFrame) == 8U);
  STATIC_REQUIRE(std::is_trivially_copyable_v<StereoFrame>);
  STATIC_REQUIRE(std::is_standard_layout_v<StereoFrame>);

  constexpr StereoFrame silent{};
  STATIC_REQUIRE(silent[0] == 0.0F);
  STATIC_REQUIRE(silent[1] == 0.0F);

  StereoFrame frame{};
  frame[0] = -0.5F;
  frame[1] = 0.25F;
  CHECK(frame.samples == std::array<float, 2>{-0.5F, 0.25F});
  CHECK(frame != silent);

  const StereoFrame copy = frame;
  CHECK(copy[0] == -0.5F);
  CHECK(copy[1] == 0.25F);
  CHECK(copy == frame);
}

PF_TEST_CASE("PcmFrame supports every sample format", "[audio]") {
  using pf::audio::PcmFormat;
  using pf::audio::PcmFrame;

  PcmFrame<PcmFormat::Type::U8, 1> u8{};
  u8[0] = 128U;
  CHECK(u8[0] == 128U);

  PcmFrame<PcmFormat::Type::S16, 2> s16{};
  s16[1] = -1234;
  CHECK(s16[1] == -1234);

  PcmFrame<PcmFormat::Type::S32, 1> s32{};
  s32[0] = -100000;
  CHECK(s32[0] == -100000);
  SUCCEED();
}

template <typename TSample>
constexpr TSample
make_sample(std::size_t index) {
  if constexpr (std::is_same_v<TSample, float>) {
    return static_cast<float>(index) * 0.25F;
  } else {
    return static_cast<TSample>(index + 1U);
  }
}

template <pf::audio::PcmFormat::Type TFormat,
          std::uint32_t TChannels,
          std::size_t TFrameCount>
void
check_frame_array_layout() {
  using pf::audio::frame_size_in_bytes;
  using pf::audio::PcmFrame;
  using pf::audio::sample_size_in_bytes;

  using Frame = PcmFrame<TFormat, TChannels>;
  using Sample = typename Frame::sample_type;
  constexpr std::size_t sample_count = TFrameCount * TChannels;

  STATIC_REQUIRE(sizeof(Frame) == Frame::size_in_bytes);
  STATIC_REQUIRE(Frame::size_in_bytes == frame_size_in_bytes(TFormat, TChannels));
  STATIC_REQUIRE(sizeof(std::array<Frame, TFrameCount>) ==
                 sample_count * sample_size_in_bytes(TFormat));
  STATIC_REQUIRE(alignof(Frame) == alignof(Sample));
  STATIC_REQUIRE(alignof(std::array<Frame, TFrameCount>) == alignof(Sample));

  std::array<Frame, TFrameCount> frames{};
  std::array<Sample, sample_count> flat{};
  for (std::size_t i = 0; i < sample_count; ++i) {
    const Sample value = make_sample<Sample>(i);
    flat[i] = value;
    frames[i / TChannels][static_cast<std::uint32_t>(i % TChannels)] = value;
  }

  const auto frame_bytes = std::as_bytes(std::span{frames});
  const auto flat_bytes = std::as_bytes(std::span{flat});
  REQUIRE(frame_bytes.size() == flat_bytes.size());
  CHECK(std::equal(frame_bytes.begin(), frame_bytes.end(), flat_bytes.begin()));
  for (std::size_t i = 1; i < TFrameCount; ++i) {
    const auto delta = reinterpret_cast<const std::byte*>(&frames[i]) -
                       reinterpret_cast<const std::byte*>(&frames[0]);
    CHECK(delta == static_cast<std::ptrdiff_t>(i * Frame::size_in_bytes));
  }
}

PF_TEST_CASE("arrays of PcmFrame match flat arrays of the underlying sample type",
             "[audio]") {
  using pf::audio::PcmFormat;

  check_frame_array_layout<PcmFormat::Type::U8, 1, 5>();
  check_frame_array_layout<PcmFormat::Type::S16, 2, 4>();
  check_frame_array_layout<PcmFormat::Type::S32, 3, 4>();
  check_frame_array_layout<PcmFormat::Type::F32, 2, 8>();
}

template <pf::audio::PcmFormat::Type TFormat, std::uint32_t TChannels>
void
check_voice_frame_span() {
  using pf::audio::PcmFrame;
  using pf::audio::Voice;

  using Frame = PcmFrame<TFormat, TChannels>;
  using Sample = typename Frame::sample_type;

  alignas(64) std::array<std::byte, 5U * Frame::size_in_bytes> storage{};
  Voice voice{.data = storage.data(), .frame_count = 3U};

  auto frames = voice.frame_span<TFormat, TChannels>();
  STATIC_REQUIRE(std::is_same_v<decltype(frames), std::span<Frame>>);
  REQUIRE(frames.size() == 3U);
  for (std::size_t i = 0; i < frames.size(); ++i) {
    for (std::uint32_t ch = 0; ch < TChannels; ++ch) {
      frames[i][ch] = make_sample<Sample>(i * TChannels + ch);
    }
  }
  for (std::size_t i = 0; i < frames.size(); ++i) {
    for (std::uint32_t ch = 0; ch < TChannels; ++ch) {
      CHECK(frames[i][ch] == make_sample<Sample>(i * TChannels + ch));
    }
  }
}

PF_TEST_CASE("Voice frame_span exposes frame_count typed frames", "[audio][Voice]") {
  using pf::audio::PcmFormat;
  using pf::audio::PcmFrame;
  using pf::audio::Voice;

  using Frame = PcmFrame<PcmFormat::Type::F32, 2>;
  alignas(64) std::array<std::byte, 8U * Frame::size_in_bytes> storage{};
  Voice voice{.data = storage.data(), .frame_count = 3U};

  auto frames = voice.frame_span<PcmFormat::Type::F32, 2>();
  STATIC_REQUIRE(std::is_same_v<decltype(frames), std::span<Frame>>);
  REQUIRE(frames.size() == 3U);
  for (std::size_t i = 0; i < frames.size(); ++i) {
    frames[i][0] = static_cast<float>(i) + 0.25F;
    frames[i][1] = -static_cast<float>(i);
  }

  const Voice& const_voice = voice;
  auto const_frames = const_voice.frame_span<PcmFormat::Type::F32, 2>();
  STATIC_REQUIRE(std::is_same_v<decltype(const_frames), std::span<const Frame>>);
  REQUIRE(const_frames.size() == 3U);
  for (std::size_t i = 0; i < const_frames.size(); ++i) {
    CHECK(const_frames[i][0] == static_cast<float>(i) + 0.25F);
    CHECK(const_frames[i][1] == -static_cast<float>(i));
  }

  const Buffer expected = Buffer::from(storage.data(), 3U * Frame::size_in_bytes);
  const Buffer frame_bytes = Buffer::from_type(frames);
  const BufferView actual = frame_bytes;
  REQUIRE(expected.size == actual.size);
  CHECK(std::equal(expected.data, expected.data + expected.size, actual.data));
}

PF_TEST_CASE("Voice frame_span handles every sample format and channel count",
             "[audio][Voice]") {
  using pf::audio::PcmFormat;

  check_voice_frame_span<PcmFormat::Type::U8, 1>();
  check_voice_frame_span<PcmFormat::Type::S16, 2>();
  check_voice_frame_span<PcmFormat::Type::S32, 3>();
  check_voice_frame_span<PcmFormat::Type::F32, 4>();
}

PF_TEST_CASE("Voice frame_span rejects null, misaligned and oversized inputs",
             "[audio][Voice]") {
  using pf::audio::PcmFormat;
  using pf::audio::PcmFrame;
  using pf::audio::Voice;

  using Frame = PcmFrame<PcmFormat::Type::F32, 2>;
  alignas(64) std::array<std::byte, 4U * Frame::size_in_bytes> storage{};

  Voice null_voice{.data = nullptr, .frame_count = 1U};
  REQUIRE_PF_REQUIRE_FAIL((null_voice.frame_span<PcmFormat::Type::F32, 2>()));
  const Voice& const_null_voice = null_voice;
  REQUIRE_PF_REQUIRE_FAIL((const_null_voice.frame_span<PcmFormat::Type::F32, 2>()));

  Voice misaligned{.data = storage.data() + 1U, .frame_count = 1U};
  REQUIRE_PF_REQUIRE_FAIL((misaligned.frame_span<PcmFormat::Type::F32, 2>()));

  Voice oversized{.data = storage.data(),
                  .frame_count = std::numeric_limits<std::uint64_t>::max()};
  REQUIRE_PF_REQUIRE_FAIL((oversized.frame_span<PcmFormat::Type::F32, 2>()));

  Voice empty{.data = storage.data(), .frame_count = 0U};
  CHECK(empty.frame_span<PcmFormat::Type::F32, 2>().empty());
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
