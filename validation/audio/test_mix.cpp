#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>

#include <catch2/catch_test_macros.hpp>

#include <PixelForgeValidationHelpers/helpers.hpp>

import PixelForge.audio;

using pf::audio::PcmFormat;
using pf::audio::PcmFrame;

PF_TEST_CASE("mixing F32 frames sums channels and clips to [-1, 1]", "[audio]") {
  using Frame = PcmFrame<PcmFormat::Type::F32, 2>;
  Frame dst{0.5F, -0.25F};
  const Frame src{0.75F, -0.5F};
  pf::audio::mix_into(dst, src);
  CHECK(dst[0] == 1.0F);
  CHECK(dst[1] == -0.75F);
}

PF_TEST_CASE("mixing applies gain to the source before accumulating", "[audio]") {
  using Frame = PcmFrame<PcmFormat::Type::F32, 2>;
  Frame dst{0.25F, -0.25F};
  const Frame src{1.0F, -1.0F};
  pf::audio::mix_into(dst, src, 0.5F);
  CHECK(dst[0] == 0.75F);
  CHECK(dst[1] == -0.75F);

  pf::audio::apply_gain(dst, 2.0F);
  CHECK(dst[0] == 1.0F);
  CHECK(dst[1] == -1.0F);

  Frame raw{1.5F, -1.5F};
  pf::audio::clip(raw);
  CHECK(raw[0] == 1.0F);
  CHECK(raw[1] == -1.0F);
}

PF_TEST_CASE("mixing U8 frames uses 128 as silence", "[audio]") {
  using Frame = PcmFrame<PcmFormat::Type::U8, 2>;
  Frame dst{128U, 255U};
  const Frame src{128U, 255U};
  pf::audio::mix_into(dst, src);
  CHECK(dst[0] == 128U);
  CHECK(dst[1] == 255U);

  Frame offset{128U, 0U};
  pf::audio::mix_into(offset, Frame{10U, 128U});
  CHECK(offset[0] == 10U);
  CHECK(offset[1] == 0U);
}

PF_TEST_CASE("mixing integer frames accumulates widely and clamps", "[audio]") {
  using S16Frame = PcmFrame<PcmFormat::Type::S16, 2>;
  S16Frame s16{1000, -32768};
  pf::audio::mix_into(s16, S16Frame{2000, -32768});
  CHECK(s16[0] == 3000);
  CHECK(s16[1] == -32768);

  using S32Frame = PcmFrame<PcmFormat::Type::S32, 1>;
  constexpr auto max32 = std::numeric_limits<std::int32_t>::max();
  constexpr auto min32 = std::numeric_limits<std::int32_t>::min();
  S32Frame s32{max32};
  pf::audio::mix_into(s32, S32Frame{max32});
  CHECK(s32[0] == max32);
  pf::audio::mix_into(s32, S32Frame{min32}, 2.0F);
  CHECK(s32[0] == min32);
}

PF_TEST_CASE("span mix_into mixes the overlapping prefix and returns its length",
             "[audio]") {
  using Frame = PcmFrame<PcmFormat::Type::F32, 2>;
  std::array<Frame, 4> dst{};
  const std::array<Frame, 2> src{Frame{0.25F, -0.5F}, Frame{-1.0F, 0.5F}};
  const std::size_t mixed =
      pf::audio::mix_into(std::span{dst}, std::span<const Frame>{src});
  CHECK(mixed == 2U);
  CHECK(dst[0][0] == 0.25F);
  CHECK(dst[0][1] == -0.5F);
  CHECK(dst[1][0] == -1.0F);
  CHECK(dst[1][1] == 0.5F);
  CHECK(dst[2][0] == 0.0F);
  CHECK(dst[3][0] == 0.0F);

  std::span<Frame> dynamic_dst{dst.data(), 3};
  const auto mixed_gained =
      pf::audio::mix_into(dynamic_dst, std::span<const Frame>{src}, 0.5F);
  CHECK(mixed_gained == 2U);
  CHECK(dst[0][0] == 0.375F);
  CHECK(dst[1][0] == -1.0F);

  std::array<Frame, 1> short_dst{};
  const auto clipped_count =
      pf::audio::mix_into(std::span{short_dst}, std::span<const Frame>{src});
  CHECK(clipped_count == 1U);
  CHECK(short_dst[0][0] == 0.25F);
}

PF_TEST_CASE("unclipped mix_into preserves out-of-range F32 sums", "[audio]") {
  using Frame = PcmFrame<PcmFormat::Type::F32, 2>;
  Frame dst{0.5F, -0.25F};
  const Frame src{0.75F, -1.0F};
  pf::audio::mix_into_unclipped(dst, src);
  CHECK(dst[0] == 1.25F);
  CHECK(dst[1] == -1.25F);

  pf::audio::mix_into_unclipped(dst, src, 2.0F);
  CHECK(dst[0] == 2.75F);
  CHECK(dst[1] == -3.25F);

  pf::audio::clip(dst);
  CHECK(dst[0] == 1.0F);
  CHECK(dst[1] == -1.0F);
}

PF_TEST_CASE("unclipped span mix_into mixes the overlapping prefix", "[audio]") {
  using Frame = PcmFrame<PcmFormat::Type::F32, 2>;
  std::array<Frame, 4> dst{};
  const std::array<Frame, 3> src{
      Frame{0.75F, -0.5F}, Frame{-1.0F, 1.0F}, Frame{2.0F, -2.0F}};
  const std::size_t mixed =
      pf::audio::mix_into_unclipped(std::span{dst}, std::span<const Frame>{src}, 0.5F);
  CHECK(mixed == 3U);
  CHECK(dst[0][0] == 0.375F);
  CHECK(dst[0][1] == -0.25F);
  CHECK(dst[1][0] == -0.5F);
  CHECK(dst[1][1] == 0.5F);
  CHECK(dst[2][0] == 1.0F);
  CHECK(dst[2][1] == -1.0F);
  CHECK(dst[3][0] == 0.0F);

  std::span<Frame> dynamic_dst{dst.data(), 2};
  const std::size_t dynamic_mixed =
      pf::audio::mix_into_unclipped(dynamic_dst, std::span<const Frame>{src});
  CHECK(dynamic_mixed == 2U);
  CHECK(dst[0][0] == 1.125F);
  CHECK(dst[1][0] == -1.5F);
  CHECK(dst[2][0] == 1.0F);

  CHECK(pf::audio::mix_into_unclipped(std::span<Frame>{}, std::span<const Frame>{src}) ==
        0U);
  CHECK(pf::audio::mix_into_unclipped(std::span{dst}, std::span<const Frame>{}) == 0U);
}

PF_TEST_CASE("unclipped mix_into does not sanitize non-finite values", "[audio]") {
  using Frame = PcmFrame<PcmFormat::Type::F32, 1>;
  constexpr float inf = std::numeric_limits<float>::infinity();
  constexpr float nan = std::numeric_limits<float>::quiet_NaN();

  Frame dst{0.5F};
  pf::audio::mix_into_unclipped(dst, Frame{1.0F}, inf);
  CHECK(std::isinf(dst[0]));

  Frame other{0.5F};
  pf::audio::mix_into_unclipped(other, Frame{1.0F}, nan);
  CHECK(std::isnan(other[0]));
}

PF_TEST_CASE("U8 gain rounds symmetrically around silence", "[audio]") {
  using Frame = PcmFrame<PcmFormat::Type::U8, 2>;
  Frame quiet{127U, 129U};
  pf::audio::apply_gain(quiet, 0.5F);
  CHECK(quiet[0] == 128U);
  CHECK(quiet[1] == 129U);
}

PF_TEST_CASE("non-finite gains produce silence without undefined conversions",
             "[audio]") {
  constexpr float nan = std::numeric_limits<float>::quiet_NaN();
  constexpr float inf = std::numeric_limits<float>::infinity();

  PcmFrame<PcmFormat::Type::F32, 1> f32{0.5F};
  pf::audio::apply_gain(f32, nan);
  CHECK(f32[0] == 0.0F);

  PcmFrame<PcmFormat::Type::U8, 1> u8{200U};
  pf::audio::apply_gain(u8, inf);
  CHECK(u8[0] == 128U);

  PcmFrame<PcmFormat::Type::S16, 1> s16{1000};
  pf::audio::apply_gain(s16, nan);
  CHECK(s16[0] == 0);

  PcmFrame<PcmFormat::Type::S32, 1> s32{-1000};
  pf::audio::mix_into(s32, PcmFrame<PcmFormat::Type::S32, 1>{1000}, inf);
  CHECK(s32[0] == 0);
}

constexpr PcmFrame<PcmFormat::Type::F32, 2>
constexpr_mix() {
  using Frame = PcmFrame<PcmFormat::Type::F32, 2>;
  Frame dst{0.25F, -0.25F};
  pf::audio::mix_into(dst, Frame{0.5F, -0.5F}, 0.5F);
  pf::audio::apply_gain(dst, 2.0F);
  pf::audio::clip(dst);
  return dst;
}

constexpr PcmFrame<PcmFormat::Type::F32, 2>
constexpr_unclipped_mix() {
  using Frame = PcmFrame<PcmFormat::Type::F32, 2>;
  Frame dst{0.5F, -0.25F};
  pf::audio::mix_into_unclipped(dst, Frame{1.0F, -1.0F}, 2.0F);
  return dst;
}

PF_TEST_CASE("mix helpers are usable in constant expressions", "[audio]") {
  constexpr auto frame = constexpr_mix();
  STATIC_REQUIRE(frame[0] == 1.0F);
  STATIC_REQUIRE(frame[1] == -1.0F);

  constexpr auto unclipped = constexpr_unclipped_mix();
  STATIC_REQUIRE(unclipped[0] == 2.5F);
  STATIC_REQUIRE(unclipped[1] == -2.25F);
}

template <typename TDst, typename TSrc>
concept MixableFrames_c =
    requires(TDst& dst, const TSrc& src) { pf::audio::mix_into(dst, src); };

template <typename TDst, typename TSrc>
concept UnclippedMixableFrames_c =
    requires(TDst& dst, const TSrc& src) { pf::audio::mix_into_unclipped(dst, src); };

template <typename TDst, typename TSrc>
concept UnclippedMixableSpans_c =
    requires(TDst dst, TSrc src) { pf::audio::mix_into_unclipped(dst, src); };

PF_TEST_CASE("mix helpers require identical frame formats and channel counts",
             "[audio]") {
  using StereoF32 = PcmFrame<PcmFormat::Type::F32, 2>;
  using StereoS16 = PcmFrame<PcmFormat::Type::S16, 2>;
  using StereoU8 = PcmFrame<PcmFormat::Type::U8, 2>;
  using StereoS32 = PcmFrame<PcmFormat::Type::S32, 2>;
  using MonoF32 = PcmFrame<PcmFormat::Type::F32, 1>;

  STATIC_REQUIRE(MixableFrames_c<StereoF32, StereoF32>);
  STATIC_REQUIRE(!MixableFrames_c<StereoF32, StereoS16>);
  STATIC_REQUIRE(!MixableFrames_c<StereoF32, MonoF32>);

  STATIC_REQUIRE(UnclippedMixableFrames_c<StereoF32, StereoF32>);
  STATIC_REQUIRE(UnclippedMixableFrames_c<MonoF32, MonoF32>);
  STATIC_REQUIRE(!UnclippedMixableFrames_c<StereoF32, StereoS16>);
  STATIC_REQUIRE(!UnclippedMixableFrames_c<StereoF32, MonoF32>);
  STATIC_REQUIRE(!UnclippedMixableFrames_c<StereoS16, StereoS16>);
  STATIC_REQUIRE(!UnclippedMixableFrames_c<StereoU8, StereoU8>);
  STATIC_REQUIRE(!UnclippedMixableFrames_c<StereoS32, StereoS32>);

  STATIC_REQUIRE(
      UnclippedMixableSpans_c<std::span<StereoF32>, std::span<const StereoF32>>);
  STATIC_REQUIRE(
      !UnclippedMixableSpans_c<std::span<StereoF32>, std::span<const StereoS16>>);
  STATIC_REQUIRE(
      !UnclippedMixableSpans_c<std::span<StereoF32>, std::span<const MonoF32>>);
  STATIC_REQUIRE(
      !UnclippedMixableSpans_c<std::span<StereoS16>, std::span<const StereoS16>>);
  STATIC_REQUIRE(
      !UnclippedMixableSpans_c<std::span<StereoU8>, std::span<const StereoU8>>);
  STATIC_REQUIRE(
      !UnclippedMixableSpans_c<std::span<StereoS32>, std::span<const StereoS32>>);
}
