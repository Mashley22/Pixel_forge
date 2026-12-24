module;

#include <algorithm>
#include <climits>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>

#include <PixelForge/core/macros.hpp>

export module PixelForge.audio:mix;

import :types;

namespace pf::audio::detail {

inline constexpr unsigned byte_bits = static_cast<unsigned>(CHAR_BIT);

template <PcmFormat::Type TFormat>
struct PcmSampleOps;

template <>
struct PcmSampleOps<PcmFormat::Type::U8> {
  using accum_type = double;

  // Offset-binary: 128 represents silence, centered range is [-128, 127].
  static constexpr double silence = static_cast<double>(1 << (byte_bits - 1));
  static constexpr double min_value = -silence;
  static constexpr double max_value = silence - 1.0;
  static constexpr std::uint8_t silent_sample = static_cast<std::uint8_t>(silence);

  [[nodiscard]] static constexpr accum_type
  to_accum(std::uint8_t sample) PF_NOEXCEPT {
    return static_cast<double>(sample) - silence;
  }

  [[nodiscard]] static constexpr std::uint8_t
  from_accum(accum_type value) PF_NOEXCEPT {
    if (!std::isfinite(value)) {
      return silent_sample;
    }
    return static_cast<std::uint8_t>(
        std::round(std::clamp(value, min_value, max_value) + silence));
  }
};

template <>
struct PcmSampleOps<PcmFormat::Type::S16> {
  using accum_type = double;

  static constexpr double min_value =
      static_cast<double>(std::numeric_limits<std::int16_t>::min());
  static constexpr double max_value =
      static_cast<double>(std::numeric_limits<std::int16_t>::max());

  [[nodiscard]] static constexpr accum_type
  to_accum(std::int16_t sample) PF_NOEXCEPT {
    return static_cast<double>(sample);
  }

  [[nodiscard]] static constexpr std::int16_t
  from_accum(accum_type value) PF_NOEXCEPT {
    if (!std::isfinite(value)) {
      return 0;
    }
    return static_cast<std::int16_t>(std::round(std::clamp(value, min_value, max_value)));
  }
};

template <>
struct PcmSampleOps<PcmFormat::Type::S32> {
  using accum_type = double;

  static constexpr double min_value =
      static_cast<double>(std::numeric_limits<std::int32_t>::min());
  static constexpr double max_value =
      static_cast<double>(std::numeric_limits<std::int32_t>::max());

  [[nodiscard]] static constexpr accum_type
  to_accum(std::int32_t sample) PF_NOEXCEPT {
    return static_cast<double>(sample);
  }

  [[nodiscard]] static constexpr std::int32_t
  from_accum(accum_type value) PF_NOEXCEPT {
    if (!std::isfinite(value)) {
      return 0;
    }
    return static_cast<std::int32_t>(std::round(std::clamp(value, min_value, max_value)));
  }
};

template <>
struct PcmSampleOps<PcmFormat::Type::F32> {
  using accum_type = float;

  [[nodiscard]] static constexpr accum_type
  to_accum(float sample) PF_NOEXCEPT {
    return sample;
  }

  [[nodiscard]] static constexpr float
  from_accum(accum_type value) PF_NOEXCEPT {
    if (!std::isfinite(value)) {
      return 0.0F;
    }
    return std::clamp(value, -1.0F, 1.0F);
  }
};

} // namespace pf::audio::detail

export namespace pf::audio {

/**
 *@brief Clamp each sample of @p frame to its format's representable range
 */
template <PcmFormat::Type TFormat, std::uint32_t TChannels>
constexpr void
clip(PcmFrame<TFormat, TChannels>& frame) PF_NOEXCEPT {
  using ops = detail::PcmSampleOps<TFormat>;
  for (auto& sample : frame.samples) {
    sample = ops::from_accum(ops::to_accum(sample));
  }
}

/**
 *@brief Scale each sample of @p frame by @p gain, clamping to its format's range
 */
template <PcmFormat::Type TFormat, std::uint32_t TChannels>
constexpr void
apply_gain(PcmFrame<TFormat, TChannels>& frame, float gain) PF_NOEXCEPT {
  using ops = detail::PcmSampleOps<TFormat>;
  using accum_t = typename ops::accum_type;
  for (auto& sample : frame.samples) {
    sample = ops::from_accum(ops::to_accum(sample) * static_cast<accum_t>(gain));
  }
}

/**
 *@brief Add @p src scaled by @p gain into @p dst, clamping each sample
 *
 * Both frames must use the same sample format and channel count; integer
 * formats accumulate in double before clamping, avoiding signed overflow.
 */
template <PcmFormat::Type TFormat, std::uint32_t TChannels>
constexpr void
mix_into(PcmFrame<TFormat, TChannels>& dst,
         const PcmFrame<TFormat, TChannels>& src,
         float gain = 1.0F) PF_NOEXCEPT {
  using ops = detail::PcmSampleOps<TFormat>;
  using accum_t = typename ops::accum_type;
  for (std::uint32_t channel = 0; channel < TChannels; ++channel) {
    dst[channel] =
        ops::from_accum(ops::to_accum(dst[channel]) +
                        ops::to_accum(src[channel]) * static_cast<accum_t>(gain));
  }
}

/**
 *@brief Add @p src scaled by @p gain into @p dst without clamping
 *
 * Only defined for F32 frames: integer formats cannot represent out-of-range
 * sums without wrapping or undefined conversions.
 */
template <std::uint32_t TChannels>
constexpr void
mix_into_unclipped(PcmFrame<PcmFormat::Type::F32, TChannels>& dst,
                   const PcmFrame<PcmFormat::Type::F32, TChannels>& src,
                   float gain = 1.0F) PF_NOEXCEPT {
  for (std::uint32_t channel = 0; channel < TChannels; ++channel) {
    dst[channel] += src[channel] * gain;
  }
}

/**
 *@brief Mix the overlapping prefix of @p src into @p dst; returns frames mixed
 */
template <PcmFormat::Type TFormat,
          std::uint32_t TChannels,
          std::size_t TDstExtent,
          std::size_t TSrcExtent>
constexpr std::size_t
mix_into(std::span<PcmFrame<TFormat, TChannels>, TDstExtent> dst,
         std::span<const PcmFrame<TFormat, TChannels>, TSrcExtent> src,
         float gain = 1.0F) PF_NOEXCEPT {
  const std::size_t count = std::min(dst.size(), src.size());
  for (std::size_t i = 0; i < count; ++i) {
    mix_into(dst[i], src[i], gain);
  }
  return count;
}

/**
 *@brief Mix the overlapping prefix of @p src into @p dst without clamping;
 *       returns frames mixed
 */
template <std::uint32_t TChannels, std::size_t TDstExtent, std::size_t TSrcExtent>
constexpr std::size_t
mix_into_unclipped(
    std::span<PcmFrame<PcmFormat::Type::F32, TChannels>, TDstExtent> dst,
    std::span<const PcmFrame<PcmFormat::Type::F32, TChannels>, TSrcExtent> src,
    float gain = 1.0F) PF_NOEXCEPT {
  const std::size_t count = std::min(dst.size(), src.size());
  for (std::size_t i = 0; i < count; ++i) {
    mix_into_unclipped(dst[i], src[i], gain);
  }
  return count;
}

} // namespace pf::audio
