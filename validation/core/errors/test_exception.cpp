#include <PixelForgeValidationHelpers/helpers.hpp>
#include <catch2/catch_test_macros.hpp>

#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>

import PixelForge.core;

namespace pf {

static_assert(std::has_virtual_destructor_v<Exception>);

PF_TEST_CASE("string view message", "[core][errors]") {
  const Exception e{std::string_view{"hello world"}};

  REQUIRE(std::string_view{e.what()} == "hello world");
  REQUIRE(e.what()[std::string_view{e.what()}.size()] == '\0');
}

PF_TEST_CASE("const char message", "[core][errors]") {
  const Exception e{"hello world"};

  REQUIRE(std::string_view{e.what()} == "hello world");
}

PF_TEST_CASE("std exception message", "[core][errors]") {
  const std::runtime_error error{"std message"};
  const Exception e{error};

  REQUIRE(std::string_view{e.what()} == "std message");
}

PF_TEST_CASE("empty message", "[core][errors]") {
  const Exception e{std::string_view{""}};

  REQUIRE(std::string_view{e.what()} == "");
}

PF_TEST_CASE("long message is truncated", "[core][errors]") {
  const std::string longMessage(600, 'a');
  const Exception e{std::string_view{longMessage}};

  REQUIRE(std::string_view{e.what()}.size() == Exception::msg_buf_size - 1);
  REQUIRE(std::string_view{e.what()} ==
          std::string_view{longMessage}.substr(0, Exception::msg_buf_size - 1));
  REQUIRE(e.what()[Exception::msg_buf_size - 1] == '\0');
}

PF_TEST_CASE("embedded null truncates message", "[core][errors]") {
  constexpr std::string_view embedded{"ab\0cd", 5};
  const Exception e{embedded};

  REQUIRE(std::string_view{e.what()} == "ab");
}

PF_TEST_CASE("copy constructor preserves message", "[core][errors]") {
  const Exception original{"copy me"};
  const Exception& copy{original};

  REQUIRE(std::string_view{copy.what()} == "copy me");
}

PF_TEST_CASE("thrown and caught by type", "[core][errors]") {
  try {
    // pf::Exception deliberately does not derive from std::exception
    // NOLINTNEXTLINE(bugprone-std-exception-baseclass)
    throw Exception{"boom"};
  } catch (const Exception& e) {
    REQUIRE(std::string_view{e.what()} == "boom");
  }
}

PF_TEST_CASE("static message buffer is shared", "[core][errors]") {
  const Exception first{"first message"};
  const Exception second{"second message"};

  REQUIRE(std::string_view{first.what()} == "second message");
  REQUIRE(std::string_view{second.what()} == "second message");
}

}
