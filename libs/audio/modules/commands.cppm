module;

#include <cstdint>
#include <limits>
#include <type_traits>

#include <PixelForge/core/macros.hpp>

export module PixelForge.audio:commands;

import PixelForge.core;

export namespace pf::audio {

/**
 *@brief Stable handle identifying a voice slot; generation invalidates stale handles
 */
struct SoundId {
  static constexpr std::uint32_t invalid_slot = std::numeric_limits<std::uint32_t>::max();
  static constexpr std::uint32_t invalid_generation =
      std::numeric_limits<std::uint32_t>::max();

  std::uint32_t slot{};
  std::uint32_t generation{};

  [[nodiscard]] constexpr bool
  is_null() const PF_NOEXCEPT {
    return slot == invalid_slot || generation == invalid_generation;
  }

  bool
  operator==(const SoundId&) const = default;
};

/**
 *@brief Control-to-audio-thread command kind for active sounds
 */
enum class CommandType : std::uint8_t {
  Play,
  Stop,
  SetGain,
  Seek,
  SetLooping,
  SetGlobalGain,
  // Stop playback, invalidate the handle, and return the slot to the free list
  Release
};

/**
 *@brief Tagged trivially copyable playback-control command for the
 *        preallocated SPSC ring
 *
 * Only the union member matching @ref type is meaningful. Decoded PCM is
 * published separately by the control thread as an immutable descriptor;
 * commands only control playback state.
 */
struct Command {
  /**
   *@brief 0 starts the voice at callback frame 0
   */
  struct Play {
    std::uint64_t start_frame{0};
  };

  struct SetGain {
    float gain{1.0F};
  };

  struct Seek {
    std::uint64_t frame{0};
  };

  struct SetLooping {
    bool looping{false};
  };

  CommandType type{CommandType::Stop};
  SoundId id{};

  union {
    Play play{};
    SetGain set_gain;
    Seek seek;
    SetLooping set_looping;
    SetGain set_global_gain;
  };
};

static_assert(std::is_trivially_copyable_v<SoundId>);
static_assert(std::is_trivially_copyable_v<Command>);
static_assert(std::is_trivially_copyable_v<Command::Play>);
static_assert(std::is_trivially_copyable_v<Command::SetGain>);
static_assert(std::is_trivially_copyable_v<Command::Seek>);
static_assert(std::is_trivially_copyable_v<Command::SetLooping>);

} // namespace pf::audio
