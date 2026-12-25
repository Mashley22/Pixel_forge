#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <tuple>
#include <type_traits>
#include <utility>

#include <catch2/catch_test_macros.hpp>

#include <PixelForge/core/macros.hpp>
#include <PixelForgeValidationHelpers/helpers.hpp>

import PixelForge.audio;
import PixelForge.core;

using pf::RequireFail;

using pf::audio::CPcmFormat;
using pf::audio::dispatch_pcm_format;
using pf::audio::frame_size_in_bytes;
using pf::audio::mix_into;
using pf::audio::mix_into_unclipped;
using pf::audio::PcmFormat;
using pf::audio::PcmFrame;
using pf::audio::supported_pcm_channel_counts;

namespace {

template <PcmFormat::Type TFormat>
constexpr typename CPcmFormat<TFormat, 1U>::sample_type
silence_for() {
  if constexpr (TFormat == PcmFormat::Type::U8) {
    return 128U;
  } else if constexpr (TFormat == PcmFormat::Type::S16) {
    return 0;
  } else if constexpr (TFormat == PcmFormat::Type::S32) {
    return 0;
  } else {
    return 0.0F;
  }
}

template <PcmFormat::Type TFormat>
constexpr typename CPcmFormat<TFormat, 1U>::sample_type
sample_for(std::uint8_t index) {
  if constexpr (TFormat == PcmFormat::Type::U8) {
    return static_cast<std::uint8_t>(128U + index);
  } else if constexpr (TFormat == PcmFormat::Type::S16) {
    return static_cast<std::int16_t>(1000 + index);
  } else if constexpr (TFormat == PcmFormat::Type::S32) {
    return static_cast<std::int32_t>(100000 + index);
  } else {
    return static_cast<float>(index) * 0.25F;
  }
}

template <typename TFrame>
[[nodiscard]] std::span<TFrame>
as_frames(std::span<std::byte> bytes) PF_NOEXCEPT {
  const std::size_t count = bytes.size() / sizeof(TFrame);
#if defined(__cpp_lib_start_lifetime_as) && __cpp_lib_start_lifetime_as >= 202207L
  return {std::start_lifetime_as_array<TFrame>(bytes.data(), count), count};
#else
  return {std::launder(pf::pointer_cast<TFrame*>(bytes.data())), count};
#endif
}

template <PcmFormat::Type TFormat, std::uint32_t TChannels>
void
check_clipped_mix(const PcmFormat& format) {
  using frame_type = PcmFrame<TFormat, TChannels>;
  using sample_type = typename frame_type::sample_type;

  std::array<std::byte, frame_type::size_in_bytes * 2U> dst_bytes{};
  std::array<std::byte, frame_type::size_in_bytes * 2U> src_bytes{};
  const auto dst = as_frames<frame_type>(dst_bytes);
  const auto src = as_frames<frame_type>(src_bytes);

  const sample_type base = silence_for<TFormat>();
  const sample_type expected = sample_for<TFormat>(1);
  for (auto& frame : dst) {
    for (std::uint32_t ch = 0; ch < TChannels; ++ch)
      frame[ch] = base;
  }
  for (auto& frame : src) {
    for (std::uint32_t ch = 0; ch < TChannels; ++ch)
      frame[ch] = expected;
  }

  const std::size_t mixed = dispatch_pcm_format(
      format,
      [](auto, std::span<frame_type> out, std::span<const frame_type> in) {
        return mix_into(out, in, 1.0F);
      },
      dst,
      std::span<const frame_type>(src));
  CHECK(mixed == 2U);
  for (const auto& frame : dst) {
    for (std::uint32_t ch = 0; ch < TChannels; ++ch)
      CHECK(frame[ch] == expected);
  }
}

template <std::uint32_t TChannels>
void
check_unclipped_f32_mix(const PcmFormat& format) {
  using frame_type = PcmFrame<PcmFormat::Type::F32, TChannels>;
  std::array<std::byte, frame_type::size_in_bytes> dst_bytes{};
  std::array<std::byte, frame_type::size_in_bytes> src_bytes{};
  auto dst = as_frames<frame_type>(dst_bytes);
  const auto src = as_frames<frame_type>(src_bytes);
  for (auto& frame : dst) {
    for (std::uint32_t ch = 0; ch < TChannels; ++ch)
      frame[ch] = 0.75F;
  }
  for (auto& frame : src) {
    for (std::uint32_t ch = 0; ch < TChannels; ++ch)
      frame[ch] = 0.75F;
  }

  dispatch_pcm_format(format, [&](auto) {
    mix_into_unclipped(dst, std::span<const frame_type>(src), 1.0F);
  });
  for (const auto& frame : dst) {
    for (std::uint32_t ch = 0; ch < TChannels; ++ch)
      CHECK(frame[ch] == 1.5F);
  }
}

template <std::uint32_t TChannels>
void
check_channel_mix(const PcmFormat& format) {
  check_clipped_mix<PcmFormat::Type::U8, TChannels>(format);
  check_clipped_mix<PcmFormat::Type::S16, TChannels>(format);
  check_clipped_mix<PcmFormat::Type::S32, TChannels>(format);
  check_clipped_mix<PcmFormat::Type::F32, TChannels>(format);
  check_unclipped_f32_mix<TChannels>(format);
}

void
check_channel_case(const PcmFormat& format) {
  switch (format.channels) {
  case 1U:
    check_channel_mix<1U>(format);
    return;
  case 2U:
    check_channel_mix<2U>(format);
    return;
  case 4U:
    check_channel_mix<4U>(format);
    return;
  case 6U:
    check_channel_mix<6U>(format);
    return;
  case 8U:
    check_channel_mix<8U>(format);
    return;
  default:
    FAIL("unexpected supported channel count");
  }
}

} // namespace

PF_TEST_CASE("CPcmFormat describes compile-time PCM layouts", "[audio]") {
  using U8Mono = CPcmFormat<PcmFormat::Type::U8, 1U>;
  using S16Stereo = CPcmFormat<PcmFormat::Type::S16, 2U>;
  using S32Quad = CPcmFormat<PcmFormat::Type::S32, 4U>;
  using F32Surround = CPcmFormat<PcmFormat::Type::F32, 6U>;

  STATIC_REQUIRE(U8Mono::format_type == PcmFormat::Type::U8);
  STATIC_REQUIRE(U8Mono::channel_count == 1U);
  STATIC_REQUIRE(std::is_same_v<U8Mono::sample_type, std::uint8_t>);
  STATIC_REQUIRE(std::is_same_v<U8Mono::frame_type, PcmFrame<PcmFormat::Type::U8, 1U>>);
  STATIC_REQUIRE(U8Mono::frame_type::size_in_bytes ==
                 frame_size_in_bytes(PcmFormat::Type::U8, 1U));

  STATIC_REQUIRE(std::is_same_v<S16Stereo::sample_type, std::int16_t>);
  STATIC_REQUIRE(S16Stereo::frame_type::size_in_bytes ==
                 frame_size_in_bytes(PcmFormat::Type::S16, 2U));
  STATIC_REQUIRE(std::is_same_v<S32Quad::sample_type, std::int32_t>);
  STATIC_REQUIRE(S32Quad::frame_type::size_in_bytes ==
                 frame_size_in_bytes(PcmFormat::Type::S32, 4U));
  STATIC_REQUIRE(std::is_same_v<F32Surround::sample_type, float>);
  STATIC_REQUIRE(F32Surround::frame_type::size_in_bytes ==
                 frame_size_in_bytes(PcmFormat::Type::F32, 6U));

  constexpr PcmFormat runtime = F32Surround::to_runtime(44100U);
  CHECK(runtime.type == PcmFormat::Type::F32);
  CHECK(runtime.channels == 6U);
  CHECK(runtime.sample_rate == 44100U);
  CHECK(U8Mono::to_runtime() == PcmFormat{.type = PcmFormat::Type::U8, .channels = 1U});
  SUCCEED();
}

PF_TEST_CASE("dispatch_pcm_format selects the matching CPcmFormat and forwards arguments",
             "[audio]") {
  constexpr std::array<PcmFormat::Type, 4> types{PcmFormat::Type::U8,
                                                 PcmFormat::Type::S16,
                                                 PcmFormat::Type::S32,
                                                 PcmFormat::Type::F32};
  for (const auto type : types) {
    for (const std::uint32_t channels : supported_pcm_channel_counts) {
      const PcmFormat format{.type = type, .channels = channels};
      const std::uint32_t extra = 7U;
      const auto result = dispatch_pcm_format(
          format,
          [&](auto tag, std::uint32_t value) {
            using tag_type = decltype(tag);
            return std::tuple{static_cast<PcmFormat::Type>(tag_type::format_type),
                              tag_type::channel_count,
                              tag_type::frame_type::size_in_bytes,
                              value};
          },
          extra);
      CHECK(std::get<0>(result) == type);
      CHECK(std::get<1>(result) == channels);
      CHECK(std::get<2>(result) == frame_size_in_bytes(type, channels));
      CHECK(std::get<3>(result) == extra);
    }
  }
}

PF_TEST_CASE("dispatch_pcm_format drives mix_into and mix_into_unclipped", "[audio]") {
  constexpr std::array<PcmFormat::Type, 4> types{PcmFormat::Type::U8,
                                                 PcmFormat::Type::S16,
                                                 PcmFormat::Type::S32,
                                                 PcmFormat::Type::F32};
  for (const auto type : types) {
    for (const std::uint32_t channels : supported_pcm_channel_counts) {
      check_channel_case(PcmFormat{.type = type, .channels = channels});
    }
  }
}

PF_TEST_CASE("dispatch_pcm_format fails on unsupported format types", "[audio]") {
  const auto fail = [](auto) {};
  REQUIRE_PF_REQUIRE_FAIL(dispatch_pcm_format(
      PcmFormat{.type = PcmFormat::Type::Unknown, .channels = 2U}, fail));
  REQUIRE_PF_REQUIRE_FAIL(dispatch_pcm_format(
      PcmFormat{.type = PcmFormat::Type::Count, .channels = 2U}, fail));
  REQUIRE_PF_REQUIRE_FAIL(dispatch_pcm_format(
      PcmFormat{.type = static_cast<PcmFormat::Type>(99), .channels = 2U}, fail));
}

PF_TEST_CASE("dispatch_pcm_format forwards move-only arguments", "[audio]") {
  const PcmFormat format{.type = PcmFormat::Type::F32, .channels = 2U};
  auto sink = std::make_unique<std::uint32_t>(5U);
  const auto result = dispatch_pcm_format(
      format,
      [](auto, std::unique_ptr<std::uint32_t> value) { return *value; },
      std::move(sink));
  CHECK(result == 5U);
  CHECK(sink == nullptr);
}

PF_TEST_CASE("dispatch_pcm_format fails on unsupported channel counts", "[audio]") {
  const auto fail = [](auto) {};
  for (const std::uint32_t channels : {0U, 3U, 5U, 7U, 9U, 32U}) {
    REQUIRE_PF_REQUIRE_FAIL(dispatch_pcm_format(
        PcmFormat{.type = PcmFormat::Type::F32, .channels = channels}, fail));
  }
}
