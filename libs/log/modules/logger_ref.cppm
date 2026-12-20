module;

#include <chrono>
#include <concepts>
#include <cstddef>
#include <format>
#include <functional>
#include <string>
#include <thread>
#include <type_traits>
#include <utility>

#include <PixelForge/core/macros.hpp>

export module PixelForge.logging:logger_ref;

import :record;

export namespace pf::log {

/**
 * @brief Non-owning type-erased reference to any @ref Backend_c
 *
 * Stores the object pointer and a log dispatch function pointer without
 * allocating. The referenced logger must outlive the LoggerRef.
 */
class LoggerRef {
public:
  template <Backend_c Backend>
    requires(!std::same_as<std::remove_cvref_t<Backend>, LoggerRef>)
  // implicit, enables passing a backend directly to APIs taking LoggerRef
  // NOLINTNEXTLINE(cppcoreguidelines-explicit-constructor,misc-explicit-constructor)
  LoggerRef(Backend& backend) PF_NOEXCEPT
    : m_object(&backend),
      m_log([](void* object, const Record& record) {
        static_cast<Backend*>(object)->log(record);
      }),
      m_min_level(has_min_level_v<Backend> ? &read_min_level_<Backend> : nullptr) {}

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
    if (!should_log(record.level)) return;
    m_log(m_object, record);
  }

  template <class... Args>
  void
  log(Level level, std::format_string<Args...> format, Args&&... args) const {
    if (!should_log(level)) return;

    const std::string message = std::format(format, std::forward<Args>(args)...);
    log(Record{.time = std::chrono::system_clock::now(),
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
  static constexpr bool has_min_level_v =
      requires(Backend& backend) { backend.min_level; } ||
      requires { Backend::min_level; } ||
      requires(Backend& backend) { backend.min_level(); } ||
      requires { Backend::min_level(); };

  template <class Backend>
  static Level
  read_min_level_(void* object) PF_NOEXCEPT {
    Backend& backend = *static_cast<Backend*>(object);
    if constexpr (requires { backend.min_level; }) {
      return static_cast<Level>(backend.min_level);
    } else if constexpr (requires { Backend::min_level; }) {
      return static_cast<Level>(Backend::min_level);
    } else if constexpr (requires { backend.min_level(); }) {
      return static_cast<Level>(backend.min_level());
    } else if constexpr (requires { Backend::min_level(); }) {
      return static_cast<Level>(Backend::min_level());
    } else {
      return Level::TRACE;
    }
  }

  [[nodiscard]] static log_identifier
  current_thread_id_() {
    return static_cast<log_identifier>(
        std::hash<std::thread::id>{}(std::this_thread::get_id()));
  }

  void* m_object;
  void (*m_log)(void*, const Record&);
  Level (*m_min_level)(void*);
};

}
