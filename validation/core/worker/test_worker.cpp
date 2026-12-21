#include <array>
#include <cstddef>
#include <new>
#include <string>
#include <string_view>

#include <PixelForgeValidationHelpers/helpers.hpp>
#include <catch2/catch_test_macros.hpp>

#include <PixelForge/core/macros.hpp>

import PixelForge.core;

namespace {

struct CaptureBackend {
  pf::log::Record last{};
  std::string last_msg{};
  std::size_t calls{0};

  void
  log(const pf::log::Record& record) {
    last = record;
    last_msg.assign(record.msg);
    last.msg = last_msg;
    ++calls;
  }
};

struct SeenLoggerJob {
  const pf::log::LoggerRef* seen{nullptr};
};

void
record_logger(pf::Job& job, const pf::log::LoggerRef& logger) PF_NOEXCEPT {
  job.payload_as<SeenLoggerJob>().seen = &logger;
}

}

PF_TEST_CASE("Worker runs a job with its own logger", "[core][worker]") {
  CaptureBackend backend{};
  pf::Worker worker{backend};

  int hits = 0;
  pf::Job job = pf::Job::craft([&hits](const pf::log::LoggerRef& logger) PF_NOEXCEPT {
    logger.info("worker ran");
    ++hits;
  });

  worker.run(job);

  CHECK(hits == 1);
  CHECK(backend.calls == 1);
  CHECK(backend.last.msg == "worker ran");
}

PF_TEST_CASE("Worker supplies its logger to a manual-invoke job", "[core][worker]") {
  CaptureBackend backend{};
  pf::Worker worker{backend};

  pf::Job job{};
  ::new (static_cast<void*>(job.payload().data)) SeenLoggerJob{};
  job.invoke = &record_logger;

  worker.run(job);

  CHECK(job.payload_as<SeenLoggerJob>().seen == &worker.logger);
}

PF_TEST_CASE("Worker runs a batch of jobs", "[core][worker]") {
  CaptureBackend first{};
  CaptureBackend second{};
  pf::Worker first_worker{first};
  pf::Worker second_worker{second};

  std::array<int, 3> hits{};
  std::array<pf::Job, 3> jobs{};
  const auto make_job = [&hits](std::size_t i) {
    return pf::Job::craft([&hits, i](const pf::log::LoggerRef& logger) PF_NOEXCEPT {
      logger.info("job {}", i);
      ++hits[i];
    });
  };

  for (std::size_t i = 0; i < jobs.size(); ++i) {
    jobs[i] = make_job(i);
  }
  first_worker.run(std::span<pf::Job>{jobs});

  // craft'ed invokers destroy their payload, so each job must be re-crafted
  for (std::size_t i = 0; i < jobs.size(); ++i) {
    jobs[i] = make_job(i);
  }
  second_worker.run(jobs);

  for (const int hit : hits) {
    CHECK(hit == 2);
  }
  CHECK(first.calls == 3);
  CHECK(second.calls == 3);
  CHECK(first.last.msg == "job 2");
  CHECK(second.last.msg == "job 2");
}
