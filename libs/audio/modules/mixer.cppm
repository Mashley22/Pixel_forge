module;

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <thread>
#include <vector>

#include <miniaudio.h>

#include <PixelForge/core/macros.hpp>

export module PixelForge.audio:mixer;

import PixelForge.core;
import PixelForge.containers;
import :decoder;
import :types;

export namespace pf::audio {

inline constexpr std::uint32_t max_voices = 32;
inline constexpr std::uint32_t max_frames_per_callback = 4096;
inline constexpr std::size_t command_capacity = 128;

enum class CommandType : std::uint8_t {
  Play,
  Stop,
  SetGain,
  SetLooping,
  Seek,
  Release,
};

struct AudioCommand {
  CommandType type{CommandType::Stop};
  std::uint32_t voice{0};
  float value{0.0f};
  ma_uint64 frames{0};
  bool flag{false};
};

/**
 *@brief Fixed voice pool and lock-free command handoff for audio rendering
 *
 * The control thread creates decoders and enqueues commands; the audio thread
 * processes commands and is the only thread that reads decoders. No callback
 * path allocates, throws, or blocks.
 */
// NOLINTNEXTLINE(clang-analyzer-optin.performance.Padding)
class Mixer {
public:
  explicit Mixer(const DecoderConfig& decoder_config, std::uint32_t channels)
    : m_decoder_config(decoder_config), m_channels(channels),
      m_scratch(static_cast<std::size_t>(max_frames_per_callback) * channels),
      m_commands(pf::Buffer::from(m_command_storage.data(), m_command_storage.size())
                     .as_objects<AudioCommand>(command_capacity)) {}

  ~Mixer() = default;

  Mixer(const Mixer&) = delete;
  Mixer&
  operator=(const Mixer&) = delete;
  Mixer(Mixer&&) = delete;
  Mixer&
  operator=(Mixer&&) = delete;

  std::uint32_t
  acquire_voice(const char* path) {
    for (std::uint32_t index = 0; index < max_voices; ++index) {
      Voice& voice = m_voices[index];
      bool expected = false;
      if (!voice.claimed.compare_exchange_strong(
              expected, true, std::memory_order_acq_rel)) {
        continue;
      }

      voice.busy.store(true, std::memory_order_release);
      while (voice.in_callback.load(std::memory_order_acquire)) {
        std::this_thread::yield();
      }

      try {
        voice.ready.store(false, std::memory_order_release);
        voice.owned_decoder.reset();
        voice.owned_decoder = std::make_unique<Decoder>(path, m_decoder_config);
        voice.decoder.store(voice.owned_decoder.get(), std::memory_order_release);
        voice.playing = false;
        voice.looping = false;
        voice.gain = 1.0f;
        voice.playing_observer.store(false, std::memory_order_release);
        voice.ready.store(true, std::memory_order_release);
      } catch (...) {
        voice.decoder.store(nullptr, std::memory_order_release);
        voice.ready.store(false, std::memory_order_release);
        voice.playing_observer.store(false, std::memory_order_release);
        voice.busy.store(false, std::memory_order_release);
        voice.claimed.store(false, std::memory_order_release);
        throw;
      }
      voice.busy.store(false, std::memory_order_release);
      return index;
    }
    throw AudioError(MA_OUT_OF_MEMORY, "audio voice pool exhausted");
  }

  void
  release_voice(std::uint32_t index) {
    AudioCommand command;
    command.type = CommandType::Release;
    command.voice = index;
    push_command_(command);
  }

  void
  play(std::uint32_t index) {
    set_observer_(index, true);
    push_command_(CommandType::Play, index);
  }

  void
  stop(std::uint32_t index) {
    set_observer_(index, false);
    push_command_(CommandType::Stop, index);
  }

  void
  set_gain(std::uint32_t index, float gain) {
    push_command_(CommandType::SetGain, index, gain);
  }

  void
  set_looping(std::uint32_t index, bool looping) {
    AudioCommand command;
    command.type = CommandType::SetLooping;
    command.voice = index;
    command.flag = looping;
    push_command_(command);
  }

  void
  seek(std::uint32_t index, ma_uint64 frame) {
    AudioCommand command;
    command.type = CommandType::Seek;
    command.voice = index;
    command.frames = frame;
    push_command_(command);
  }

  [[nodiscard]] bool
  voice_playing(std::uint32_t index) const PF_NOEXCEPT {
    return m_voices[index].playing_observer.load(std::memory_order_acquire);
  }

  void
  process_commands() PF_NOEXCEPT {
    if (m_consuming.test_and_set(std::memory_order_acquire)) {
      return;
    }
    while (const auto command = m_commands.try_pop()) {
      apply_command_(*command);
    }
    m_consuming.clear(std::memory_order_release);
  }

  void
  render(void* output, std::uint32_t frame_count) PF_NOEXCEPT {
    process_commands();

    auto* frames = static_cast<float*>(output);
    const std::size_t sample_count = static_cast<std::size_t>(frame_count) * m_channels;
    std::fill_n(frames, sample_count, 0.0f);

    const std::uint32_t render_frames = std::min(frame_count, max_frames_per_callback);
    for (std::uint32_t index = 0; index < max_voices; ++index) {
      Voice& voice = m_voices[index];
      voice.in_callback.store(true, std::memory_order_release);
      if (voice.busy.load(std::memory_order_acquire) ||
          !voice.ready.load(std::memory_order_acquire) || !voice.playing) {
        voice.in_callback.store(false, std::memory_order_release);
        continue;
      }

      Decoder* decoder = voice.decoder.load(std::memory_order_acquire);
      if (decoder != nullptr) {
        render_voice_(voice, *decoder, frames, render_frames);
      }
      voice.in_callback.store(false, std::memory_order_release);
    }
  }

  [[nodiscard]] ma_result
  poll_error() PF_NOEXCEPT {
    return m_error.exchange(MA_SUCCESS, std::memory_order_acq_rel);
  }

private:
  struct Voice {
    std::atomic<Decoder*> decoder{nullptr};
    std::atomic<bool> ready{false};
    std::atomic<bool> claimed{false};
    std::atomic<bool> busy{false};
    std::atomic<bool> in_callback{false};
    std::atomic<bool> playing_observer{false};
    std::unique_ptr<Decoder> owned_decoder;
    bool playing{false};
    bool looping{false};
    float gain{1.0f};
  };

  void
  push_command_(CommandType type, std::uint32_t index, float value = 0.0f) PF_NOEXCEPT {
    AudioCommand command;
    command.type = type;
    command.voice = index;
    command.value = value;
    push_command_(command);
  }

  void
  push_command_(const AudioCommand& command) PF_NOEXCEPT {
    if (!m_commands.try_push(command)) {
      record_error_(MA_BUSY);
    }
  }

  void
  set_observer_(std::uint32_t index, bool playing) PF_NOEXCEPT {
    m_voices[index].playing_observer.store(playing, std::memory_order_release);
  }

  void
  apply_command_(const AudioCommand& command) PF_NOEXCEPT {
    if (command.voice >= max_voices) {
      return;
    }

    Voice& voice = m_voices[command.voice];
    switch (command.type) {
    case CommandType::Play: {
      Decoder* decoder = voice.decoder.load(std::memory_order_acquire);
      if (decoder != nullptr) {
        record_error_(ma_decoder_seek_to_pcm_frame(decoder->native_handle(), 0));
      }
      voice.playing = true;
      voice.playing_observer.store(true, std::memory_order_release);
      break;
    }
    case CommandType::Stop:
      voice.playing = false;
      voice.playing_observer.store(false, std::memory_order_release);
      break;
    case CommandType::SetGain:
      voice.gain = command.value;
      break;
    case CommandType::SetLooping:
      voice.looping = command.flag;
      break;
    case CommandType::Seek: {
      Decoder* decoder = voice.decoder.load(std::memory_order_acquire);
      if (decoder != nullptr) {
        record_error_(
            ma_decoder_seek_to_pcm_frame(decoder->native_handle(), command.frames));
      }
      break;
    }
    case CommandType::Release:
      voice.playing = false;
      voice.playing_observer.store(false, std::memory_order_release);
      voice.ready.store(false, std::memory_order_release);
      voice.claimed.store(false, std::memory_order_release);
      break;
    }
  }

  void
  render_voice_(Voice& voice, Decoder& decoder, float* output, std::uint32_t frame_count)
      PF_NOEXCEPT {
    ma_uint64 frames_read = 0;
    const ma_result result =
        decoder.read_pcm_frames(m_scratch.data(), frame_count, &frames_read);

    if (result == MA_SUCCESS && frames_read > 0) {
      const std::size_t sample_count = static_cast<std::size_t>(frames_read) * m_channels;
      for (std::size_t sample = 0; sample < sample_count; ++sample) {
        output[sample] += m_scratch[sample] * voice.gain;
      }
      return;
    }

    if (result == MA_AT_END || (result == MA_SUCCESS && frames_read == 0)) {
      if (voice.looping) {
        record_error_(ma_decoder_seek_to_pcm_frame(decoder.native_handle(), 0));
      } else {
        voice.playing = false;
        voice.playing_observer.store(false, std::memory_order_release);
      }
      return;
    }

    record_error_(result);
  }

  void
  record_error_(ma_result result) PF_NOEXCEPT {
    if (result == MA_SUCCESS || result == MA_AT_END) {
      return;
    }
    ma_result expected = MA_SUCCESS;
    m_error.compare_exchange_strong(expected, result, std::memory_order_acq_rel);
  }

  DecoderConfig m_decoder_config;
  std::uint32_t m_channels;
  std::vector<float> m_scratch;
  alignas(AudioCommand)
      std::array<std::byte, sizeof(AudioCommand) * command_capacity> m_command_storage{};
  pf::adapters::SPSCRingQueue<AudioCommand> m_commands;
  std::atomic_flag m_consuming{};
  std::array<Voice, max_voices> m_voices{};
  std::atomic<ma_result> m_error{MA_SUCCESS};
};

} // namespace pf::audio
