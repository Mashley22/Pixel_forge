module;

#include <cstdint>
#include <optional>

#include <miniaudio.h>

#include <PixelForge/core/macros.hpp>

export module PixelForge.audio:device;

import PixelForge.core;
import :context;
import :types;

export namespace pf::audio {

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
 *@brief Device settings mirroring miniaudio's native ma_device_config fields
 *
 * format's type, channels, and sample_rate map to playback.format,
 * playback.channels, and sampleRate; period_size_frames maps to
 * periodSizeInFrames. data_callback is invoked through
 * Device::dispatch_data_ with a DeviceHandle and @p user_data as its last
 * argument. null_backend selects an explicit {Backend::Null} list with a
 * self-managed context. An unset device_id selects the default playback
 * device; set it from DeviceInfo::device_id to open a specific device.
 */
struct DeviceConfig {
  PcmFormat format{};
  std::uint32_t period_size_frames{0};
  bool null_backend{false};
  std::optional<DeviceId> device_id{};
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
    native_config.sampleRate = config.format.sample_rate;
    native_config.playback.channels = config.format.channels;
    native_config.playback.format = to_native(config.format);
    native_config.periodSizeInFrames = config.period_size_frames;
    native_config.dataCallback =
        config.data_callback != nullptr ? &Device::dispatch_data_ : &Device::ignore_data_;
    native_config.pUserData = this;
    native_config.noClip = true;
    if (config.device_id.has_value()) {
      native_config.playback.pDeviceID = config.device_id->native_handle();
    }

    if (config.null_backend) {
      const ma_backend backends[] = {ma_backend_null};
      throw_on_failure(
          ma_device_init_ex(backends, 1U, nullptr, &native_config, &m_device));
    } else {
      throw_on_failure(
          ma_device_init(context != nullptr ? context->native_handle() : nullptr,
                         &native_config,
                         &m_device));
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
    throw_on_failure(ma_device_start(&m_device));
  }

  /**
   *@brief Stop playback
   */
  void
  stop() {
    throw_on_failure(ma_device_stop(&m_device));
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
   *@brief Device PCM format
   */
  [[nodiscard]] PcmFormat
  format() const PF_NOEXCEPT {
    return {.type = from_native(m_device.playback.format),
            .channels = m_device.playback.channels,
            .sample_rate = m_device.sampleRate};
  }

  /**
   *@brief Master volume in the range [0, 1]
   *
   * Applied by miniaudio as a software attenuation factor to the mixed output
   * after the data callback, rather than to the backend's hardware volume.
   */
  void
  set_master_volume(float volume) {
    const ma_result result = ma_device_set_master_volume(&m_device, volume);
    if (result != MA_NOT_IMPLEMENTED) {
      throw_on_failure(result);
    }
  }

  /**
   *@brief Current master volume, initially 1.0f
   */
  [[nodiscard]] float
  master_volume() {
    float volume = 1.0f;
    const ma_result result = ma_device_get_master_volume(&m_device, &volume);
    if (result == MA_NOT_IMPLEMENTED) {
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
