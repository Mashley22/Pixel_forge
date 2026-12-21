#include <PixelForgeValidationHelpers/helpers.hpp>
#include <catch2/catch_test_macros.hpp>

import PixelForge.core;

namespace {

enum class Bits : unsigned {
  None = 0,
  A = 1u << 0,
  B = 1u << 1,
  C = 1u << 2,
};

using Flags = pf::Flag<Bits>;

constexpr Flags bit_a(Bits::A);
constexpr Flags bit_b(Bits::B);
constexpr Flags bit_c(Bits::C);
constexpr Flags a_or_b = bit_a | bit_b;

} // namespace

PF_TEST_CASE("Flag bitwise operators", "[core][meta]") {
  SECTION("Flag & Flag is intersection") {
    STATIC_REQUIRE((a_or_b & bit_a) == bit_a);
    STATIC_REQUIRE((a_or_b & bit_b) == bit_b);
    STATIC_REQUIRE((a_or_b & a_or_b) == a_or_b);
    STATIC_REQUIRE((bit_a & bit_b) == Flags(Bits::None));
    STATIC_REQUIRE((bit_a & bit_c) == Flags(Bits::None));
  }

  SECTION("Flag | Flag is union") {
    STATIC_REQUIRE(a_or_b.val() == (bit_a.val() | bit_b.val()));
    STATIC_REQUIRE((bit_a | bit_a) == bit_a);
    STATIC_REQUIRE((bit_a | bit_b | bit_c).val() ==
                   (bit_a.val() | bit_b.val() | bit_c.val()));
  }

  SECTION("compound assignment mutates and returns the left operand") {
    Flags flags = a_or_b;
    Flags& intersection = (flags &= bit_a);
    CHECK(&intersection == &flags);
    CHECK(flags == bit_a);

    Flags& union_result = (flags |= bit_b);
    CHECK(&union_result == &flags);
    CHECK(flags == a_or_b);

    STATIC_REQUIRE([] {
      Flags value = a_or_b;
      value &= bit_a;
      value |= bit_b;
      return value == a_or_b;
    }());
  }

  SECTION("Flag & enum combines with the flag set") {
    STATIC_REQUIRE((a_or_b & Bits::A) == bit_a);
    STATIC_REQUIRE((a_or_b & Bits::B) == bit_b);
    STATIC_REQUIRE((a_or_b & Bits::C) == Flags(Bits::None));
    STATIC_REQUIRE((bit_a & Bits::B) == Flags(Bits::None));
  }

  SECTION("Flag | enum adds the enumerator bit") {
    STATIC_REQUIRE([] {
      Flags value = bit_a;
      (void) (value |= Bits::B);
      return value == a_or_b;
    }());
  }

  SECTION("Flag compound intersection with enum keeps the flag bits") {
    STATIC_REQUIRE([] {
      Flags value = a_or_b;
      (void) (value &= Bits::A);
      return value == bit_a;
    }());
    STATIC_REQUIRE([] {
      Flags value = a_or_b;
      (void) (value &= Bits::C);
      return value == Flags(Bits::None);
    }());
  }
}
