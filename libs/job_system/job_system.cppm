module;

#include <cstddef>
#include <span>

#include <PixelForge/core/macros.hpp>

export module PixelForge.job_system;

import PixelForge.containers;
import PixelForge.core;

export namespace pf {

/**
 *@brief Job executor with a thread-safe queue of pending jobs
 *
 * Any number of producer threads may submit jobs; a single consumer thread
 * drains the queue and runs the jobs with the worker's LoggerRef. Jobs are
 * queued by pointer, so the caller owns their storage and must keep each job
 * alive until it has been drained. The queue must be drained before the
 * worker is destroyed.
 */
struct Worker {
  using size_type = std::size_t;
  using queue_type = adapters::MPSCRingQueue<Job*>;

  log::LoggerRef logger;
  queue_type queue;

  Worker(log::LoggerRef logger_ref, ObjectStorage<Job*> queue_storage) PF_NOEXCEPT
    : logger(logger_ref),
      queue(queue_storage) {}

  /**
   *@brief Offers a job to the queue
   *
   *@returns false when the queue is full or another producer is midway
   *        through a push; the caller may retry
   */
  [[nodiscard]] bool
  try_submit(Job& job) PF_NOEXCEPT {
    return queue.try_push(&job);
  }

  /**
   *@brief Runs every queued job once, returning how many were run
   *
   * Only the consumer thread may call this.
   */
  [[nodiscard]] size_type
  drain() PF_NOEXCEPT {
    size_type count = 0;
    while (const auto job = queue.try_pop()) {
      (*job)->run(logger);
      ++count;
    }
    return count;
  }

  [[nodiscard]] size_type
  pending() const PF_NOEXCEPT {
    return queue.size();
  }

  void
  run(Job& job) PF_NOEXCEPT {
    job.run(logger);
  }

  void
  run(std::span<Job> jobs) PF_NOEXCEPT {
    for (Job& job : jobs) {
      run(job);
    }
  }
};

}
