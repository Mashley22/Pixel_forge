module;

#include <span>

#include <PixelForge/core/macros.hpp>

export module PixelForge.core:worker;

import :job;
import :log.logger_ref;

export namespace pf {

/**
 *@brief Minimal job executor that supplies its own logger to every job
 *
 * The logger is captured by value and refers to a backend that must outlive
 * the worker. Jobs are run on the calling thread.
 */
struct Worker {
  log::LoggerRef logger;

  explicit Worker(log::LoggerRef logger) PF_NOEXCEPT : logger(logger) {}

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
