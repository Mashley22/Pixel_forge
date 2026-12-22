module;

#include <array>
#include <cstddef>
#include <span>

#include <miniaudio.h>

#include <PixelForge/core/macros.hpp>

export module PixelForge.audio:context;

import PixelForge.core;
import :types;

export namespace pf::audio {

/**
 *@brief Context configuration; default-valued fields select miniaudio defaults
 */
struct ContextConfig {
  // Empty means miniaudio's default backend priority order.
  std::span<const Backend> backends;
  // Shorthand for a backend list containing only Backend::Null.
  bool null_backend{false};
};

/**
 *@brief Owning handle to a miniaudio context
 *
 * Construction initializes the context; destruction uninitializes it. The
 * context owns backend state with self-references, so owners are singular:
 * neither copying nor moving is supported.
 */
class Context {
public:
  explicit Context(const ContextConfig& config = {}) {
    if (config.null_backend) {
      const ma_backend backends[] = {ma_backend_null};
      throw_on_failure(from_native(ma_context_init(backends, 1, nullptr, &m_context)));
    } else if (!config.backends.empty()) {
      std::array<ma_backend, MA_BACKEND_COUNT> native_backends{};
      PF_REQUIRE(config.backends.size() <= native_backends.size(),
                 "too many backends requested");
      for (std::size_t i = 0; i < config.backends.size(); ++i) {
        native_backends[i] = to_native(config.backends[i]);
      }
      throw_on_failure(
          from_native(ma_context_init(native_backends.data(),
                                      static_cast<ma_uint32>(config.backends.size()),
                                      nullptr,
                                      &m_context)));
    } else {
      throw_on_failure(from_native(ma_context_init(nullptr, 0, nullptr, &m_context)));
    }
  }

  ~Context() PF_NOEXCEPT { ma_context_uninit(&m_context); }

  Context(const Context&) = delete;
  Context&
  operator=(const Context&) = delete;
  Context(Context&&) = delete;
  Context&
  operator=(Context&&) = delete;

  /**
   *@brief Raw miniaudio context handle
   */
  [[nodiscard]] ma_context*
  native_handle() PF_NOEXCEPT {
    return &m_context;
  }

  /**
   *@brief Raw miniaudio context handle
   */
  [[nodiscard]] const ma_context*
  native_handle() const PF_NOEXCEPT {
    return &m_context;
  }

private:
  ma_context m_context{};
};

} // namespace pf::audio
