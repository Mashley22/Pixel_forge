module;

#include <algorithm>
#include <array>
#include <cstddef>
#include <span>
#include <string_view>
#include <type_traits>

#include <miniaudio.h>

#include <PixelForge/core/macros.hpp>

export module PixelForge.audio:context;

import PixelForge.core;
import :types;

export namespace pf::audio {

/**
 *@brief Context configuration; default-valued fields select miniaudio defaults
 */
struct ContextConfig {
  // Empty means miniaudio's default backend priority order.
  std::span<const Backend> backends;
  // Shorthand for a backend list containing only Backend::Null.
  bool null_backend{false};
};

/**
 *@brief Borrowed view of a playback or capture device's string ID, name, and ID
 *
 * The string views alias miniaudio's internal device arrays and stay valid
 * until the next enumeration call on the same Context. Backends without
 * string device IDs leave @a id empty. @a device_id is an owned copy of the
 * native miniaudio device ID and stays valid across re-enumeration.
 */
struct DeviceInfo {
  std::string_view id;
  std::string_view name;
  DeviceId device_id{};

  [[nodiscard]] bool
  operator==(const DeviceInfo&) const = default;
};

static_assert(std::is_trivially_copyable_v<DeviceInfo>);

/**
 *@brief Owning handle to a miniaudio context
 *
 * Construction initializes the context; destruction uninitializes it. The
 * context owns backend state with self-references, so owners are singular:
 * neither copying nor moving is supported.
 */
class Context {
public:
  explicit Context(const ContextConfig& config = {}) {
    if (config.null_backend) {
      const ma_backend backends[] = {ma_backend_null};
      throw_on_failure(ma_context_init(backends, 1, nullptr, &m_context));
    } else if (!config.backends.empty()) {
      std::array<ma_backend, MA_BACKEND_COUNT> native_backends{};
      PF_REQUIRE(config.backends.size() <= native_backends.size(),
                 "too many backends requested");
      for (std::size_t i = 0; i < config.backends.size(); ++i) {
        native_backends[i] = to_native(config.backends[i]);
      }
      throw_on_failure(ma_context_init(native_backends.data(),
                                       static_cast<ma_uint32>(config.backends.size()),
                                       nullptr,
                                       &m_context));
    } else {
      throw_on_failure(ma_context_init(nullptr, 0, nullptr, &m_context));
    }
  }

  ~Context() PF_NOEXCEPT { ma_context_uninit(&m_context); }

  Context(const Context&) = delete;
  Context&
  operator=(const Context&) = delete;
  Context(Context&&) = delete;
  Context&
  operator=(Context&&) = delete;

  /**
   *@brief Writes playback devices into @p devices; returns the number found
   *
   * Control-thread call. At most @p devices.size() entries are written; a
   * return value greater than the span size means the list was truncated.
   * An empty span queries the count without writing anything.
   */
  [[nodiscard]] std::size_t
  playback_devices(std::span<DeviceInfo> devices) {
    return enumerate_devices_(true, devices);
  }

  /**
   *@brief Writes capture devices into @p devices; returns the number found
   *
   * Control-thread call. At most @p devices.size() entries are written; a
   * return value greater than the span size means the list was truncated.
   * An empty span queries the count without writing anything.
   */
  [[nodiscard]] std::size_t
  capture_devices(std::span<DeviceInfo> devices) {
    return enumerate_devices_(false, devices);
  }

  /**
   *@brief Raw miniaudio context handle
   */
  [[nodiscard]] ma_context*
  native_handle() PF_NOEXCEPT {
    return &m_context;
  }

  /**
   *@brief Raw miniaudio context handle
   */
  [[nodiscard]] const ma_context*
  native_handle() const PF_NOEXCEPT {
    return &m_context;
  }

private:
  [[nodiscard]] std::size_t
  enumerate_devices_(bool playback, std::span<DeviceInfo> devices) {
    ma_device_info* infos = nullptr;
    ma_uint32 count = 0;
    const ma_result result =
        playback ? ma_context_get_devices(&m_context, &infos, &count, nullptr, nullptr)
                 : ma_context_get_devices(&m_context, nullptr, nullptr, &infos, &count);
    throw_on_failure(result);

    const std::size_t found = infos != nullptr ? count : 0;
    const std::size_t written = std::min(devices.size(), found);
    for (std::size_t i = 0; i < written; ++i) {
      const ma_device_info& native = infos[i];
      devices[i] = {.id = string_id_(native),
                    .name = device_name_(native),
                    .device_id = DeviceId{native.id}};
    }
    return found;
  }

  [[nodiscard]] std::string_view
  device_name_(const ma_device_info& native) const PF_NOEXCEPT {
    return bounded_view_(native.name);
  }

  [[nodiscard]] std::string_view
  string_id_(const ma_device_info& native) const PF_NOEXCEPT {
    switch (from_native(m_context.backend)) {
    case Backend::Alsa:
      return bounded_view_(native.id.alsa);
    case Backend::Pulseaudio:
      return bounded_view_(native.id.pulse);
    case Backend::Coreaudio:
      return bounded_view_(native.id.coreaudio);
    case Backend::Sndio:
      return bounded_view_(native.id.sndio);
    case Backend::Audio4:
      return bounded_view_(native.id.audio4);
    case Backend::Oss:
      return bounded_view_(native.id.oss);
    case Backend::Webaudio:
      return bounded_view_(native.id.webaudio);
    case Backend::Custom:
      return bounded_view_(native.id.custom.s);
    case Backend::Wasapi:
    case Backend::Dsound:
    case Backend::Winmm:
    case Backend::Jack:
    case Backend::Aaudio:
    case Backend::Opensl:
    case Backend::Null:
    case Backend::Count:
      return {};
    }
    return {};
  }

  template <std::size_t N>
  [[nodiscard]] static std::string_view
  bounded_view_(const char (&text)[N]) PF_NOEXCEPT {
    std::size_t length = 0;
    while (length < N && text[length] != '\0') {
      ++length;
    }
    return {text, length};
  }

  ma_context m_context{};
};

} // namespace pf::audio
