module;

#include <atomic>
#include <cstdint>
#include <span>

#include <miniaudio.h>

#include <PixelForge/core/macros.hpp>

export module PixelForge.audio:engine;

import PixelForge.core;
import :types;
import :context;
import :device;
import :decoder;
import :mixer;

export namespace pf::audio {

class Sound;

/**
 *@brief Engine configuration; zero-valued fields select miniaudio defaults
 */
struct EngineConfig {
  static constexpr std::uint32_t default_sample_rate = 48000;
  static constexpr std::uint32_t default_channels = 2;

  std::uint32_t sample_rate{0};
  std::uint32_t channels{0};
  bool no_device{false};
  std::uint32_t period_size_ms{0};
  std::span<const ma_backend> backends;
};

/**
 *@brief Owning low-level audio engine
 *
 * Owns a context, a playback device, and a fixed voice pool. Sound commands
 * travel through a lock-free ring to the device data callback, which is the
 * only thread that reads decoders. Engine must outlive its sounds.
 */
class Engine {
public:
  explicit Engine(const EngineConfig& config = {})
    : m_mixer(decoder_config_(config), effective_channels_(config)),
      m_context(context_config_(config)),
      m_device(device_config_(config), m_context.native_handle()) {
    m_device.native_handle()->pUserData = this;
  }

  ~Engine() = default;

  Engine(const Engine&) = delete;
  Engine&
  operator=(const Engine&) = delete;
  Engine(Engine&&) = delete;
  Engine&
  operator=(Engine&&) = delete;

  /**
   *@brief Master volume in the range [0, 1]
   */
  void
  set_volume(float volume) {
    m_device.set_master_volume(volume);
  }

  /**
   *@brief Current master volume
   */
  [[nodiscard]] float
  volume() {
    return m_device.master_volume();
  }

  /**
   *@brief Mixing sample rate in Hz
   */
  [[nodiscard]] std::uint32_t
  sample_rate() const PF_NOEXCEPT {
    return m_device.sample_rate();
  }

  /**
   *@brief Mixing channel count
   */
  [[nodiscard]] std::uint32_t
  channels() const PF_NOEXCEPT {
    return m_device.channels();
  }

  /**
   *@brief Start the device and process queued commands
   */
  void
  start() {
    if (m_device_started.load(std::memory_order_acquire)) {
      return;
    }
    m_mixer.process_commands();
    m_device_started.store(true, std::memory_order_release);
    try {
      m_device.start();
    } catch (...) {
      m_device_started.store(false, std::memory_order_release);
      throw;
    }
  }

  /**
   *@brief Stop the device
   */
  void
  stop() {
    try {
      m_device.stop();
    } catch (...) {
      m_device_started.store(false, std::memory_order_release);
      throw;
    }
    m_device_started.store(false, std::memory_order_release);
  }

  /**
   *@brief Consume a failure reported from the audio callback
   */
  [[nodiscard]] ma_result
  poll_error() PF_NOEXCEPT {
    return m_mixer.poll_error();
  }

  /**
   *@brief Throw an AudioError for any pending callback failure
   */
  void
  check_error() {
    throw_on_failure(poll_error());
  }

  /**
   *@brief Raw miniaudio playback device handle
   */
  [[nodiscard]] ma_device*
  native_handle() PF_NOEXCEPT {
    return m_device.native_handle();
  }

  /**
   *@brief Raw miniaudio playback device handle
   */
  [[nodiscard]] const ma_device*
  native_handle() const PF_NOEXCEPT {
    return m_device.native_handle();
  }

private:
  friend class Sound;

  [[nodiscard]] static std::uint32_t
  effective_sample_rate_(const EngineConfig& config) PF_NOEXCEPT {
    return config.sample_rate != 0 ? config.sample_rate
                                   : EngineConfig::default_sample_rate;
  }

  [[nodiscard]] static std::uint32_t
  effective_channels_(const EngineConfig& config) PF_NOEXCEPT {
    return config.channels != 0 ? config.channels : EngineConfig::default_channels;
  }

  [[nodiscard]] static DecoderConfig
  decoder_config_(const EngineConfig& config) PF_NOEXCEPT {
    return DecoderConfig{.format = ma_format_f32,
                         .channels = effective_channels_(config),
                         .sample_rate = effective_sample_rate_(config)};
  }

  [[nodiscard]] static ContextConfig
  context_config_(const EngineConfig& config) PF_NOEXCEPT {
    return ContextConfig{.backends = config.backends, .null_backend = config.no_device};
  }

  [[nodiscard]] static DeviceConfig
  device_config_(const EngineConfig& config) PF_NOEXCEPT {
    return DeviceConfig{.sample_rate = effective_sample_rate_(config),
                        .channels = effective_channels_(config),
                        .format = ma_format_f32,
                        .period_size_ms = config.period_size_ms,
                        .null_backend = config.no_device,
                        .user_data = nullptr,
                        .data_callback = &Engine::data_callback_};
  }

  static void
  data_callback_(ma_device* device, void* output, const void*, ma_uint32 frame_count) {
    auto* engine = static_cast<Engine*>(device->pUserData);
    engine->m_mixer.render(output, frame_count);
  }

  [[nodiscard]] std::uint32_t
  create_voice_(const char* path) {
    return m_mixer.acquire_voice(path);
  }

  void
  play_(std::uint32_t voice) {
    m_mixer.play(voice);
    flush_if_stopped_();
  }

  void
  stop_(std::uint32_t voice) {
    m_mixer.stop(voice);
    flush_if_stopped_();
  }

  void
  set_gain_(std::uint32_t voice, float gain) {
    m_mixer.set_gain(voice, gain);
    flush_if_stopped_();
  }

  void
  set_looping_(std::uint32_t voice, bool looping) {
    m_mixer.set_looping(voice, looping);
    flush_if_stopped_();
  }

  void
  seek_(std::uint32_t voice, ma_uint64 frame) {
    m_mixer.seek(voice, frame);
    flush_if_stopped_();
  }

  void
  release_voice_(std::uint32_t voice) {
    m_mixer.release_voice(voice);
    flush_if_stopped_();
  }

  [[nodiscard]] bool
  voice_playing_(std::uint32_t voice) const PF_NOEXCEPT {
    return m_mixer.voice_playing(voice);
  }

  void
  flush_if_stopped_() PF_NOEXCEPT {
    if (!m_device_started.load(std::memory_order_acquire)) {
      m_mixer.process_commands();
    }
  }

  // Declared before the device so it is destroyed after the callback is joined.
  Mixer m_mixer;
  Context m_context;
  Device m_device;
  std::atomic<bool> m_device_started{false};
};

/**
 *@brief One decoded sound driven by an Engine
 *
 * The engine must outlive every sound created from it.
 */
class Sound {
public:
  Sound(Engine& engine PF_LIFETIMEBOUND, const char* path)
    : m_engine(&engine), m_voice(engine.create_voice_(path)) {}

  ~Sound() { m_engine->release_voice_(m_voice); }

  Sound(const Sound&) = delete;
  Sound&
  operator=(const Sound&) = delete;
  Sound(Sound&&) = delete;
  Sound&
  operator=(Sound&&) = delete;

  /**
   *@brief Start playback from the beginning
   */
  void
  start() {
    m_engine->play_(m_voice);
  }

  /**
   *@brief Stop playback
   */
  void
  stop() {
    m_engine->stop_(m_voice);
  }

  /**
   *@brief Seek to a PCM frame in the device's sample format
   */
  void
  seek(ma_uint64 frame) {
    m_engine->seek_(m_voice, frame);
  }

  /**
   *@brief Whether playback is currently active
   */
  [[nodiscard]] bool
  is_playing() const PF_NOEXCEPT {
    return m_engine->voice_playing_(m_voice);
  }

  /**
   *@brief Enable or disable looping
   */
  void
  set_looping(bool looping) {
    m_engine->set_looping_(m_voice, looping);
  }

  /**
   *@brief Per-sound volume in the range [0, 1]
   */
  void
  set_volume(float volume) {
    m_engine->set_gain_(m_voice, volume);
  }

private:
  Engine* m_engine;
  std::uint32_t m_voice;
};

} // namespace pf::audio
