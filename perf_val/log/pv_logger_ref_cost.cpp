import Benchpp;
import PixelForge.core;

#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <format>
#include <iostream>
#include <span>
#include <string_view>
#include <utility>

#include <PixelForge/core/macros.hpp>

#include <catch2/catch_all.hpp>

// Compares the two candidate worker designs for log dispatch:
//   - templated worker holding a CombinedBackend<...> by value (static dispatch)
//   - worker holding a LoggerRef (type-erased dispatch through two function
//     pointers; min_level is read from the backend at call time)
//
// Both workers emit identical Records through an identical CountingBackend, so
// the difference in ns/op is the type-erasure overhead. The formatted case also
// includes clock + formatting work, which dominates; both sides source the
// record id from a thread-local counter. The record-only case isolates dispatch,
// and the filtered case measures the level gate alone.

namespace pf::log {

namespace {

constexpr std::size_t run_count = 5;
constexpr std::size_t warmup_divisor = 8;
constexpr std::size_t emit_iterations = 2'000'000;
constexpr std::size_t dispatch_iterations = 20'000'000;
constexpr std::size_t filtered_iterations = 40'000'000;

struct CountingBackend {
  volatile Level min_level{Level::Trace};
  std::uint64_t calls{0};
  std::uint64_t bytes{0};

  // Out of line so neither loop can fold the dispatch into counter updates.
  PF_NOINLINE_FUNC void
  log(const Record& record) PF_NOEXCEPT {
    ++calls;
    bytes += record.msg.size();
  }
};

static_assert(Backend_c<CountingBackend>);

// Mirrors LoggerRef::current_thread_id_ so the formatted path does the same
// thread-local work on both sides.
[[nodiscard]] log_identifier
benchmark_thread_id() PF_NOEXCEPT {
  static std::atomic<unsigned> next{1};
  thread_local const log_identifier id =
      static_cast<log_identifier>(next.fetch_add(1, std::memory_order_relaxed));
  return id;
}

template <class... Backends>
struct TemplatedWorker {
  CombinedBackend<Backends...> logger;

  explicit TemplatedWorker(Backends&... backends) : logger(backends...) {}

  template <class... Args>
  void
  emit(Level level, std::format_string<Args...> format, Args&&... args) {
    if (level < logger.min_level()) return;

    std::array<char, LoggerRef::message_buf_size> buffer{};
    const std::size_t written = pf::fmt(std::span<char>{buffer.data(), buffer.size()},
                                        format,
                                        std::forward<Args>(args)...);
    if (written == 0) return;

    logger.log(Record{.time = std::chrono::system_clock::now(),
                      .level = level,
                      .id = benchmark_thread_id(),
                      .msg = std::string_view{buffer.data(), written}});
  }

  void
  dispatch(const Record& record) {
    logger.log(record);
  }

  [[nodiscard]] bool
  should_log(Level level) {
    return level >= logger.min_level();
  }
};

struct TypeErasedWorker {
  LoggerRef logger;

  template <class Backend>
    requires Backend_c<Backend>
  explicit TypeErasedWorker(Backend& backend) : logger(backend) {}

  template <class... Args>
  void
  emit(Level level, std::format_string<Args...> format, Args&&... args) {
    logger.log(level, format, std::forward<Args>(args)...);
  }

  void
  dispatch(const Record& record) {
    logger.log(record);
  }

  [[nodiscard]] bool
  should_log(Level level) {
    return logger.should_log(level);
  }
};

template <class Worker>
PF_NOINLINE_FUNC std::uint64_t
emit_loop(Worker& worker, CountingBackend& backend, std::size_t iterations) {
  backend.calls = 0;
  backend.bytes = 0;
  for (std::size_t i = 0; i < iterations; ++i) {
    worker.emit(Level::Info, "tick {}", i);
  }
  return backend.calls + backend.bytes;
}

template <class Worker>
PF_NOINLINE_FUNC std::uint64_t
dispatch_loop(Worker& worker, CountingBackend& backend, std::size_t iterations) {
  backend.calls = 0;
  backend.bytes = 0;
  const Record record{.time = std::chrono::system_clock::time_point{},
                      .level = Level::Info,
                      .id = 1,
                      .msg = std::string_view{"dispatch"}};
  for (std::size_t i = 0; i < iterations; ++i) {
    worker.dispatch(record);
  }
  return backend.calls + backend.bytes;
}

template <class Worker>
PF_NOINLINE_FUNC std::uint64_t
filter_loop(Worker& worker, std::size_t iterations) {
  std::uint64_t accepted = 0;
  for (std::size_t i = 0; i < iterations; ++i) {
    accepted += static_cast<std::uint64_t>(worker.should_log(Level::Trace));
  }
  return accepted;
}

struct Timed {
  std::uint64_t sink{0};
  double ns_per_op{0.0};
};

template <class LoopFn>
[[nodiscard]] Timed
time_loop(LoopFn&& loop, std::size_t iterations) {
  (void) loop(iterations / warmup_divisor);

  benchpp::Timer timer{};
  std::uint64_t sink = 0;
  for (std::size_t run = 0; run < run_count; ++run) {
    timer.start();
    sink = loop(iterations);
    timer.stop();
    timer.recordAndReset();
  }

  const auto stats = benchpp::Stats<benchpp::TimeCount_t>::generate(timer.times());
  return {.sink = sink, .ns_per_op = stats.mean / static_cast<double>(iterations)};
}

void
print_comparison(std::string_view label,
                 std::size_t iterations,
                 const Timed& templated,
                 const Timed& type_erased) {
  const double delta = type_erased.ns_per_op - templated.ns_per_op;
  const double overhead_pct = (type_erased.ns_per_op / templated.ns_per_op - 1.0) * 100.0;
  std::cout << "[worker_logger] " << label << " iterations=" << iterations
            << " combined_ns=" << templated.ns_per_op
            << " logger_ref_ns=" << type_erased.ns_per_op << " delta_ns=" << delta
            << " overhead_pct=" << overhead_pct << " sinks=" << templated.sink << '/'
            << type_erased.sink << '\n';
}

// NOLINTNEXTLINE(bugprone-throwing-static-initialization,cert-err58-cpp)
TEST_CASE("worker logger reference vs templated combined backend",
          "[log][worker][perf]") {
  CountingBackend backend{};
  TemplatedWorker<CountingBackend> templated{backend};
  TypeErasedWorker type_erased{backend};

  std::cout << "[worker_logger] sizeof combined_worker="
            << sizeof(TemplatedWorker<CountingBackend>)
            << " sizeof logger_ref_worker=" << sizeof(TypeErasedWorker) << '\n';

  const Timed templated_emit = time_loop(
      [&](std::size_t n) { return emit_loop(templated, backend, n); }, emit_iterations);
  const Timed ref_emit = time_loop(
      [&](std::size_t n) { return emit_loop(type_erased, backend, n); }, emit_iterations);
  REQUIRE(templated_emit.sink > 0);
  REQUIRE(templated_emit.sink == ref_emit.sink);
  print_comparison("formatted", emit_iterations, templated_emit, ref_emit);

  const Timed templated_dispatch =
      time_loop([&](std::size_t n) { return dispatch_loop(templated, backend, n); },
                dispatch_iterations);
  const Timed ref_dispatch =
      time_loop([&](std::size_t n) { return dispatch_loop(type_erased, backend, n); },
                dispatch_iterations);
  const std::uint64_t expected_dispatch =
      static_cast<std::uint64_t>(dispatch_iterations) *
      (1U + std::string_view{"dispatch"}.size());
  REQUIRE(templated_dispatch.sink == expected_dispatch);
  REQUIRE(ref_dispatch.sink == expected_dispatch);
  print_comparison(
      "record_dispatch", dispatch_iterations, templated_dispatch, ref_dispatch);

  backend.min_level = Level::Error;
  TemplatedWorker<CountingBackend> filtered_templated{backend};
  TypeErasedWorker filtered_ref{backend};
  const Timed templated_filter =
      time_loop([&](std::size_t n) { return filter_loop(filtered_templated, n); },
                filtered_iterations);
  const Timed ref_filter = time_loop(
      [&](std::size_t n) { return filter_loop(filtered_ref, n); }, filtered_iterations);
  REQUIRE(templated_filter.sink == 0);
  REQUIRE(ref_filter.sink == 0);
  print_comparison("filtered", filtered_iterations, templated_filter, ref_filter);
}

}

}
