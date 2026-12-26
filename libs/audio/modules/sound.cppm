module;

#include <PixelForge/core/macros.hpp>

#include <cstdint>
#include <optional>

export module PixelForge.audio:sound;

import PixelForge.core;

import :types;
import :engine;
import :commands;

namespace pf::audio {

export class Sound {
public:
  struct EngineExhaustedError : Exception {
    EngineExhaustedError() PF_NOEXCEPT
      : Exception("Failed to acquire audio engine slot") {}
  };

  Sound() PF_NOEXCEPT = delete;

  explicit Sound(PF_LIFETIMEBOUND Engine& engine,
                 log::LoggerRef logger = log::DiscardLogger{})
    : m_id(engine.acquire()), m_engine(&engine), m_logger(logger) {
    if (m_id.is_null()) {
      throw EngineExhaustedError();
    }
  }

  Sound(Sound&& other) PF_NOEXCEPT : m_id(other.m_id),
                                     m_engine(other.m_engine),
                                     m_logger(other.m_logger) {
    other.m_id = null_id();
  }

  Sound&
  operator=(Sound&& other) PF_NOEXCEPT {
    if (this != &other) {
      release_();
      m_id = other.m_id;
      m_engine = other.m_engine;
      m_logger = other.m_logger;
      other.m_id = null_id();
    }
    return *this;
  }

  [[nodiscard]] static std::optional<Sound>
  try_create(PF_LIFETIMEBOUND Engine& engine,
             log::LoggerRef logger = log::DiscardLogger{}) PF_NOEXCEPT {
    const SoundId id = engine.acquire();
    if (id.is_null()) return std::nullopt;
    return Sound{id, engine, logger};
  }

  [[nodiscard]] constexpr bool
  is_null() const PF_NOEXCEPT {
    return m_id.is_null();
  }

  [[nodiscard]] SoundStatus
  status() const PF_NOEXCEPT {
    if (m_id.is_null()) return SoundStatus::Expired;
    return m_engine->sound_status(m_id);
  }

  [[nodiscard]] PcmFormat
  format() const PF_NOEXCEPT {
    return m_engine->format();
  }

  /**
   *@brief Pre-play voice access; finish all writes before submitting Play
   *
   * The audio thread owns the voice once playing, so concurrent access is unsafe.
   */
  [[nodiscard]] Voice*
  voice() PF_NOEXCEPT {
    if (m_id.is_null()) return nullptr;
    return m_engine->voice(m_id);
  }

  [[nodiscard]] const Voice*
  voice() const PF_NOEXCEPT {
    if (m_id.is_null()) return nullptr;
    return m_engine->voice(m_id);
  }

  [[nodiscard]] bool
  submit_play_command(std::uint64_t start_frame = 0) PF_NOEXCEPT {
    if (m_id.is_null()) return false;
    return m_engine->submit_command(Command{
        .type = CommandType::Play,
        .id = m_id,
        .play = {.start_frame = start_frame},
    });
  }

  [[nodiscard]] bool
  submit_stop_command() PF_NOEXCEPT {
    if (m_id.is_null()) return false;
    return m_engine->submit_command(Command{
        .type = CommandType::Stop,
        .id = m_id,
        .play = {},
    });
  }

  [[nodiscard]] bool
  submit_set_gain_command(float gain) PF_NOEXCEPT {
    if (m_id.is_null()) return false;
    return m_engine->submit_command(Command{
        .type = CommandType::SetGain,
        .id = m_id,
        .set_gain = {.gain = gain},
    });
  }

  [[nodiscard]] bool
  submit_seek_command(std::uint64_t frame) PF_NOEXCEPT {
    if (m_id.is_null()) return false;
    return m_engine->submit_command(Command{
        .type = CommandType::Seek,
        .id = m_id,
        .seek = {.frame = frame},
    });
  }

  [[nodiscard]] bool
  submit_set_looping_command(bool looping) PF_NOEXCEPT {
    if (m_id.is_null()) return false;
    return m_engine->submit_command(Command{
        .type = CommandType::SetLooping,
        .id = m_id,
        .set_looping = {.looping = looping},
    });
  }

  PF_DELETE_COPY_CONSTRUCTOR(Sound);

  ~Sound() PF_NOEXCEPT { release_(); }

private:
  [[nodiscard]] static constexpr SoundId
  null_id() PF_NOEXCEPT {
    return {.slot = SoundId::invalid_slot, .generation = SoundId::invalid_generation};
  }

  Sound(SoundId id, PF_LIFETIMEBOUND Engine& engine, log::LoggerRef logger) PF_NOEXCEPT
    : m_id(id),
      m_engine(&engine),
      m_logger(logger) {}

  void
  release_() PF_NOEXCEPT {
    if (m_id.is_null()) return;
    if (m_engine->submit_command(Command{
            .type = CommandType::Release,
            .id = m_id,
            .play = {},
        })) {
      return;
    }
    try {
      m_logger.error("Failed to submit audio release command for slot {}", m_id.slot);
    }
    // NOLINTNEXTLINE(bugprone-empty-catch) - logging must not escape the destructor
    catch (...) {
    }
  }

  PF_READONLY_VAR(SoundId, m_id, id, null_id());

private:
  NonNull<Engine*> m_engine;
  log::LoggerRef m_logger;
};

} // namespace pf::audio
