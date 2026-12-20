module;

#include <PixelForge/core/macros.hpp>

export module PixelForge.alloc:exception;

import PixelForge.core;

export namespace pf::alloc {

/**
 *@brief Operating-system error raised by allocator operations
 *
 * Carries the native OS error code alongside the PixelForge exception message.
 */
class SystemError : public Exception {
public:
  SystemError(int error_code, const char* what) PF_NOEXCEPT : Exception(what),
                                                              m_error_code(error_code) {}

  [[nodiscard]] int
  error_code() const PF_NOEXCEPT {
    return m_error_code;
  }

private:
  int m_error_code;
};

} // namespace pf::alloc
