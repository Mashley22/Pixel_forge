module;

#include <array>
#include <cstddef>
#include <cstdint>

#include <miniaudio.h>

#include <PixelForge/core/macros.hpp>

export module PixelForge.audio:types;

import PixelForge.core;

export namespace pf::audio {

struct PcmFormat {
  // NOLINTNEXTLINE(performance-enum-size) — mirrors the 32-bit ma_format
  enum class Type : std::int32_t {
    Unknown = ma_format_unknown,
    U8 = ma_format_u8,
    S16 = ma_format_s16,
    S24 = ma_format_s24,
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

// NOLINTNEXTLINE(performance-enum-size) — mirrors the 32-bit ma_backend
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
 *
 * S24 is tightly packed 3 bytes, matching ma_format_s24.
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
struct PcmSampleType<PcmFormat::Type::S24> {
  using type = std::array<std::uint8_t, 3>;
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
  case PcmFormat::Type::S24:
    return sizeof(pcm_sample_t<PcmFormat::Type::S24>);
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

[[nodiscard]] constexpr Backend
from_native(ma_backend backend) PF_NOEXCEPT {
  return static_cast<Backend>(backend);
}

[[nodiscard]] constexpr ma_backend
to_native(Backend backend) PF_NOEXCEPT {
  return static_cast<ma_backend>(backend);
}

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
 *@brief Device data callback; runs on miniaudio's audio thread and must not throw
 */
// NOLINTNEXTLINE(readability-identifier-naming)
using DataCallback = void (*)(DeviceHandle,
                              void* output,
                              const void* input,
                              std::uint32_t frame_count,
                              void* user_data);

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
