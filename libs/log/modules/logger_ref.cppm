module;

#include <array>
#include <atomic>
#include <chrono>
#include <concepts>
#include <cstddef>
#include <format>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>

#include <PixelForge/core/macros.hpp>

export module PixelForge.logging:logger_ref;

import :record;

export namespace pf::log {

/**
 * @brief Non-owning type-erased reference to any @ref Backend_c
 *
 * Stores the object pointer and dispatch function pointers without
 * allocating. The referenced logger must outlive the LoggerRef.
 *
 * A wrapped backend may expose `min_level` as an instance or static member
 * or as an instance or static member function. Records below that threshold
 * are skipped before reaching the backend, and the formatting helpers skip
 * formatting when the requested level is below it. Backends without a
 * threshold always pass level filtering (equivalent to `Level::TRACE`).
 * Empty formatted messages are not dispatched.
 */
class LoggerRef {
public:
  static constexpr std::size_t message_buf_size = 512;

  template <Backend_c Backend>
    requires(std::same_as<std::remove_cv_t<Backend>, Backend> &&
             !std::same_as<std::remove_cvref_t<Backend>, LoggerRef>)
  // implicit, enables passing a backend directly to APIs taking LoggerRef
  // NOLINTNEXTLINE(cppcoreguidelines-explicit-constructor,misc-explicit-constructor)
  LoggerRef(Backend& backend) PF_NOEXCEPT
    : m_object(&backend),
      m_log([](void* object, const Record& record) {
        if constexpr (detail::has_min_level_v<Backend>) {
          if (record.level < detail::min_level_of(*static_cast<Backend*>(object))) {
            return;
          }
        }
        static_cast<Backend*>(object)->log(record);
      }),
      m_min_level(detail::has_min_level_v<Backend> ? &read_min_level_<Backend>
                                                   : nullptr) {}

  [[nodiscard]] Level
  min_level() const PF_NOEXCEPT {
    return m_min_level != nullptr ? m_min_level(m_object) : Level::TRACE;
  }

  [[nodiscard]] bool
  should_log(Level level) const PF_NOEXCEPT {
    return level >= min_level();
  }

  void
  log(const Record& record) const {
    m_log(m_object, record);
  }

  template <class... Args>
  void
  log(Level level, std::format_string<Args...> format, Args&&... args) const {
    if (!should_log(level)) return;

    std::array<char, message_buf_size> buffer{};
    const auto result = std::format_to_n(
        buffer.data(), message_buf_size, format, std::forward<Args>(args)...);
    const auto written = static_cast<std::size_t>(result.out - buffer.data());
    const auto required = static_cast<std::size_t>(result.size);
    if (required == 0) return;

    std::string overflow;
    std::string_view message{buffer.data(), written};
    if (required > written) {
      overflow = std::format(format, std::forward<Args>(args)...);
      message = overflow;
    }

    m_log(m_object,
          Record{.time = std::chrono::system_clock::now(),
                 .level = level,
                 .id = current_thread_id_(),
                 .msg = message});
  }

  template <class... Args>
  void
  trace(std::format_string<Args...> format, Args&&... args) const {
    log(Level::TRACE, format, std::forward<Args>(args)...);
  }

  template <class... Args>
  void
  debug(std::format_string<Args...> format, Args&&... args) const {
    log(Level::DEBUG, format, std::forward<Args>(args)...);
  }

  template <class... Args>
  void
  info(std::format_string<Args...> format, Args&&... args) const {
    log(Level::INFO, format, std::forward<Args>(args)...);
  }

  template <class... Args>
  void
  warning(std::format_string<Args...> format, Args&&... args) const {
    log(Level::WARNING, format, std::forward<Args>(args)...);
  }

  template <class... Args>
  void
  error(std::format_string<Args...> format, Args&&... args) const {
    log(Level::ERROR, format, std::forward<Args>(args)...);
  }

private:
  template <class Backend>
  static Level
  read_min_level_(void* object) PF_NOEXCEPT {
    return detail::min_level_of(*static_cast<Backend*>(object));
  }

  [[nodiscard]] static log_identifier
  current_thread_id_() PF_NOEXCEPT {
    static std::atomic<unsigned> next_id{1};
    thread_local const log_identifier id =
        static_cast<log_identifier>(next_id.fetch_add(1, std::memory_order_relaxed));
    return id;
  }

  void* m_object;
  void (*m_log)(void*, const Record&);
  Level (*m_min_level)(void*);
};

static_assert(Backend_c<LoggerRef>, "LoggerRef must satisfy Backend_c");

}
