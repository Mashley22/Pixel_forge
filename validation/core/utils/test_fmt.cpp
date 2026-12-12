#include <array>
#include <cstddef>
#include <format>
#include <span>
#include <string>
#include <string_view>
#include <utility>

#include <PixelForgeValidationHelpers/helpers.hpp>
#include <catch2/catch_test_macros.hpp>

import PixelForge.core;

constexpr auto BUF_SIZE = 64;

namespace pf {

namespace {

template <class... VArgs>
void
M_testFmtAgainstStd(std::format_string<VArgs...> str, VArgs&&... args) {
  const auto pfRes = fmt<BUF_SIZE>(str, std::forward<VArgs>(args)...);
  const auto stdRes = std::format(str, std::forward<VArgs>(args)...);
  const std::string pfStr(pfRes.to_str_view());

  REQUIRE(pfRes.size == stdRes.size());
  REQUIRE(pfStr == stdRes);
}

template <class... VArgs>
void
M_testFmtCstrAgainstStd(std::format_string<VArgs...> str, VArgs&&... args) {
  const auto pfRes = fmt_cstr<BUF_SIZE>(str, std::forward<VArgs>(args)...);
  const auto stdRes = std::format(str, std::forward<VArgs>(args)...);
  const std::string pfStr(pfRes.to_str_view());

  REQUIRE(pfRes.size == stdRes.size());
  REQUIRE(pfRes.str[pfRes.size] == '\0');
  REQUIRE(pfStr == stdRes);
}

}

PF_TEST_CASE("fmt matches std::format when output fits", "[core][utils][fmt]") {
  SECTION("Plain string") { M_testFmtAgainstStd("Plain string"); }
  SECTION("With some formatting") { M_testFmtAgainstStd("{}", 1); }
}

PF_TEST_CASE("fmt_cstr matches std::format when output fits", "[core][utils][fmt]") {
  SECTION("Plain string") { M_testFmtCstrAgainstStd("Nothing"); }
  SECTION("With some formatting") { M_testFmtCstrAgainstStd("{}", 1); }
}

PF_TEST_CASE("fmt overloads report the written size when truncating",
             "[core][utils][fmt]") {
  constexpr std::string_view input = "abcdefgh";
  std::array<char, 4> buf{};

  SECTION("span fmt") {
    REQUIRE(fmt(buf, "{}", input) == buf.size());
    REQUIRE(std::string_view(buf.data(), buf.size()) == "abcd");
  }

  SECTION("span fmt_unchecked") {
    REQUIRE(fmt_unchecked(buf, "{}", input) == buf.size());
    REQUIRE(std::string_view(buf.data(), buf.size()) == "abcd");
  }

  SECTION("span try_fmt") {
    const auto result = try_fmt(buf, "{}", input);
    REQUIRE(result.has_value());
    REQUIRE(*result == buf.size());
    REQUIRE(std::string_view(buf.data(), buf.size()) == "abcd");
  }

  SECTION("owned fmt") {
    const auto result = fmt<4>("{}", input);
    REQUIRE(result.size == result.str.size());
    REQUIRE(result.to_str_view() == "abcd");
  }

  SECTION("owned fmt_unchecked") {
    const auto result = fmt_unchecked<4>("{}", input);
    REQUIRE(result.size == result.str.size());
    REQUIRE(result.to_str_view() == "abcd");
  }

  SECTION("owned try_fmt") {
    const auto result = try_fmt<4>("{}", input);
    REQUIRE(result.has_value());
    REQUIRE(result->size == result->str.size());
    REQUIRE(result->to_str_view() == "abcd");
  }
}

PF_TEST_CASE("fmt accepts an empty destination", "[core][utils][fmt]") {
  std::array<char, 1> buf{'x'};
  const std::span<char> empty{buf.data(), 0};

  REQUIRE(fmt(empty, "") == 0);
  REQUIRE(buf[0] == 'x');
}

PF_TEST_CASE("fmt_cstr overloads truncate, terminate, and report the written size",
             "[core][utils][fmt]") {
  constexpr std::string_view input = "abcdefgh";
  std::array<char, 4> buf{};

  SECTION("span fmt_cstr") {
    REQUIRE(fmt_cstr(buf, "{}", input) == buf.size() - 1);
    REQUIRE(buf[buf.size() - 1] == '\0');
    REQUIRE(std::string_view(buf.data(), buf.size() - 1) == "abc");
  }

  SECTION("span fmt_cstr_unchecked") {
    REQUIRE(fmt_cstr_unchecked(buf, "{}", input) == buf.size() - 1);
    REQUIRE(buf[buf.size() - 1] == '\0');
    REQUIRE(std::string_view(buf.data(), buf.size() - 1) == "abc");
  }

  SECTION("span try_fmt_cstr") {
    const auto result = try_fmt_cstr(buf, "{}", input);
    REQUIRE(result.has_value());
    REQUIRE(*result == buf.size() - 1);
    REQUIRE(buf[buf.size() - 1] == '\0');
    REQUIRE(std::string_view(buf.data(), buf.size() - 1) == "abc");
  }

  SECTION("owned fmt_cstr") {
    const auto result = fmt_cstr<4>("{}", input);
    REQUIRE(result.size == result.str.size() - 1);
    REQUIRE(result.str[result.size] == '\0');
    REQUIRE(result.to_str_view() == "abc");
  }

  SECTION("owned fmt_cstr_unchecked") {
    const auto result = fmt_cstr_unchecked<4>("{}", input);
    REQUIRE(result.size == result.str.size() - 1);
    REQUIRE(result.str[result.size] == '\0');
    REQUIRE(result.to_str_view() == "abc");
  }

  SECTION("owned try_cstr_fmt") {
    const auto result = try_cstr_fmt<4>("{}", input);
    REQUIRE(result.has_value());
    REQUIRE(result->size == result->str.size() - 1);
    REQUIRE(result->str[result->size] == '\0');
    REQUIRE(result->to_str_view() == "abc");
  }
}

PF_TEST_CASE("fmt_cstr handles exact fits and empty output", "[core][utils][fmt]") {
  std::array<char, 4> exact{};
  REQUIRE(fmt_cstr(exact, "abc") == exact.size() - 1);
  REQUIRE(exact[exact.size() - 1] == '\0');
  REQUIRE(std::string_view(exact.data(), exact.size() - 1) == "abc");

  std::array<char, 1> empty{};
  REQUIRE(fmt_cstr(empty, "") == 0);
  REQUIRE(empty[0] == '\0');
}

}
