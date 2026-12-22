module;

#include <cstdint>
#include <type_traits>

export module PixelForge.audio:commands;

import PixelForge.core;

export namespace pf::audio {

/**
 *@brief Stable handle identifying a voice slot; generation invalidates stale handles
 */
struct SoundId {
  std::uint32_t slot{};
  std::uint32_t generation{};

  bool
  operator==(const SoundId&) const = default;
};

/**
 *@brief Control-to-audio-thread command kind
 */
enum class CommandType : std::uint8_t {
  LoadPcm,
  LoadDecoder,
  Play,
  Stop,
  SetGain,
  Seek,
  SetLooping,
  Release,
};

/**
 *@brief Tagged trivially copyable command for the preallocated SPSC ring
 *
 * Only the union member matching @ref type is meaningful.
 */
struct Command {
  /**
   *@brief Decoded PCM the voice slot should render; Engine-internal, never
   *        caller memory
   *
   * @a source points into Engine-owned decoded PCM of @a frame_count
   * frames. The audio thread learns what to render only through this
   * payload.
   */
  struct LoadPcm {
    const void* source{nullptr};
    std::uint64_t frame_count{0};
  };

  /**
   *@brief Streaming decoder the voice slot should render; ownership
   *        transfers to Engine
   *
   * @a source is a decoder handle; the decoder reports its own length and
   * format.
   */
  struct LoadDecoder {
    const void* source{nullptr};
  };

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
    LoadPcm load_pcm{};
    LoadDecoder load_decoder;
    Play play;
    SetGain set_gain;
    Seek seek;
    SetLooping set_looping;
  };
};

static_assert(std::is_trivially_copyable_v<SoundId>);
static_assert(std::is_trivially_copyable_v<Command>);
static_assert(std::is_trivially_copyable_v<Command::LoadPcm>);
static_assert(std::is_trivially_copyable_v<Command::LoadDecoder>);
static_assert(std::is_trivially_copyable_v<Command::Play>);
static_assert(std::is_trivially_copyable_v<Command::SetGain>);
static_assert(std::is_trivially_copyable_v<Command::Seek>);
static_assert(std::is_trivially_copyable_v<Command::SetLooping>);

} // namespace pf::audio
