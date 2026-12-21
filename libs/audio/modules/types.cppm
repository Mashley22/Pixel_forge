module;

#include <miniaudio.h>

#include <PixelForge/core/macros.hpp>

export module PixelForge.audio:types;

import PixelForge.core;

export namespace pf::audio {

/**
 *@brief miniaudio failure carrying the native ma_result
 */
class AudioError : public Exception {
public:
  AudioError(ma_result result, const char* message) PF_NOEXCEPT : Exception(message),
                                                                  m_result(result) {}

  [[nodiscard]] ma_result
  result() const PF_NOEXCEPT {
    return m_result;
  }

private:
  ma_result m_result;
};

/**
 *@brief Whether @p result represents success
 */
[[nodiscard]] constexpr bool
succeeded(ma_result result) PF_NOEXCEPT {
  return result == MA_SUCCESS;
}

/**
 *@brief Throw AudioError with miniaudio's description unless @p result succeeded
 */
constexpr void
throw_on_failure(ma_result result) {
  if (!succeeded(result)) {
    throw AudioError(result, ma_result_description(result));
  }
}

} // namespace pf::audio
