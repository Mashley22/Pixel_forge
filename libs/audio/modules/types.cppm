module;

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
  bool operator==(const PcmFormat&) const = default;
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
