module;

#include <array>
#include <atomic>
#include <chrono>
#include <concepts>
#include <cstddef>
#include <format>
#include <span>
#include <string_view>
#include <type_traits>
#include <utility>

#include <PixelForge/core/macros.hpp>

export module PixelForge.core:log.logger_ref;

import :log.record;
import :utils;

export namespace pf::log {

struct DiscardLogger {};

/**
 * @brief Non-owning type-erased reference to any @ref Backend_c
 *
 * Stores the object pointer and dispatch function pointers without
 * allocating. The referenced logger must outlive the LoggerRef.
 *
 * A wrapped backend may expose `min_level` as an instance or static member
 * or as an instance or static member function. The threshold is captured when
 * the LoggerRef is constructed; `min_level()` and `should_log()` keep that
 * value even if the backend's threshold later changes. Construct a new
 * LoggerRef to observe a new threshold. Backends without a threshold always
 * pass level filtering (equivalent to `Level::Trace`). Records below the
 * captured threshold are skipped before reaching the backend, and formatting
 * helpers skip formatting for them too.
 * Formatting helpers use a fixed stack buffer and never allocate; messages
 * are truncated to @ref message_buf_size. Empty formatted messages are not
 * dispatched.
 */
class LoggerRef {
public:
  static constexpr std::size_t message_buf_size = 512;

  template <Backend_c Backend>
    requires(std::same_as<std::remove_cv_t<Backend>, Backend> &&
             !std::same_as<std::remove_cvref_t<Backend>, LoggerRef>)
  // implicit, enables passing a backend directly to APIs taking LoggerRef
  // NOLINTNEXTLINE(cppcoreguidelines-explicit-constructor,misc-explicit-constructor)
  LoggerRef(Backend& backend PF_LIFETIMEBOUND) PF_NOEXCEPT
    : m_object(&backend),
      m_log([](void* object, const Record& record, Level min_level) {
        if (record.level < min_level) return;
        static_cast<Backend*>(object)->log(record);
      }),
      m_min_level(detail::min_level_of(backend)) {}

  // implicit, enables passing DiscardLogger directly to APIs taking LoggerRef
  // NOLINTNEXTLINE(cppcoreguidelines-explicit-constructor,misc-explicit-constructor)
  LoggerRef([[maybe_unused]] const DiscardLogger& discard) PF_NOEXCEPT
    : m_object(nullptr),
      m_log([]([[maybe_unused]] void* object,
               [[maybe_unused]] const Record& record,
               [[maybe_unused]] Level min_level) {}),
      m_min_level(Level::Error) {}

  [[nodiscard]] Level
  min_level() const PF_NOEXCEPT {
    return m_min_level;
  }

  [[nodiscard]] bool
  should_log(Level level) const PF_NOEXCEPT {
    return level >= min_level();
  }

  void
  log(const Record& record) const {
    m_log(m_object, record, m_min_level);
  }

  template <class... Args>
  void
  log(Level level, std::format_string<Args...> format, Args&&... args) const {
    if (!should_log(level)) return;

    std::array<char, message_buf_size> buffer{};
    const std::size_t written = pf::fmt(std::span<char>{buffer.data(), buffer.size()},
                                        format,
                                        std::forward<Args>(args)...);
    if (written == 0) return;

    m_log(m_object,
          Record{.time = std::chrono::system_clock::now(),
                 .level = level,
                 .id = current_thread_id_(),
                 .msg = std::string_view{buffer.data(), written}},
          m_min_level);
  }

  template <class... Args>
  void
  trace(std::format_string<Args...> format, Args&&... args) const {
    log(Level::Trace, format, std::forward<Args>(args)...);
  }

  template <class... Args>
  void
  debug(std::format_string<Args...> format, Args&&... args) const {
    log(Level::Debug, format, std::forward<Args>(args)...);
  }

  template <class... Args>
  void
  info(std::format_string<Args...> format, Args&&... args) const {
    log(Level::Info, format, std::forward<Args>(args)...);
  }

  template <class... Args>
  void
  warning(std::format_string<Args...> format, Args&&... args) const {
    log(Level::Warning, format, std::forward<Args>(args)...);
  }

  template <class... Args>
  void
  error(std::format_string<Args...> format, Args&&... args) const {
    log(Level::Error, format, std::forward<Args>(args)...);
  }

private:
  [[nodiscard]] static log_identifier
  current_thread_id_() PF_NOEXCEPT {
    static std::atomic<unsigned> next_id{1};
    thread_local const log_identifier id =
        static_cast<log_identifier>(next_id.fetch_add(1, std::memory_order_relaxed));
    return id;
  }

  void* m_object;
  void (*m_log)(void*, const Record&, Level);
  Level m_min_level;
};

static_assert(Backend_c<LoggerRef>, "LoggerRef must satisfy Backend_c");

}
