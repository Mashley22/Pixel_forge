#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <type_traits>

#include <catch2/catch_test_macros.hpp>
#include <miniaudio.h>

#include <PixelForgeValidationHelpers/helpers.hpp>

import PixelForge.audio;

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
  STATIC_REQUIRE(
      std::is_same_v<pcm_sample_t<PcmFormat::Type::S24>, std::array<std::uint8_t, 3>>);
  STATIC_REQUIRE(std::is_same_v<pcm_sample_t<PcmFormat::Type::S32>, std::int32_t>);
  STATIC_REQUIRE(std::is_same_v<pcm_sample_t<PcmFormat::Type::F32>, float>);
  STATIC_REQUIRE(std::is_same_v<PcmSampleType<PcmFormat::Type::F32>::type, float>);
  SUCCEED();
}

PF_TEST_CASE("sample and frame byte sizes match miniaudio", "[audio]") {
  using pf::audio::frame_size_in_bytes;
  using pf::audio::PcmFormat;
  using pf::audio::sample_size_in_bytes;
  using pf::audio::to_native;

  for (const auto type : {PcmFormat::Type::U8,
                          PcmFormat::Type::S16,
                          PcmFormat::Type::S24,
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

  PcmFrame<PcmFormat::Type::S24, 2> s24{};
  s24[0] = {0x01U, 0x02U, 0x03U};
  CHECK(s24.samples.size() == 2U);
  CHECK(s24[0] == std::array<std::uint8_t, 3>{0x01U, 0x02U, 0x03U});
  STATIC_REQUIRE(sizeof(s24) == 6U);

  PcmFrame<PcmFormat::Type::S32, 1> s32{};
  s32[0] = -100000;
  CHECK(s32[0] == -100000);
  SUCCEED();
}

template <typename TSample>
constexpr TSample
make_sample(std::size_t index) {
  if constexpr (std::is_same_v<TSample, std::array<std::uint8_t, 3>>) {
    return {static_cast<std::uint8_t>(index),
            static_cast<std::uint8_t>(index + 1U),
            static_cast<std::uint8_t>(index + 2U)};
  } else if constexpr (std::is_same_v<TSample, float>) {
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
  check_frame_array_layout<PcmFormat::Type::S24, 2, 3>();
  check_frame_array_layout<PcmFormat::Type::S32, 3, 4>();
  check_frame_array_layout<PcmFormat::Type::F32, 2, 8>();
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
