#include <array>
#include <cstddef>
#include <new>
#include <type_traits>

#include <catch2/catch_test_macros.hpp>

#include <PixelForge/core/macros.hpp>
#include <PixelForgeValidationHelpers/helpers.hpp>

import PixelForge.core;

namespace {

struct Counter {
  int hits = 0;
};

struct WorkItem {
  int a = 0;
  int b = 0;
  int result = 0;
  const pf::log::LoggerRef* seen_logger = nullptr;
};

struct CaptureBackend {
  pf::log::Level min_level{pf::log::Level::WARNING};

  void
  log(const pf::log::Record&) noexcept {}
};

void
invoke_sum(pf::Job& job, const pf::log::LoggerRef& logger) noexcept {
  WorkItem& item = job.payload_as<WorkItem>();
  item.result = item.a + item.b;
  item.seen_logger = &logger;
}

} // namespace

PF_TEST_CASE("Job type properties", "[core][Job]") {
  STATIC_REQUIRE(std::is_trivially_default_constructible_v<pf::Job>);
  STATIC_REQUIRE(std::is_trivially_copyable_v<pf::Job>);
  STATIC_REQUIRE(pf::Job::payload_bytes ==
                 PF_CACHE_LINE_SIZE - sizeof(pf::Job::invoke_fn));
  STATIC_REQUIRE(sizeof(pf::Job) == PF_CACHE_LINE_SIZE);
  STATIC_REQUIRE(alignof(pf::Job) == PF_CACHE_LINE_SIZE);
}

PF_TEST_CASE("Job craft and run", "[core][Job]") {
  CaptureBackend backend{};
  pf::log::LoggerRef logger = backend;

  SECTION("crafted job runs its callable once") {
    Counter counter{};
    pf::Job job = pf::Job::craft(
        [&counter](const pf::log::LoggerRef&) noexcept { counter.hits += 1; });
    job.run(logger);
    CHECK(counter.hits == 1);
  }

  SECTION("job slot can be re-crafted and re-run") {
    Counter counter{};
    pf::Job job{};
    for (int run = 0; run < 4; ++run) {
      job = pf::Job::craft(
          [&counter](const pf::log::LoggerRef&) noexcept { counter.hits += 1; });
      job.run(logger);
    }
    CHECK(counter.hits == 4);
  }

  SECTION("array of jobs in caller-provided storage") {
    std::array<pf::Job, 8> storage{};
    std::array<int, 8> hits{};
    for (std::size_t i = 0; i < storage.size(); ++i) {
      storage[i] = pf::Job::craft(
          [dst = &hits[i]](const pf::log::LoggerRef&) noexcept { *dst += 1; });
    }
    for (pf::Job& job : storage) {
      job.run(logger);
    }
    for (const int hit : hits) {
      CHECK(hit == 1);
    }
  }
}

PF_TEST_CASE("Job uses the logger supplied by the invoker", "[core][Job]") {
  CaptureBackend first{};
  CaptureBackend second{};
  pf::log::LoggerRef first_logger = first;
  pf::log::LoggerRef second_logger = second;

  const pf::log::LoggerRef* seen_logger = nullptr;
  pf::Job job = pf::Job::craft([&seen_logger](const pf::log::LoggerRef& logger) noexcept {
    seen_logger = &logger;
  });

  job.run(first_logger);
  CHECK(seen_logger == &first_logger);
  CHECK(seen_logger->min_level() == pf::log::Level::WARNING);
  CHECK_FALSE(seen_logger->should_log(pf::log::Level::INFO));
  CHECK(seen_logger->should_log(pf::log::Level::ERROR));

  job.run(second_logger);
  CHECK(seen_logger == &second_logger);
}

PF_TEST_CASE("Job manual payload", "[core][Job]") {
  CaptureBackend backend{};
  pf::log::LoggerRef logger = backend;

  SECTION("placement-new payload with hand-written invoke") {
    pf::Job job{};
    new (static_cast<void*>(job.payload().data)) WorkItem{.a = 3, .b = 4};
    job.invoke = &invoke_sum;
    job.run(logger);
    CHECK(job.payload_as<WorkItem>().result == 7);
    CHECK(job.payload_as<WorkItem>().seen_logger == &logger);
  }

  SECTION("payload buffer aliases payload region") {
    pf::Job job{};
    pf::Buffer buffer = job.payload();
    CHECK(buffer.size == pf::Job::payload_bytes);

    new (static_cast<void*>(buffer.data)) WorkItem{.a = 3, .b = 4};
    CHECK(static_cast<void*>(&job.payload_as<WorkItem>()) ==
          static_cast<void*>(buffer.data));
    CHECK(job.payload_as<WorkItem>().a == 3);

    const pf::Job& const_job = job;
    pf::BufferView view = const_job.payload();
    CHECK(view.data == buffer.data);
    CHECK(view.size == buffer.size);
  }
}

#ifdef PIXELFORGE_REQUIRE_THROWS_ON_FAILURE
PF_TEST_CASE("Job run requires invoke", "[core][Job]") {
  SECTION("empty job throws on run") {
    CaptureBackend backend{};
    pf::log::LoggerRef logger = backend;
    pf::Job job{};
    REQUIRE_THROWS(job.run(logger));
  }
}
#endif
