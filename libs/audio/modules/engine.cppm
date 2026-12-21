module;

#include <cstdint>

#include <miniaudio.h>

#include <PixelForge/core/macros.hpp>

export module PixelForge.audio:engine;

import PixelForge.core;
import :types;

export namespace pf::audio {

/**
 *@brief miniaudio sound loading flags
 */
// NOLINTNEXTLINE(performance-enum-size) — mirrors the 32-bit ma_sound_flags
enum class SoundFlag : std::uint32_t {
  None = 0,
  Stream = MA_SOUND_FLAG_STREAM,
  Decode = MA_SOUND_FLAG_DECODE,
  Async = MA_SOUND_FLAG_ASYNC,
  NoSpatialization = MA_SOUND_FLAG_NO_SPATIALIZATION,
};

using SoundFlags = pf::Flag<SoundFlag>; // NOLINT(readability-identifier-naming)

/**
 *@brief Convert SoundFlags into a native miniaudio flag bit pattern
 */
[[nodiscard]] constexpr ma_uint32
to_native(SoundFlags flags) PF_NOEXCEPT {
  return static_cast<ma_uint32>(flags.val());
}

/**
 *@brief Engine configuration; zero-valued fields select miniaudio defaults
 */
struct EngineConfig {
  static constexpr std::uint32_t default_sample_rate = 48000;
  static constexpr std::uint32_t default_channels = 2;

  std::uint32_t sample_rate{0};
  std::uint32_t channels{0};
  bool no_device{false};
};

/**
 *@brief Owning handle to a miniaudio engine
 *
 * Construction creates the engine (and, unless no_device is set, its output
 * device); destruction releases it. The engine contains self-referential
 * state, so owners are singular: neither copying nor moving is supported.
 */
class Engine {
public:
  explicit Engine(const EngineConfig& config = {}) {
    ma_engine_config native_config = ma_engine_config_init();
    native_config.noDevice = config.no_device ? MA_TRUE : MA_FALSE;
    native_config.sampleRate = config.sample_rate;
    native_config.channels = config.channels;

    if (config.no_device) {
      // Without a device miniaudio cannot derive these from native hardware settings.
      if (native_config.sampleRate == 0) {
        native_config.sampleRate = EngineConfig::default_sample_rate;
      }
      if (native_config.channels == 0) {
        native_config.channels = EngineConfig::default_channels;
      }
    }

    throw_on_failure(ma_engine_init(&native_config, &m_engine));
  }

  ~Engine() PF_NOEXCEPT { ma_engine_uninit(&m_engine); }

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
    throw_on_failure(ma_engine_set_volume(&m_engine, volume));
  }

  /**
   *@brief Current master volume
   */
  [[nodiscard]] float
  volume() PF_NOEXCEPT {
    return ma_engine_get_volume(&m_engine);
  }

  /**
   *@brief Mixing sample rate in Hz
   */
  [[nodiscard]] std::uint32_t
  sample_rate() const PF_NOEXCEPT {
    return ma_engine_get_sample_rate(&m_engine);
  }

  /**
   *@brief Mixing channel count
   */
  [[nodiscard]] std::uint32_t
  channels() const PF_NOEXCEPT {
    return ma_engine_get_channels(&m_engine);
  }

  /**
   *@brief Start the engine after a no_device configuration, or after stop()
   */
  void
  start() {
    throw_on_failure(ma_engine_start(&m_engine));
  }

  /**
   *@brief Stop the engine
   */
  void
  stop() {
    throw_on_failure(ma_engine_stop(&m_engine));
  }

  /**
   *@brief Raw miniaudio engine handle
   */
  [[nodiscard]] ma_engine*
  native_handle() PF_NOEXCEPT {
    return &m_engine;
  }

  /**
   *@brief Raw miniaudio engine handle
   */
  [[nodiscard]] const ma_engine*
  native_handle() const PF_NOEXCEPT {
    return &m_engine;
  }

private:
  ma_engine m_engine{};
};

/**
 *@brief Owning handle to a sound loaded through an Engine
 *
 * The engine must outlive every sound created from it. Sounds contain node
 * graph state with self-references and are therefore neither copyable nor
 * movable.
 */
class Sound {
public:
  Sound(Engine& engine PF_LIFETIMEBOUND,
        const char* path,
        SoundFlags flags = SoundFlags(SoundFlag::None)) {
    throw_on_failure(ma_sound_init_from_file(
        engine.native_handle(), path, to_native(flags), nullptr, nullptr, &m_sound));
  }

  ~Sound() PF_NOEXCEPT { ma_sound_uninit(&m_sound); }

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
    throw_on_failure(ma_sound_start(&m_sound));
  }

  /**
   *@brief Stop playback
   */
  void
  stop() {
    throw_on_failure(ma_sound_stop(&m_sound));
  }

  /**
   *@brief Whether playback is currently active
   */
  [[nodiscard]] bool
  is_playing() const PF_NOEXCEPT {
    return ma_sound_is_playing(&m_sound) != MA_FALSE;
  }

  /**
   *@brief Enable or disable looping
   */
  void
  set_looping(bool looping) PF_NOEXCEPT {
    ma_sound_set_looping(&m_sound, looping ? MA_TRUE : MA_FALSE);
  }

  /**
   *@brief Per-sound volume in the range [0, 1]
   */
  void
  set_volume(float volume) PF_NOEXCEPT {
    ma_sound_set_volume(&m_sound, volume);
  }

  /**
   *@brief Raw miniaudio sound handle
   */
  [[nodiscard]] ma_sound*
  native_handle() PF_NOEXCEPT {
    return &m_sound;
  }

  /**
   *@brief Raw miniaudio sound handle
   */
  [[nodiscard]] const ma_sound*
  native_handle() const PF_NOEXCEPT {
    return &m_sound;
  }

private:
  ma_sound m_sound{};
};

} // namespace pf::audio
