#include <array>
#include <chrono>
#include <cstddef>
#include <new>
#include <span>
#include <string>
#include <string_view>
#include <thread>

#include <PixelForgeValidationHelpers/helpers.hpp>
#include <catch2/catch_test_macros.hpp>

#include <PixelForge/core/macros.hpp>

import PixelForge.core;
import PixelForge.job_system;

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

pf::ObjectStorage<pf::Job*>
queue_storage(std::span<pf::Job*> slots) {
  return {.data = pf::pointer_cast<void*>(slots.data()), .size = slots.size()};
}

}

PF_TEST_CASE("Worker runs a job with its own logger", "[worker]") {
  CaptureBackend backend{};
  std::array<pf::Job*, 8> slots{};
  pf::Worker worker{backend, queue_storage(slots)};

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

PF_TEST_CASE("Worker supplies its logger to a manual-invoke job", "[worker]") {
  CaptureBackend backend{};
  std::array<pf::Job*, 8> slots{};
  pf::Worker worker{backend, queue_storage(slots)};

  pf::Job job{};
  ::new (static_cast<void*>(job.payload().data)) SeenLoggerJob{};
  job.invoke = &record_logger;

  worker.run(job);

  CHECK(job.payload_as<SeenLoggerJob>().seen == &worker.logger);
}

PF_TEST_CASE("Worker runs a batch of jobs", "[worker]") {
  CaptureBackend first{};
  CaptureBackend second{};
  std::array<pf::Job*, 8> first_slots{};
  std::array<pf::Job*, 8> second_slots{};
  pf::Worker first_worker{first, queue_storage(first_slots)};
  pf::Worker second_worker{second, queue_storage(second_slots)};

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

PF_TEST_CASE("Worker submits and drains queued jobs", "[worker]") {
  CaptureBackend backend{};
  std::array<pf::Job*, 4> slots{};
  pf::Worker worker{backend, queue_storage(slots)};

  std::array<int, 3> hits{};
  std::array<pf::Job, 3> jobs{};
  for (std::size_t i = 0; i < jobs.size(); ++i) {
    jobs[i] = pf::Job::craft([&hits, i](const pf::log::LoggerRef& logger) PF_NOEXCEPT {
      logger.info("queued {}", i);
      ++hits[i];
    });
    REQUIRE(worker.try_submit(jobs[i]));
  }

  CHECK(worker.pending() == jobs.size());
  CHECK(worker.drain() == jobs.size());
  CHECK(worker.pending() == 0);
  for (const int hit : hits) {
    CHECK(hit == 1);
  }
  CHECK(backend.calls == 3);
  CHECK(backend.last.msg == "queued 2");
}

PF_TEST_CASE("Worker rejects submissions when the queue is full", "[worker]") {
  CaptureBackend backend{};
  std::array<pf::Job*, 2> slots{};
  pf::Worker worker{backend, queue_storage(slots)};

  int hits = 0;
  pf::Job first =
      pf::Job::craft([&hits](const pf::log::LoggerRef&) PF_NOEXCEPT { ++hits; });
  pf::Job second =
      pf::Job::craft([&hits](const pf::log::LoggerRef&) PF_NOEXCEPT { ++hits; });
  pf::Job third =
      pf::Job::craft([&hits](const pf::log::LoggerRef&) PF_NOEXCEPT { ++hits; });

  CHECK(worker.try_submit(first));
  CHECK(worker.try_submit(second));
  CHECK_FALSE(worker.try_submit(third));
  CHECK(worker.drain() == 2);
  CHECK(worker.try_submit(third));
  CHECK(worker.drain() == 1);
  CHECK(hits == 3);
}

PF_TEST_CASE("Worker drains jobs submitted by multiple producers", "[worker]") {
  CaptureBackend backend{};
  constexpr std::size_t producer_count = 4;
  constexpr std::size_t jobs_per_producer = 8;
  constexpr std::size_t job_count = producer_count * jobs_per_producer;

  std::array<pf::Job*, job_count> slots{};
  pf::Worker worker{backend, queue_storage(slots)};
  std::array<pf::Job, job_count> jobs{};
  std::array<int, job_count> hits{};

  for (std::size_t i = 0; i < jobs.size(); ++i) {
    jobs[i] =
        pf::Job::craft([&hits, i](const pf::log::LoggerRef&) PF_NOEXCEPT { ++hits[i]; });
  }

  std::array<std::thread, producer_count> producers;
  for (std::size_t p = 0; p < producer_count; ++p) {
    producers[p] = std::thread([&, p] {
      for (std::size_t j = 0; j < jobs_per_producer; ++j) {
        while (!worker.try_submit(jobs[p * jobs_per_producer + j])) {
          std::this_thread::yield();
        }
      }
    });
  }
  for (std::thread& producer : producers) {
    producer.join();
  }

  CHECK(worker.pending() == job_count);
  CHECK(worker.drain() == job_count);
  for (const int hit : hits) {
    CHECK(hit == 1);
  }
}

PF_TEST_CASE("Worker drains jobs while producers submit", "[worker]") {
  CaptureBackend backend{};
  constexpr std::size_t producer_count = 4;
  constexpr std::size_t jobs_per_producer = 8;
  constexpr std::size_t job_count = producer_count * jobs_per_producer;

  std::array<pf::Job*, job_count> slots{};
  pf::Worker worker{backend, queue_storage(slots)};
  std::array<pf::Job, job_count> jobs{};
  std::array<int, job_count> hits{};

  for (std::size_t i = 0; i < jobs.size(); ++i) {
    jobs[i] =
        pf::Job::craft([&hits, i](const pf::log::LoggerRef&) PF_NOEXCEPT { ++hits[i]; });
  }

  std::size_t drained = 0;
  std::thread consumer([&] {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (drained != job_count && std::chrono::steady_clock::now() < deadline) {
      drained += worker.drain();
      std::this_thread::yield();
    }
  });

  std::array<std::thread, producer_count> producers;
  for (std::size_t p = 0; p < producer_count; ++p) {
    producers[p] = std::thread([&, p] {
      for (std::size_t j = 0; j < jobs_per_producer; ++j) {
        while (!worker.try_submit(jobs[p * jobs_per_producer + j])) {
          std::this_thread::yield();
        }
      }
    });
  }
  for (std::thread& producer : producers) {
    producer.join();
  }
  consumer.join();

  drained += worker.drain();
  CHECK(drained == job_count);
  CHECK(worker.pending() == 0);
  for (const int hit : hits) {
    CHECK(hit == 1);
  }
}
