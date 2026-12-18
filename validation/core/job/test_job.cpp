#include <array>
#include <cstddef>
#include <new>
#include <type_traits>

#include <catch2/catch_test_macros.hpp>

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
};

void
invoke_sum(pf::Job& job) noexcept {
  WorkItem& item = job.payload_as<WorkItem>();
  item.result = item.a + item.b;
}

} // namespace

PF_TEST_CASE("Job type properties", "[core][Job]") {
  STATIC_REQUIRE(std::is_trivially_default_constructible_v<pf::Job>);
  STATIC_REQUIRE(std::is_trivially_copyable_v<pf::Job>);
  STATIC_REQUIRE(pf::Job::payload_bytes == 64);
  STATIC_REQUIRE(sizeof(pf::Job) == sizeof(pf::Job::invoke_fn) + pf::Job::payload_bytes);
}

PF_TEST_CASE("Job craft and run", "[core][Job]") {
  SECTION("crafted job runs its callable once") {
    Counter counter{};
    pf::Job job = pf::Job::craft([&counter]() noexcept { counter.hits += 1; });
    job.run();
    CHECK(counter.hits == 1);
  }

  SECTION("job slot can be re-crafted and re-run") {
    Counter counter{};
    pf::Job job{};
    for (int run = 0; run < 4; ++run) {
      job = pf::Job::craft([&counter]() noexcept { counter.hits += 1; });
      job.run();
    }
    CHECK(counter.hits == 4);
  }

  SECTION("array of jobs in caller-provided storage") {
    std::array<pf::Job, 8> storage{};
    std::array<int, 8> hits{};
    for (std::size_t i = 0; i < storage.size(); ++i) {
      storage[i] = pf::Job::craft([dst = &hits[i]]() noexcept { *dst += 1; });
    }
    for (pf::Job& job : storage) {
      job.run();
    }
    for (const int hit : hits) {
      CHECK(hit == 1);
    }
  }
}

PF_TEST_CASE("Job manual payload", "[core][Job]") {
  SECTION("placement-new payload with hand-written invoke") {
    pf::Job job{};
    new (static_cast<void*>(job.payload.data())) WorkItem{.a = 3, .b = 4};
    job.invoke = &invoke_sum;
    job.run();
    CHECK(job.payload_as<WorkItem>().result == 7);
  }
}

#ifdef PIXELFORGE_REQUIRE_THROWS_ON_FAILURE
PF_TEST_CASE("Job run requires invoke", "[core][Job]") {
  SECTION("empty job throws on run") {
    pf::Job job{};
    REQUIRE_THROWS(job.run());
  }
}
#endif
