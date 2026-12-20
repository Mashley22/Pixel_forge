#include <PixelForgeValidationHelpers/helpers.hpp>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <string_view>

#include <catch2/catch_test_macros.hpp>

import PixelForge.mem;
import PixelForge.core;

#include <PixelForgeValidationHelpers/helpers.hpp>

#define CAST_TO_BYTE_PTR(val) reinterpret_cast<std::byte*>(val);

namespace pf {

namespace mem {

PF_TEST_CASE("align", "[core][mem]") {

  std::byte* p_val = CAST_TO_BYTE_PTR(5);
  REQUIRE(p_val != nullptr);

  SECTION("require fail for non power of two alignments") {
    auto test = [&](std::size_t alignment) {
      REQUIRE_PF_REQUIRE_FAIL(align(p_val, alignment));
    };

    constexpr std::size_t invalidAlignments[] = {0, 3, 9, 199, 3789, 1203981905};

    for (const auto alignment : invalidAlignments) {
      test(alignment);
    }
  }

  SECTION("some valid inputs") {

    auto test = [](std::size_t start, std::size_t alignment, std::size_t res) {
      std::byte* lhs = CAST_TO_BYTE_PTR(start);
      std::byte* rhs = CAST_TO_BYTE_PTR(res);
      REQUIRE(align(lhs, alignment) == rhs);
      REQUIRE(alignment_padding(static_cast<std::uintptr_t>(start), alignment) ==
              (res - start));
    };

    test(10, 1, 10);
    test(10, 4, 12);
    test(100, 4, 100);
    test(99, 4, 100);
    test(255, 64, 256);
  }

  SECTION("typed pointers advance in byte units") {
    alignas(int) std::byte buffer[2 * sizeof(int) + alignof(int)];
    int* const misaligned = reinterpret_cast<int*>(buffer + 1);

    int* const aligned = align(misaligned, alignof(int));

    const auto base = reinterpret_cast<std::uintptr_t>(buffer);
    const auto result = reinterpret_cast<std::uintptr_t>(aligned);
    const auto expected = base + alignment_padding(base + 1, alignof(int)) + 1;

    REQUIRE(result % alignof(int) == 0);
    REQUIRE(result == expected);
    REQUIRE(expected == base + alignof(int));
    REQUIRE(result + sizeof(int) <= base + sizeof(buffer));
  }

  SECTION("AlignmentError formats and exposes its arguments") {
    constexpr std::size_t requested_alignment = 3;
    constexpr std::size_t min_alignment = 1;

    const AlignmentError error("test", requested_alignment, min_alignment);

    REQUIRE(error.requested_alignment() == requested_alignment);
    REQUIRE(error.min_alignmnet() == min_alignment);
    REQUIRE(std::string_view(error.what()).find("requested alignment: 3") !=
            std::string_view::npos);
  }

  SECTION("align_up_checked") {
    REQUIRE(align_up_checked(0, 4) == 0);
    REQUIRE(align_up_checked(1, 4) == 4);
    REQUIRE(align_up_checked(4, 4) == 4);
    REQUIRE(align_up_checked(5, 8) == 8);
    REQUIRE_PF_REQUIRE_FAIL(align_up_checked(1, 3));
    REQUIRE_PF_REQUIRE_FAIL(align_up_checked(1, 0));
    REQUIRE_PF_REQUIRE_FAIL(align_up_checked(std::numeric_limits<std::size_t>::max(), 4));
  }
}

}

}
