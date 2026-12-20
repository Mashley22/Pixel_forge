module;

#include <chrono>
#include <concepts>
#include <cstdint>
#include <format>
#include <string_view>

#include <PixelForge/core/macros.hpp>

export module PixelForge.core:log.record;

export namespace pf::log {

#define PF_DEFAULT_LOG_LEVEL_LIST          \
  PF_LOG_LEVEL_X_MACRO(TRACE, 0, "TRC")    \
  PF_LOG_LEVEL_X_MACRO(DEBUG, 10, "DBG")   \
  PF_LOG_LEVEL_X_MACRO(INFO, 20, "INF")    \
  PF_LOG_LEVEL_X_MACRO(WARNING, 30, "WRN") \
  PF_LOG_LEVEL_X_MACRO(ERROR, 40, "ERR")

using level_t = std::uint8_t;

using log_identifier = std::uint8_t;

enum class Level : level_t {
#define PF_LOG_LEVEL_X_MACRO(name, val, str) name = (val),
  PF_DEFAULT_LOG_LEVEL_LIST
#undef PF_LOG_LEVEL_X_MACRO
};

[[nodiscard]] constexpr const char*
to_str(const Level& lvl) PF_NOEXCEPT {
#define PF_LOG_LEVEL_X_MACRO(name, val, str) \
  case Level::name:                          \
    return str;

  switch (lvl) {
    PF_DEFAULT_LOG_LEVEL_LIST
  default:
    return "UKN"; // need to change this at some point
  }
#undef PF_LOG_LEVEL_X_MACRO
}

struct Record {
  std::chrono::system_clock::time_point time;
  Level level;
  log_identifier id;
  std::string_view msg;
};

}

template <>
struct std::formatter<pf::log::Level> : std::formatter<std::string_view> {
  auto
  format(pf::log::Level level, std::format_context& ctx) const {
    return std::formatter<std::string_view>::format(pf::log::to_str(level), ctx);
  }
};

export namespace pf::log {

// kept as string_view so backends can pass it through pf::fmt without
// clashing with its template argument deduction

constexpr std::string_view default_format =
    "[{:%Y-%m-%d %H:%M:%S}] [{:>3}] [thread-{:02X}] {}";

template <class LoggerBackend>
concept Backend_c = requires(LoggerBackend& logger, const Record& record) {
  { logger.log(record) } -> std::same_as<void>;
};

namespace detail {

template <class Backend>
inline constexpr bool has_min_level_v =
    requires(Backend& backend) { static_cast<Level>(backend.min_level); } ||
    requires { static_cast<Level>(Backend::min_level); } ||
    requires(Backend& backend) { static_cast<Level>(backend.min_level()); } ||
    requires { static_cast<Level>(Backend::min_level()); };

template <class Backend>
[[nodiscard]] constexpr Level
min_level_of(Backend& backend) PF_NOEXCEPT {
  if constexpr (requires { static_cast<Level>(backend.min_level); }) {
    return static_cast<Level>(backend.min_level);
  } else if constexpr (requires { static_cast<Level>(Backend::min_level); }) {
    return static_cast<Level>(Backend::min_level);
  } else if constexpr (requires { static_cast<Level>(backend.min_level()); }) {
    return static_cast<Level>(backend.min_level());
  } else if constexpr (requires { static_cast<Level>(Backend::min_level()); }) {
    return static_cast<Level>(Backend::min_level());
  } else {
    return Level::TRACE;
  }
}

}

}
