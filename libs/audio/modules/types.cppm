module;

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <new>
#include <span>
#include <type_traits>

#include <miniaudio.h>

#include <PixelForge/core/macros.hpp>

export module PixelForge.audio:types;

import PixelForge.core;

export namespace pf::audio::detail {

template <typename TFrame>
[[nodiscard]] TFrame*
frame_array(std::byte* bytes, [[maybe_unused]] std::size_t count) PF_NOEXCEPT {
#if defined(__cpp_lib_start_lifetime_as) && __cpp_lib_start_lifetime_as >= 202207L
  return std::start_lifetime_as_array<TFrame>(bytes, count);
#else
  return std::launder(pointer_cast<TFrame*>(bytes));
#endif
}

template <typename TFrame>
[[nodiscard]] const TFrame*
frame_array(const std::byte* bytes, [[maybe_unused]] std::size_t count) PF_NOEXCEPT {
#if defined(__cpp_lib_start_lifetime_as) && __cpp_lib_start_lifetime_as >= 202207L
  return std::start_lifetime_as_array<TFrame>(bytes, count);
#else
  return std::launder(pointer_cast<const TFrame*>(bytes));
#endif
}

}

export namespace pf::audio {

enum class SoundStatus : std::uint8_t { Expired, NotPlaying, Playing };

struct PcmFormat {
  enum class Type : std::int32_t {
    Unknown = ma_format_unknown,
    U8 = ma_format_u8,
    S16 = ma_format_s16,
    S32 = ma_format_s32,
    F32 = ma_format_f32,
    Count = ma_format_count,
  };

  static constexpr std::uint32_t default_sample_rate = 48000;

  Type type{Type::F32};
  std::uint32_t channels{2};
  std::uint32_t sample_rate{default_sample_rate};
  bool
  operator==(const PcmFormat&) const = default;
};

enum class Backend : std::int32_t {
  Wasapi = ma_backend_wasapi,
  Dsound = ma_backend_dsound,
  Winmm = ma_backend_winmm,
  Coreaudio = ma_backend_coreaudio,
  Sndio = ma_backend_sndio,
  Audio4 = ma_backend_audio4,
  Oss = ma_backend_oss,
  Pulseaudio = ma_backend_pulseaudio,
  Alsa = ma_backend_alsa,
  Jack = ma_backend_jack,
  Aaudio = ma_backend_aaudio,
  Opensl = ma_backend_opensl,
  Webaudio = ma_backend_webaudio,
  Custom = ma_backend_custom,
  Null = ma_backend_null,
  Count = MA_BACKEND_COUNT,
};

[[nodiscard]] constexpr PcmFormat::Type
from_native(ma_format format) PF_NOEXCEPT {
  return static_cast<PcmFormat::Type>(format);
}

[[nodiscard]] constexpr ma_format
to_native(PcmFormat::Type format) PF_NOEXCEPT {
  return static_cast<ma_format>(format);
}

[[nodiscard]] constexpr ma_format
to_native(const PcmFormat& format) PF_NOEXCEPT {
  return to_native(format.type);
}

/**
 *@brief Compile-time storage type for a PCM sample format
 */
template <PcmFormat::Type TFormat>
struct PcmSampleType;

template <>
struct PcmSampleType<PcmFormat::Type::U8> {
  using type = std::uint8_t;
};

template <>
struct PcmSampleType<PcmFormat::Type::S16> {
  using type = std::int16_t;
};

template <>
struct PcmSampleType<PcmFormat::Type::S32> {
  using type = std::int32_t;
};

template <>
struct PcmSampleType<PcmFormat::Type::F32> {
  using type = float;
};

template <PcmFormat::Type TFormat>
using pcm_sample_t = typename PcmSampleType<TFormat>::type;

/**
 *@brief Size in bytes of one sample in @p type, or 0 for non-sample formats
 */
[[nodiscard]] constexpr std::size_t
sample_size_in_bytes(PcmFormat::Type type) PF_NOEXCEPT {
  switch (type) {
  case PcmFormat::Type::U8:
    return sizeof(pcm_sample_t<PcmFormat::Type::U8>);
  case PcmFormat::Type::S16:
    return sizeof(pcm_sample_t<PcmFormat::Type::S16>);
  case PcmFormat::Type::S32:
    return sizeof(pcm_sample_t<PcmFormat::Type::S32>);
  case PcmFormat::Type::F32:
    return sizeof(pcm_sample_t<PcmFormat::Type::F32>);
  case PcmFormat::Type::Unknown:
  case PcmFormat::Type::Count:
    return 0;
  }
  return 0;
}

[[nodiscard]] constexpr std::size_t
frame_size_in_bytes(PcmFormat::Type type, std::uint32_t channels) PF_NOEXCEPT {
  return sample_size_in_bytes(type) * channels;
}

/**
 *@brief Duration of @p frames PCM frames in milliseconds at @p sample_rate Hz
 */
[[nodiscard]] constexpr double
frames_to_milliseconds(std::uint64_t frames, std::uint32_t sample_rate) {
  constexpr double milliseconds_per_second = 1000.0;
  PF_REQUIRE(sample_rate > 0);
  return static_cast<double>(frames) * milliseconds_per_second /
         static_cast<double>(sample_rate);
}

/**
 *@brief One interleaved PCM frame with a sample for each channel
 *
 * Layout matches miniaudio's interleaved PCM buffers, so an array of PcmFrame
 * can be used directly as a raw buffer for the configured format.
 */
template <PcmFormat::Type TFormat, std::uint32_t TChannels>
  requires(TChannels > 0)
struct PcmFrame {
  using sample_type = pcm_sample_t<TFormat>;

  static constexpr PcmFormat::Type format_type = TFormat;
  static constexpr std::uint32_t channel_count = TChannels;
  static constexpr std::size_t size_in_bytes = sizeof(sample_type) * TChannels;

  std::array<sample_type, TChannels> samples{};

  [[nodiscard]] constexpr sample_type&
  operator[](std::uint32_t channel) PF_NOEXCEPT {
    return samples[channel];
  }

  [[nodiscard]] constexpr const sample_type&
  operator[](std::uint32_t channel) const PF_NOEXCEPT {
    return samples[channel];
  }

  [[nodiscard]] constexpr bool
  operator==(const PcmFrame&) const = default;
};

struct Voice {
  /**
   *@brief Typed view over frame_count interleaved frames stored at data
   *
   * data must remain valid and hold frame_count * sizeof(PcmFrame) bytes.
   */
  template <PcmFormat::Type TFormat, std::uint32_t TChannels>
  [[nodiscard]] std::span<PcmFrame<TFormat, TChannels>>
  frame_span() PF_NOEXCEPT {
    using frame_type = PcmFrame<TFormat, TChannels>;
    const std::size_t count = checked_frame_count_<frame_type>();
    return {detail::frame_array<frame_type>(data, count), count};
  }

  template <PcmFormat::Type TFormat, std::uint32_t TChannels>
  [[nodiscard]] std::span<const PcmFrame<TFormat, TChannels>>
  frame_span() const PF_NOEXCEPT {
    using frame_type = PcmFrame<TFormat, TChannels>;
    const std::size_t count = checked_frame_count_<frame_type>();
    return {detail::frame_array<frame_type>(data, count), count};
  }

  std::byte* data{nullptr};
  std::uint64_t frame_count{0};
  std::uint64_t current_frame{0};
  float gain{1.0f};
  bool looping{false};

private:
  template <typename TFrame>
  [[nodiscard]] std::size_t
  checked_frame_count_() const PF_NOEXCEPT {
    PF_REQUIRE(data != nullptr, "voice frame data cannot be null");
    PF_REQUIRE(is_aligned<TFrame>(data),
               "voice frame data must be aligned for the frame type");
    PF_REQUIRE(frame_count <=
                   std::numeric_limits<std::size_t>::max() / TFrame::size_in_bytes,
               "voice frame count exceeds the addressable buffer size");
    return static_cast<std::size_t>(frame_count);
  }
};

[[nodiscard]] constexpr Backend
from_native(ma_backend backend) PF_NOEXCEPT {
  return static_cast<Backend>(backend);
}

[[nodiscard]] constexpr ma_backend
to_native(Backend backend) PF_NOEXCEPT {
  return static_cast<ma_backend>(backend);
}

/**
 *@brief Copyable miniaudio device ID from device enumeration
 *
 * Plug into DeviceConfig::device_id to open a specific enumerated device.
 */
class DeviceId {
public:
  DeviceId() PF_NOEXCEPT { std::memset(&m_native, 0, sizeof(m_native)); }

  explicit DeviceId(const ma_device_id& native) PF_NOEXCEPT {
    std::memcpy(&m_native, &native, sizeof(m_native));
  }

  [[nodiscard]] bool
  operator==(const DeviceId& other) const PF_NOEXCEPT {
    return ma_device_id_equal(&m_native, &other.m_native) != MA_FALSE;
  }

  [[nodiscard]] const ma_device_id*
  native_handle() const PF_NOEXCEPT {
    return &m_native;
  }

private:
  ma_device_id m_native{};
};

static_assert(std::is_trivially_copyable_v<DeviceId>);

/**
 *@brief Non-owning handle passed to a device data callback
 */
class DeviceHandle {
public:
  explicit DeviceHandle(ma_device* handle) PF_NOEXCEPT : m_handle(handle) {}

  [[nodiscard]] ma_device*
  native_handle() const PF_NOEXCEPT {
    return m_handle;
  }

  [[nodiscard]] bool
  is_null() const PF_NOEXCEPT {
    return m_handle == nullptr;
  }

private:
  ma_device* m_handle;
};

/**
 *@brief miniaudio failure carrying the native ma_result
 */
class MiniaudioError : public Exception {
public:
  MiniaudioError(ma_result result, const char* message) PF_NOEXCEPT : Exception(message),
                                                                      m_result(result) {}

  [[nodiscard]] ma_result
  result() const PF_NOEXCEPT {
    return m_result;
  }

private:
  ma_result m_result;
};

/**
 *@brief Whether @p result represents success
 */
[[nodiscard]] constexpr bool
succeeded(ma_result result) PF_NOEXCEPT {
  return result == MA_SUCCESS;
}

/**
 *@brief Throw MiniaudioError with miniaudio's description unless @p result succeeded
 */
constexpr void
throw_on_failure(ma_result result) {
  if (!succeeded(result)) {
    throw MiniaudioError(result, ma_result_description(result));
  }
}

} // namespace pf::audio
