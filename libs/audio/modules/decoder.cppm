module;

#include <cstddef>
#include <cstdint>

#include <miniaudio.h>

#include <PixelForge/core/macros.hpp>

export module PixelForge.audio:decoder;

import PixelForge.core;
import :types;

export namespace pf::audio {

/**
 *@brief Requested PCM format for decoded audio
 */
struct DecoderConfig {
  ma_format format{ma_format_f32};
  std::uint32_t channels{2};
  // NOLINTNEXTLINE(cppcoreguidelines-avoid-magic-numbers) — conventional default rate
  std::uint32_t sample_rate{48000};
};

/**
 *@brief Owning decoder for a file or in-memory encoded audio
 *
 * Decoders are not thread safe; only one thread may read or seek at a time.
 */
class Decoder {
public:
  explicit Decoder(const char* path, const DecoderConfig& config = {}) {
    const ma_decoder_config native_config = native_(config);
    throw_on_failure(ma_decoder_init_file(path, &native_config, &m_decoder));
  }

  Decoder(const void* data, std::size_t size, const DecoderConfig& config = {}) {
    const ma_decoder_config native_config = native_(config);
    throw_on_failure(ma_decoder_init_memory(data, size, &native_config, &m_decoder));
  }

  ~Decoder() PF_NOEXCEPT { ma_decoder_uninit(&m_decoder); }

  Decoder(const Decoder&) = delete;
  Decoder&
  operator=(const Decoder&) = delete;
  Decoder(Decoder&&) = delete;
  Decoder&
  operator=(Decoder&&) = delete;

  [[nodiscard]] ma_result
  read_pcm_frames(void* frames_out,
                  ma_uint64 frame_count,
                  ma_uint64* frames_read) PF_NOEXCEPT {
    return ma_decoder_read_pcm_frames(&m_decoder, frames_out, frame_count, frames_read);
  }

  void
  seek_to_pcm_frame(ma_uint64 frame_index) {
    throw_on_failure(ma_decoder_seek_to_pcm_frame(&m_decoder, frame_index));
  }

  [[nodiscard]] ma_uint64
  length_in_pcm_frames() {
    ma_uint64 length = 0;
    throw_on_failure(ma_decoder_get_length_in_pcm_frames(&m_decoder, &length));
    return length;
  }

  [[nodiscard]] ma_uint64
  cursor_in_pcm_frames() {
    ma_uint64 cursor = 0;
    throw_on_failure(ma_decoder_get_cursor_in_pcm_frames(&m_decoder, &cursor));
    return cursor;
  }

  [[nodiscard]] ma_decoder*
  native_handle() PF_NOEXCEPT {
    return &m_decoder;
  }

  [[nodiscard]] const ma_decoder*
  native_handle() const PF_NOEXCEPT {
    return &m_decoder;
  }

private:
  [[nodiscard]] static ma_decoder_config
  native_(const DecoderConfig& config) PF_NOEXCEPT {
    return ma_decoder_config_init(config.format, config.channels, config.sample_rate);
  }

  // Zeroed storage is filled by ma_decoder_init*.
  // NOLINTNEXTLINE(bugprone-invalid-enum-default-initialization)
  ma_decoder m_decoder{};
};

} // namespace pf::audio
