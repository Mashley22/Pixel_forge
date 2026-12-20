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

  /**
   * @brief Minimum level any stored backend accepts
   *
   * Folds the per-backend thresholds; a backend without a threshold makes
   * the combined minimum @ref Level::TRACE.
   */
  [[nodiscard]] Level
  min_level() {
    Level result = Level::TRACE;
    bool initialized = false;
    const auto fold = [&result, &initialized](auto& backend) {
      const Level backend_level = detail::min_level_of(backend);
      if (!initialized || backend_level < result) {
        result = backend_level;
        initialized = true;
      }
    };
    std::apply([&fold](Backends&... bs) { (fold(bs), ...); }, backends);
    return result;
  }

private:
  template <class Backend>
  static void
  log_one_(Backend& backend, const Record& record) {
    if constexpr (detail::has_min_level_v<Backend>) {
      if (record.level < detail::min_level_of(backend)) return;
    }
    backend.log(record);
  }
};

}
