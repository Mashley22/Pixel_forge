module;

#include <cstdint>

#include <miniaudio.h>

#include <PixelForge/core/macros.hpp>

export module PixelForge.audio:device;

import PixelForge.core;
import :context;
import :types;

export namespace pf::audio {

/**
 *@brief Device settings mirroring miniaudio's native ma_device_config fields
 *
 * sample_rate, channels, format, and period_size_ms map to sampleRate,
 * playback.channels, playback.format, and periodSizeInMilliseconds.
 * data_callback is invoked through Device::dispatch_data_ with a DeviceHandle
 * and @p user_data as its last argument. null_backend selects an explicit
 * {Backend::Null} list with a self-managed context.
 */
struct DeviceConfig {
  // NOLINTNEXTLINE(cppcoreguidelines-avoid-magic-numbers) — conventional default rate
  std::uint32_t sample_rate{48000};
  std::uint32_t channels{2};
  PcmFormat format{PcmFormat::F32};
  std::uint32_t period_size_ms{0};
  bool null_backend{false};
  void* user_data{nullptr};
  DataCallback data_callback{nullptr};
};

/**
 *@brief Owning handle to a miniaudio playback device
 *
 * Construction initializes the device; destruction uninitializes it before
 * any callback state owned by the caller can go away. miniaudio stores
 * self-referential state in the device, so owners are singular: neither
 * copying nor moving is supported. A non-null context must outlive the
 * device. With null_backend the device manages its own context instead and
 * @p context is ignored. The data callback runs on miniaudio's audio thread
 * and must not throw.
 */
class Device {
public:
  explicit Device(const DeviceConfig& config, Context* context PF_LIFETIMEBOUND = nullptr)
    : m_data_callback(config.data_callback), m_user_data(config.user_data) {
    ma_device_config native_config = ma_device_config_init(ma_device_type_playback);
    native_config.sampleRate = config.sample_rate;
    native_config.playback.channels = config.channels;
    native_config.playback.format = to_native(config.format);
    native_config.periodSizeInMilliseconds = config.period_size_ms;
    native_config.dataCallback =
        config.data_callback != nullptr ? &Device::dispatch_data_ : &Device::ignore_data_;
    native_config.pUserData = this;

    if (config.null_backend) {
      const ma_backend backends[] = {ma_backend_null};
      throw_on_failure(from_native(
          ma_device_init_ex(backends, 1U, nullptr, &native_config, &m_device)));
    } else {
      throw_on_failure(from_native(
          ma_device_init(context != nullptr ? context->native_handle() : nullptr,
                         &native_config,
                         &m_device)));
    }
  }

  ~Device() PF_NOEXCEPT { ma_device_uninit(&m_device); }

  Device(const Device&) = delete;
  Device&
  operator=(const Device&) = delete;
  Device(Device&&) = delete;
  Device&
  operator=(Device&&) = delete;

  /**
   *@brief Begin playback
   */
  void
  start() {
    throw_on_failure(from_native(ma_device_start(&m_device)));
  }

  /**
   *@brief Stop playback
   */
  void
  stop() {
    throw_on_failure(from_native(ma_device_stop(&m_device)));
  }

  /**
   *@brief Whether playback is currently active
   */
  [[nodiscard]] bool
  is_started() const PF_NOEXCEPT {
    return ma_device_is_started(&m_device) != MA_FALSE;
  }

  /**
   *@brief Device sample rate in Hz
   */
  [[nodiscard]] std::uint32_t
  sample_rate() const PF_NOEXCEPT {
    return m_device.sampleRate;
  }

  /**
   *@brief Device channel count
   */
  [[nodiscard]] std::uint32_t
  channels() const PF_NOEXCEPT {
    return m_device.playback.channels;
  }

  /**
   *@brief Master volume in the range [0, 1]
   *
   * MiniaudioResult::NotImplemented is a documented no-op: backends without
   * master volume control leave the value unchanged.
   */
  void
  set_master_volume(float volume) {
    const MiniaudioResult result =
        from_native(ma_device_set_master_volume(&m_device, volume));
    if (result != MiniaudioResult::NotImplemented) {
      throw_on_failure(result);
    }
  }

  /**
   *@brief Current master volume, or 1.0f when unsupported by the backend
   */
  [[nodiscard]] float
  master_volume() {
    float volume = 1.0f;
    const MiniaudioResult result =
        from_native(ma_device_get_master_volume(&m_device, &volume));
    if (result == MiniaudioResult::NotImplemented) {
      return 1.0f;
    }
    throw_on_failure(result);
    return volume;
  }

  /**
   *@brief Raw miniaudio device handle
   */
  [[nodiscard]] ma_device*
  native_handle() PF_NOEXCEPT {
    return &m_device;
  }

  /**
   *@brief Raw miniaudio device handle
   */
  [[nodiscard]] const ma_device*
  native_handle() const PF_NOEXCEPT {
    return &m_device;
  }

private:
  static void
  dispatch_data_(ma_device* device,
                 void* output,
                 const void* input,
                 ma_uint32 frame_count) noexcept {
    const auto* self = static_cast<const Device*>(device->pUserData);
    self->m_data_callback(
        DeviceHandle{device}, output, input, frame_count, self->m_user_data);
  }

  static void
  ignore_data_(ma_device*, void*, const void*, ma_uint32) noexcept {}

  DataCallback m_data_callback;
  void* m_user_data;

  // Zeroed storage is filled by ma_device_init.
  // NOLINTNEXTLINE(bugprone-invalid-enum-default-initialization)
  ma_device m_device{};
};

} // namespace pf::audio
