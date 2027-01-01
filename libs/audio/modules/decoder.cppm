module;

#include <cstddef>
#include <cstdint>
#include <expected>
#include <span>

#include <miniaudio.h>

#include <PixelForge/core/macros.hpp>

export module PixelForge.audio:decoder;

import PixelForge.core;
import :types;

export namespace pf::audio {

/**
 *@brief Owning decoder for a file or in-memory encoded audio
 *
 * Decoders are not thread safe; only one thread may read or seek at a time.
 */
class Decoder {
public:
  explicit Decoder(const char* path, const PcmFormat& format = {}) : m_format(format) {
    const ma_decoder_config native_config = native_(format);
    throw_on_failure(ma_decoder_init_file(path, &native_config, &m_decoder));
    resolve_format_();
  }

  Decoder(const void* data, std::size_t size, const PcmFormat& format = {})
    : m_format(format) {
    const ma_decoder_config native_config = native_(format);
    throw_on_failure(ma_decoder_init_memory(data, size, &native_config, &m_decoder));
    resolve_format_();
  }

  ~Decoder() PF_NOEXCEPT { ma_decoder_uninit(&m_decoder); }

  Decoder(const Decoder&) = delete;
  Decoder&
  operator=(const Decoder&) = delete;
  Decoder(Decoder&&) = delete;
  Decoder&
  operator=(Decoder&&) = delete;

  /**
   *@brief Decode into interleaved @p frames_out; returns frames read or ma_result
   *
   * The frame format and channel count must match the decoder's configured
   * PcmFormat, otherwise MA_INVALID_ARGS is returned.
   */
  template <PcmFormat::Type TFormat, std::uint32_t TChannels, std::size_t TExtent>
  [[nodiscard]] std::expected<std::uint64_t, ma_result>
  read_pcm_frames(std::span<PcmFrame<TFormat, TChannels>, TExtent> frames_out)
      PF_NOEXCEPT {
    if (TFormat != m_format.type || TChannels != m_format.channels) {
      return std::unexpected(MA_INVALID_ARGS);
    }
    ma_uint64 native_frames_read = 0;
    const ma_result result =
        ma_decoder_read_pcm_frames(&m_decoder,
                                   frames_out.data(),
                                   static_cast<ma_uint64>(frames_out.size()),
                                   &native_frames_read);
    if (!succeeded(result)) {
      return std::unexpected(result);
    }
    return static_cast<std::uint64_t>(native_frames_read);
  }

  void
  seek_to_pcm_frame(std::uint64_t frame_index) {
    throw_on_failure(
        ma_decoder_seek_to_pcm_frame(&m_decoder, static_cast<ma_uint64>(frame_index)));
  }

  [[nodiscard]] std::uint64_t
  length_in_pcm_frames() {
    ma_uint64 length = 0;
    throw_on_failure(ma_decoder_get_length_in_pcm_frames(&m_decoder, &length));
    return length;
  }

  [[nodiscard]] std::uint64_t
  cursor_in_pcm_frames() {
    ma_uint64 cursor = 0;
    throw_on_failure(ma_decoder_get_cursor_in_pcm_frames(&m_decoder, &cursor));
    return cursor;
  }

  [[nodiscard]] PcmFormat
  format() const PF_NOEXCEPT {
    return m_format;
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
  void
  resolve_format_() {
    if (m_format.type != PcmFormat::Type::Unknown && m_format.channels != 0) {
      return;
    }
    ma_format native_format = ma_format_unknown;
    ma_uint32 channels = 0;
    ma_uint32 sample_rate = 0;
    throw_on_failure(ma_decoder_get_data_format(
        &m_decoder, &native_format, &channels, &sample_rate, nullptr, 0));
    m_format = {.type = from_native(native_format),
                .channels = channels,
                .sample_rate = sample_rate};
  }

  [[nodiscard]] static ma_decoder_config
  native_(const PcmFormat& format) PF_NOEXCEPT {
    return ma_decoder_config_init(to_native(format), format.channels, format.sample_rate);
  }

  PcmFormat m_format;

  // Zeroed storage is filled by ma_decoder_init*.
  // NOLINTNEXTLINE(bugprone-invalid-enum-default-initialization)
  ma_decoder m_decoder{};
};

} // namespace pf::audio
