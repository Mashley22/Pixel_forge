#include <array>
#include <cmath>
#include <iostream>
#include <new>

#include <catch2/catch_all.hpp>

#include <PixelForge/core/macros.hpp>

import Benchpp;
import PixelForge.containers;
import PixelForge.core;

#define BUF_SIZE 1024
#define RUN_NUM 10000
#define RUN_SIZE 10000
#define TOLERANCE 5

namespace pf::adapters {

namespace {

constexpr std::size_t allocation_elements = 1000;

class NoOpDestructor {
public:
  void* x = nullptr;

  NoOpDestructor() = default;
  NoOpDestructor(const NoOpDestructor&) = delete;
  NoOpDestructor&
  operator=(const NoOpDestructor&) = delete;
  NoOpDestructor(NoOpDestructor&& other) noexcept { other.x = nullptr; }

  NoOpDestructor&
  operator=(NoOpDestructor&& other) noexcept {
    x = other.x;
    other.x = nullptr;
    return *this;
  }

  ~NoOpDestructor() = default;
};

class NoOpAfterMoveDestructor {
public:
  void* x = nullptr;

  NoOpAfterMoveDestructor() = default;
  NoOpAfterMoveDestructor(const NoOpAfterMoveDestructor&) = delete;
  NoOpAfterMoveDestructor&
  operator=(const NoOpAfterMoveDestructor&) = delete;

  NoOpAfterMoveDestructor(NoOpAfterMoveDestructor&& other) noexcept { other.x = nullptr; }

  NoOpAfterMoveDestructor&
  operator=(NoOpAfterMoveDestructor&& other) noexcept {
    x = other.x;
    other.x = nullptr;
    return *this;
  }

  ~NoOpAfterMoveDestructor() {
    if (x != nullptr) {
      std::cout << 1;
      x = static_cast<void*>(new (std::nothrow) int[allocation_elements]);
    }
  }
};

static_assert(sizeof(NoOpDestructor) == sizeof(NoOpAfterMoveDestructor));
static_assert(sizeof(NoOpDestructor) == sizeof(void*));

// NOLINTNEXTLINE(bugprone-throwing-static-initialization,cert-err58-cpp)
benchpp::Timer no_op_timer;
// NOLINTNEXTLINE(bugprone-throwing-static-initialization,cert-err58-cpp)
benchpp::Timer no_op_after_move_timer;

PF_NOINLINE_CACHE_LINE_ALIGN_FUNC
void
no_op_run(RingQueue<NoOpDestructor>& rq) {
  no_op_timer.start();
  for (std::size_t j = 0; j < RUN_SIZE; j++) {
    rq.emplace_unchecked();
    const auto x = rq.pop_unchecked();
    (void) x;
  }
  no_op_timer.stop();
  no_op_timer.recordAndReset();
}

PF_NOINLINE_CACHE_LINE_ALIGN_FUNC
void
no_op_after_move_run(RingQueue<NoOpAfterMoveDestructor>& rq) {
  no_op_after_move_timer.start();
  for (std::size_t j = 0; j < RUN_SIZE; j++) {
    rq.emplace_unchecked();
    const auto x = rq.pop_unchecked();
    (void) x;
  }
  no_op_after_move_timer.stop();
  no_op_after_move_timer.recordAndReset();
}

std::array<void*, BUF_SIZE> no_op_buf;
std::array<void*, BUF_SIZE> other_buf;

// NOLINTNEXTLINE(bugprone-throwing-static-initialization,cert-err58-cpp)
TEST_CASE("validate destructor is not called if no op", "[containers][RingQueue]") {

  const ObjectStorage<NoOpDestructor> no_op_storage{static_cast<void*>(no_op_buf.data()),
                                                    BUF_SIZE};
  const ObjectStorage<NoOpAfterMoveDestructor> no_op_after_move_storage{
      static_cast<void*>(other_buf.data()), BUF_SIZE};

  RingQueue<NoOpDestructor> no_op(no_op_storage);
  RingQueue<NoOpAfterMoveDestructor> no_op_after_move(no_op_after_move_storage);

  for (std::size_t i = 0; i < RUN_NUM; i++) {
    no_op_after_move_run(no_op_after_move);
    no_op_run(no_op);
  }

  const auto no_op_stats =
      benchpp::Stats<benchpp::TimeCount_t>::generate(no_op_timer.times());
  const auto no_op_after_move_stats =
      benchpp::Stats<benchpp::TimeCount_t>::generate(no_op_after_move_timer.times());

  const double combined_stddev_of_mean =
      std::sqrt(no_op_stats.varianceOfMean() + no_op_after_move_stats.varianceOfMean());

  REQUIRE_THAT(no_op_stats.mean,
               Catch::Matchers::WithinAbs(no_op_after_move_stats.mean,
                                          combined_stddev_of_mean * TOLERANCE));
}

}

}
