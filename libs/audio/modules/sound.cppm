module;

#include <miniaudio.h>

#include <PixelForge/core/macros.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>

export module PixelForge.audio:sound;

import PixelForge.core;

import :types;
import :dispatch;
import :decoder;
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

  /**
   *@brief Decode @p decoder into this sound's pre-play voice frames
   *
   * @p decoder must be configured with format() matching this engine's format.
   * Returns the frames loaded, capped by the engine's frames_per_voice().
   * Finish all writes and have no pending Play command before calling load;
   * the audio thread owns the voice once playing.
   */
  [[nodiscard]] std::uint64_t
  load(Decoder& decoder) {
    PF_REQUIRE(!m_id.is_null(), "cannot load into a null sound");
    PF_REQUIRE(m_engine->sound_status(m_id) == SoundStatus::NotPlaying,
               "cannot load into a playing sound");
    PF_REQUIRE(decoder.format() == m_engine->format(),
               "decoder format must match the engine format");
    Voice* const target = m_engine->voice(m_id);
    PF_REQUIRE(target != nullptr, "sound slot is no longer valid");

    ma_result error = MA_SUCCESS;
    const std::uint64_t loaded = dispatch_pcm_format(
        m_engine->format(), [&]<PcmFormat::Type TFormat, std::uint32_t TChannels>() {
          const std::size_t capacity = m_engine->frames_per_voice();
          target->frame_count = capacity;
          const auto frames = target->frame_span<TFormat, TChannels>();
          std::size_t read = 0;
          while (read < capacity) {
            auto result = decoder.read_pcm_frames(frames.subspan(read));
            if (!result.has_value()) {
              if (result.error() != MA_AT_END) error = result.error();
              break;
            }
            if (*result == 0U) break;
            read += static_cast<std::size_t>(*result);
          }
          target->frame_count = read;
          return static_cast<std::uint64_t>(read);
        });
    throw_on_failure(error);
    return loaded;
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
