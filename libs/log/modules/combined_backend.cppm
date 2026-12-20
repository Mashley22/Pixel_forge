module;

#include <tuple>
#include <utility>

export module PixelForge.logging:backend.combined;

import :record;

import PixelForge.core;

export namespace pf::log {

/**
 *@brief Fans a single Record out to several backends
 *
 * Each backend is stored by reference, so the combined backend never
 * copies or moves the (possibly non-movable) backends it aggregates.
 * Backends exposing a `min_level` member or static are skipped before
 * their `log()` is invoked, avoiding formatting work for records they
 * would discard. Backends without `min_level` are always invoked.
 *
 *@note satisfies Backend_c
 */
template <class... Backends>
struct CombinedBackend {
  std::tuple<Backends&...> backends;

  explicit CombinedBackend(Backends&... bs) : backends(bs...) {}

  ~CombinedBackend() = default;

  CombinedBackend(const CombinedBackend&) = delete;
  CombinedBackend(CombinedBackend&&) = delete;
  CombinedBackend&
  operator=(const CombinedBackend&) = delete;
  CombinedBackend&
  operator=(CombinedBackend&&) = delete;

  void
  log(const Record& record) {
    std::apply([&record](Backends&... bs) { (log_one_(bs, record), ...); }, backends);
  }

private:
  template <class Backend>
  static void
  log_one_(Backend& backend, const Record& record) {
    if constexpr (requires { record.level < backend.min_level; }) {
      if (record.level < backend.min_level) return;
    } else if constexpr (requires { record.level < Backend::min_level; }) {
      if (record.level < Backend::min_level) return;
    } else if constexpr (requires { record.level < backend.min_level(); }) {
      if (record.level < backend.min_level()) return;
    } else if constexpr (requires { record.level < Backend::min_level(); }) {
      if (record.level < Backend::min_level()) return;
    }
    backend.log(record);
  }
};

}
