module;

#include <cstdint>

#include <miniaudio.h>

#include <PixelForge/core/macros.hpp>

export module PixelForge.audio:types;

import PixelForge.core;

export namespace pf::audio {

// NOLINTNEXTLINE(performance-enum-size) — mirrors the 32-bit ma_result
enum class MiniaudioResult : std::int32_t {
  Success = MA_SUCCESS,
  Error = MA_ERROR,
  InvalidArgs = MA_INVALID_ARGS,
  InvalidOperation = MA_INVALID_OPERATION,
  OutOfMemory = MA_OUT_OF_MEMORY,
  OutOfRange = MA_OUT_OF_RANGE,
  AccessDenied = MA_ACCESS_DENIED,
  DoesNotExist = MA_DOES_NOT_EXIST,
  AlreadyExists = MA_ALREADY_EXISTS,
  TooManyOpenFiles = MA_TOO_MANY_OPEN_FILES,
  InvalidFile = MA_INVALID_FILE,
  TooBig = MA_TOO_BIG,
  PathTooLong = MA_PATH_TOO_LONG,
  NameTooLong = MA_NAME_TOO_LONG,
  NotDirectory = MA_NOT_DIRECTORY,
  IsDirectory = MA_IS_DIRECTORY,
  DirectoryNotEmpty = MA_DIRECTORY_NOT_EMPTY,
  AtEnd = MA_AT_END,
  NoSpace = MA_NO_SPACE,
  Busy = MA_BUSY,
  IoError = MA_IO_ERROR,
  Interrupt = MA_INTERRUPT,
  Unavailable = MA_UNAVAILABLE,
  AlreadyInUse = MA_ALREADY_IN_USE,
  BadAddress = MA_BAD_ADDRESS,
  BadSeek = MA_BAD_SEEK,
  BadPipe = MA_BAD_PIPE,
  Deadlock = MA_DEADLOCK,
  TooManyLinks = MA_TOO_MANY_LINKS,
  NotImplemented = MA_NOT_IMPLEMENTED,
  NoMessage = MA_NO_MESSAGE,
  BadMessage = MA_BAD_MESSAGE,
  NoDataAvailable = MA_NO_DATA_AVAILABLE,
  InvalidData = MA_INVALID_DATA,
  Timeout = MA_TIMEOUT,
  NoNetwork = MA_NO_NETWORK,
  NotUnique = MA_NOT_UNIQUE,
  NotSocket = MA_NOT_SOCKET,
  NoAddress = MA_NO_ADDRESS,
  BadProtocol = MA_BAD_PROTOCOL,
  ProtocolUnavailable = MA_PROTOCOL_UNAVAILABLE,
  ProtocolNotSupported = MA_PROTOCOL_NOT_SUPPORTED,
  ProtocolFamilyNotSupported = MA_PROTOCOL_FAMILY_NOT_SUPPORTED,
  AddressFamilyNotSupported = MA_ADDRESS_FAMILY_NOT_SUPPORTED,
  SocketNotSupported = MA_SOCKET_NOT_SUPPORTED,
  ConnectionReset = MA_CONNECTION_RESET,
  AlreadyConnected = MA_ALREADY_CONNECTED,
  NotConnected = MA_NOT_CONNECTED,
  ConnectionRefused = MA_CONNECTION_REFUSED,
  NoHost = MA_NO_HOST,
  InProgress = MA_IN_PROGRESS,
  Cancelled = MA_CANCELLED,
  MemoryAlreadyMapped = MA_MEMORY_ALREADY_MAPPED,
  CrcMismatch = MA_CRC_MISMATCH,
  FormatNotSupported = MA_FORMAT_NOT_SUPPORTED,
  DeviceTypeNotSupported = MA_DEVICE_TYPE_NOT_SUPPORTED,
  ShareModeNotSupported = MA_SHARE_MODE_NOT_SUPPORTED,
  NoBackend = MA_NO_BACKEND,
  NoDevice = MA_NO_DEVICE,
  ApiNotFound = MA_API_NOT_FOUND,
  InvalidDeviceConfig = MA_INVALID_DEVICE_CONFIG,
  Loop = MA_LOOP,
  BackendNotEnabled = MA_BACKEND_NOT_ENABLED,
  DeviceNotInitialized = MA_DEVICE_NOT_INITIALIZED,
  DeviceAlreadyInitialized = MA_DEVICE_ALREADY_INITIALIZED,
  DeviceNotStarted = MA_DEVICE_NOT_STARTED,
  DeviceNotStopped = MA_DEVICE_NOT_STOPPED,
  FailedToInitBackend = MA_FAILED_TO_INIT_BACKEND,
  FailedToOpenBackendDevice = MA_FAILED_TO_OPEN_BACKEND_DEVICE,
  FailedToStartBackendDevice = MA_FAILED_TO_START_BACKEND_DEVICE,
  FailedToStopBackendDevice = MA_FAILED_TO_STOP_BACKEND_DEVICE,
};

// NOLINTNEXTLINE(performance-enum-size) — mirrors the 32-bit ma_format
enum class PcmFormat : std::int32_t {
  Unknown = ma_format_unknown,
  U8 = ma_format_u8,
  S16 = ma_format_s16,
  S24 = ma_format_s24,
  S32 = ma_format_s32,
  F32 = ma_format_f32,
  Count = ma_format_count,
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

[[nodiscard]] constexpr MiniaudioResult
from_native(ma_result result) PF_NOEXCEPT {
  return static_cast<MiniaudioResult>(result);
}

[[nodiscard]] constexpr ma_result
to_native(MiniaudioResult result) PF_NOEXCEPT {
  return static_cast<ma_result>(result);
}

[[nodiscard]] constexpr PcmFormat
from_native(ma_format format) PF_NOEXCEPT {
  return static_cast<PcmFormat>(format);
}

[[nodiscard]] constexpr ma_format
to_native(PcmFormat format) PF_NOEXCEPT {
  return static_cast<ma_format>(format);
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
 *@brief miniaudio failure carrying the vendored MiniaudioResult
 */
class MiniaudioError : public Exception {
public:
  MiniaudioError(MiniaudioResult result, const char* message) PF_NOEXCEPT
    : Exception(message),
      m_result(result) {}

  [[nodiscard]] MiniaudioResult
  result() const PF_NOEXCEPT {
    return m_result;
  }

private:
  MiniaudioResult m_result;
};

/**
 *@brief Description of @p result from miniaudio
 */
[[nodiscard]] inline const char*
result_description(MiniaudioResult result) PF_NOEXCEPT {
  return ma_result_description(to_native(result));
}

/**
 *@brief Whether @p result represents success
 */
[[nodiscard]] constexpr bool
succeeded(MiniaudioResult result) PF_NOEXCEPT {
  return result == MiniaudioResult::Success;
}

/**
 *@brief Throw MiniaudioError with miniaudio's description unless @p result succeeded
 */
constexpr void
throw_on_failure(MiniaudioResult result) {
  if (!succeeded(result)) {
    throw MiniaudioError(result, result_description(result));
  }
}

} // namespace pf::audio
