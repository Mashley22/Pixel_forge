module;

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <type_traits>
#include <utility>

#include <PixelForge/core/macros.hpp>

export module PixelForge.audio:dispatch;

import PixelForge.core;

import :types;

export namespace pf::audio {

inline constexpr std::array<std::uint32_t, 5> supported_pcm_channel_counts{
    1U, 2U, 4U, 6U, 8U};

} // namespace pf::audio

namespace pf::audio::detail {

template <typename TFn, typename... TArgs>
using pcm_dispatch_result_t =
    std::invoke_result_t<TFn,
                         CPcmFormat<PcmFormat::Type::U8, supported_pcm_channel_counts[0]>,
                         TArgs...>;

template <PcmFormat::Type TFormat, std::size_t TIndex, typename TFn, typename... TArgs>
pcm_dispatch_result_t<TFn, TArgs...>
dispatch_channels(std::uint32_t channels, TFn&& fn, TArgs&&... args) PF_NOEXCEPT {
  if constexpr (TIndex < supported_pcm_channel_counts.size()) {
    if (channels == supported_pcm_channel_counts[TIndex]) {
      return std::invoke(std::forward<TFn>(fn),
                         CPcmFormat<TFormat, supported_pcm_channel_counts[TIndex]>{},
                         std::forward<TArgs>(args)...);
    }
    return dispatch_channels<TFormat, TIndex + 1>(
        channels, std::forward<TFn>(fn), std::forward<TArgs>(args)...);
  } else {
    PF_REQUIRE(false, "unsupported PCM channel count");
    std::unreachable();
  }
}

} // namespace pf::audio::detail

export namespace pf::audio {

/**
 *@brief Invoke @p fn with a CPcmFormat tag matching the runtime @p format
 *
 * @p fn must accept CPcmFormat<TFormat, TChannels> as its first argument and
 * return the same type for every supported layout; any additional arguments
 * are forwarded. Callables and arguments must not throw in release builds.
 * Unsupported format types and channel counts fail through PF_REQUIRE.
 */
template <typename TFn, typename... TArgs>
detail::pcm_dispatch_result_t<TFn, TArgs...>
dispatch_pcm_format(const PcmFormat& format, TFn&& fn, TArgs&&... args) PF_NOEXCEPT {
  switch (format.type) {
  case PcmFormat::Type::U8:
    return detail::dispatch_channels<PcmFormat::Type::U8, 0>(
        format.channels, std::forward<TFn>(fn), std::forward<TArgs>(args)...);
  case PcmFormat::Type::S16:
    return detail::dispatch_channels<PcmFormat::Type::S16, 0>(
        format.channels, std::forward<TFn>(fn), std::forward<TArgs>(args)...);
  case PcmFormat::Type::S32:
    return detail::dispatch_channels<PcmFormat::Type::S32, 0>(
        format.channels, std::forward<TFn>(fn), std::forward<TArgs>(args)...);
  case PcmFormat::Type::F32:
    return detail::dispatch_channels<PcmFormat::Type::F32, 0>(
        format.channels, std::forward<TFn>(fn), std::forward<TArgs>(args)...);
  case PcmFormat::Type::Unknown:
  case PcmFormat::Type::Count:
    break;
  }
  PF_REQUIRE(false, "unsupported PCM format type");
  std::unreachable();
}

} // namespace pf::audio
